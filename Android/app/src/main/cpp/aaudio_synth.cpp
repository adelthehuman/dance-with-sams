#include "aaudio_synth.hpp"
#include <cmath>
#include <algorithm>

namespace dws {

static aaudio_data_callback_result_t audioCallback(AAudioStream*, void* userData, void* audioData, int32_t numFrames) {
    return static_cast<AAudioSynth*>(userData)->onAudioReady(static_cast<float*>(audioData), numFrames);
}

void AAudioSynth::start() {
    if (stream_) return;
    AAudioStreamBuilder* builder = nullptr;
    if (AAudio_createStreamBuilder(&builder) != AAUDIO_OK || !builder) return;
    AAudioStreamBuilder_setDirection(builder, AAUDIO_DIRECTION_OUTPUT);
    AAudioStreamBuilder_setChannelCount(builder, 1);
    AAudioStreamBuilder_setFormat(builder, AAUDIO_FORMAT_PCM_FLOAT);
    AAudioStreamBuilder_setPerformanceMode(builder, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
    AAudioStreamBuilder_setSharingMode(builder, AAUDIO_SHARING_MODE_SHARED);
    AAudioStreamBuilder_setDataCallback(builder, audioCallback, this);
    if (AAudioStreamBuilder_openStream(builder, &stream_) == AAUDIO_OK && stream_) {
        sampleRate_ = std::max(8000, AAudioStream_getSampleRate(stream_));
        AAudioStream_requestStart(stream_);
    } else {
        stream_ = nullptr;
    }
    AAudioStreamBuilder_delete(builder);
}

void AAudioSynth::stop() {
    if (!stream_) return;
    AAudioStream_requestStop(stream_);
    AAudioStream_close(stream_);
    stream_ = nullptr;
}

aaudio_data_callback_result_t AAudioSynth::onAudioReady(float* out, int32_t numFrames) {
    constexpr double kSynthRate = 11025.0;
    constexpr float kSynthDt = static_cast<float>(1.0 / kSynthRate);

    // Pull pending explosions/thunder without blocking if contended
    std::array<BangSlot, kSlots> local{};
    if (bangMtx_.try_lock()) {
        local = bangs_;
        for (auto& b : bangs_) b.level = 0.0f;
        bangMtx_.unlock();
        for (int i = 0; i < kSlots; ++i) {
            if (local[i].level <= 0.0f) continue;
            if (local[i].thunder) {
                int k = 0;
                for (int j = 1; j < kClapVoices; ++j) if (claps_[j].level < claps_[k].level) k = j;
                claps_[k].start(local[i].level, local[i].pitch, local[i].far, seed_ + static_cast<uint32_t>(i));
            } else {
                int k = 0;
                for (int j = 1; j < kBlastVoices; ++j) if (blasts_[j].level < blasts_[k].level) k = j;
                if (blasts_[k].level < local[i].level) {
                    blasts_[k].start(local[i].level, local[i].pitch, local[i].far);
                }
            }
        }
    }

    float gunOpen = Acoustics::openness(gunFar.load(std::memory_order_relaxed));
    const double step = kSynthRate / static_cast<double>(sampleRate_);

    for (int32_t i = 0; i < numFrames; ++i) {
        while (phase_ >= 1.0) {
            phase_ -= 1.0;
            seed_ = seed_ * 1664525u + 1013904223u;
            float n = static_cast<float>(seed_ >> 16) / 32768.0f - 1.0f;
            level_ += (engineLevel.load(std::memory_order_relaxed) - level_) * 0.0008f;
            ab_ += (afterburner.load(std::memory_order_relaxed) - ab_) * 0.0006f;

            float ct = clickTrigger_.exchange(0.0f, std::memory_order_relaxed);
            if (ct > 0.0f) clickVal_ = 1.0f;

            lp_ += (n - lp_) * (0.08f + 0.2f * level_);
            lp2_ += (n - lp2_) * 0.03f;
            whine_ += (500.0f + 1500.0f * level_) * kSynthDt;
            whine_ -= std::floor(whine_);

            float x = lp_ * 0.22f * level_ + lp2_ * 0.9f * ab_ + std::sin(whine_ * 2.0f * kPi) * 0.012f * level_;
            x += (n - lp_) * 0.05f * rain.load(std::memory_order_relaxed);

            // CIWS rotary cannon
            float gWant = guns.load(std::memory_order_relaxed);
            float gpWant = gunPitch.load(std::memory_order_relaxed);
            if (gun_ < 0.001f) gunPitch_ = gpWant;
            gun_ += (gWant - gun_) * 0.012f;
            gunPitch_ += (gpWant - gunPitch_) * 0.004f;
            gunPhase_ += 70.0f * gunPitch_ * kSynthDt;
            gunLP_ += (n - gunLP_) * std::min(0.95f, 0.5f * gunPitch_);
            gunPhase_ -= std::floor(gunPhase_);
            gunDull_ += ((gunLP_ * 0.75f + (gunPhase_ < 0.3f ? 0.6f : -0.25f)) * (1.0f - gunPhase_) * gun_ * 0.75f - gunDull_) * gunOpen;
            x += gunDull_;

            float hissSum = 0.0f;
            for (int k = 0; k < kVoices; ++k) {
                float hl = hiss_[k * 3].load(std::memory_order_relaxed);
                float hp = hiss_[k * 3 + 1].load(std::memory_order_relaxed);
                float ho = hiss_[k * 3 + 2].load(std::memory_order_relaxed);
                hissSum += v_[k].next(n, hl, hp, ho);
            }
            x += hissSum * 0.5f;

            for (int k = 0; k < kBlastVoices; ++k) x += blasts_[k].next(n);
            bool doHush = hush.load(std::memory_order_relaxed);
            for (int k = 0; k < kClapVoices; ++k) {
                if (doHush) claps_[k].hush();
                x += claps_[k].next(n);
            }

            x += (n * 0.2f + std::sin(t_ * 2.0f * kPi * 110.0f) * 0.3f) * clickVal_;
            clickVal_ *= 0.9985f;

            t_ += kSynthDt;
            if (t_ > 60.0f) t_ = 0.0f;

            float freq = 0.0f, gate = 1.0f;
            switch (static_cast<Tone>(tone.load(std::memory_order_relaxed))) {
                case Tone::None: gate = 0.0f; break;
                case Tone::Tracked:
                    freq = 780.0f;
                    gate = std::fmod(t_ * 3.0f, 1.0f) < 0.3f ? 0.5f : 0.0f;
                    break;
                case Tone::Launch:
                    freq = std::fmod(t_ * 9.0f, 1.0f) < 0.5f ? 1250.0f : 880.0f;
                    break;
                case Tone::PullUp:
                    freq = 420.0f + 500.0f * std::fmod(t_ * 2.5f, 1.0f);
                    break;
            }
            ph1_ += freq * kSynthDt;
            ph1_ -= std::floor(ph1_);
            float ph2 = ph1_ < 0.5f ? 1.0f : -1.0f;
            x += ph2 * 0.07f * gate;

            // Nuclear seeker lock-on tone
            float sk = seeker.load(std::memory_order_relaxed);
            if (sk > 0.0f) {
                bool on = sk >= 1.0f;
                beat_ += (3.0f + 11.0f * sk) * kSynthDt;
                beat_ -= std::floor(beat_);
                ph3_ += (on ? 1480.0f : 1110.0f) * kSynthDt;
                ph3_ -= std::floor(ph3_);
                if (on || beat_ < 0.5f) {
                    x += (ph3_ < 0.5f ? 1.0f : -1.0f) * 0.06f + std::sin(ph3_ * 2.0f * kPi) * 0.05f;
                }
            } else {
                beat_ = 0.0f;
            }

            hold_ = muted.load(std::memory_order_relaxed)
                ? 0.0f
                : clampf(std::round(x * 128.0f) / 128.0f, -0.9f, 0.9f);
        }
        phase_ += step;
        out[i] = hold_ * 0.8f;
    }
    return AAUDIO_CALLBACK_RESULT_CONTINUE;
}

} // namespace dws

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
    AAudioStreamBuilder_setSampleRate(builder, 44100);
    AAudioStreamBuilder_setChannelCount(builder, 1);
    AAudioStreamBuilder_setFormat(builder, AAUDIO_FORMAT_PCM_FLOAT);
    AAudioStreamBuilder_setPerformanceMode(builder, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
    AAudioStreamBuilder_setSharingMode(builder, AAUDIO_SHARING_MODE_SHARED);
    AAudioStreamBuilder_setDataCallback(builder, audioCallback, this);
    if (AAudioStreamBuilder_openStream(builder, &stream_) == AAUDIO_OK && stream_) {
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
    constexpr float dt = 4.0f / 44100.0f;
    for (int32_t i = 0; i < numFrames; ++i) {
        if ((count_ & 3) == 0) {
            seed_ = seed_ * 1664525u + 1013904223u;
            float n = static_cast<float>(seed_ >> 16) / 32768.0f - 1.0f;
            level_ += (engineLevel.load(std::memory_order_relaxed) - level_) * 0.0008f;
            ab_ += (afterburner.load(std::memory_order_relaxed) - ab_) * 0.0006f;

            float bt = boomTrigger_.exchange(0.0f, std::memory_order_relaxed);
            if (bt > 0.0f) boomVal_ = std::max(boomVal_, bt);
            float ct = clickTrigger_.exchange(0.0f, std::memory_order_relaxed);
            if (ct > 0.0f) clickVal_ = 1.0f;

            lp_ += (n - lp_) * (0.08f + 0.2f * level_);
            lp2_ += (n - lp2_) * 0.03f;
            whine_ += (500.0f + 1500.0f * level_) * dt;
            whine_ -= std::floor(whine_);

            float x = lp_ * 0.22f * level_ + lp2_ * 0.9f * ab_ + std::sin(whine_ * 2.0f * kPi) * 0.012f * level_;
            x += (n - lp_) * 0.05f * rain.load(std::memory_order_relaxed);

            float h0l = hiss_[0].load(std::memory_order_relaxed), h0p = hiss_[1].load(std::memory_order_relaxed);
            float h1l = hiss_[2].load(std::memory_order_relaxed), h1p = hiss_[3].load(std::memory_order_relaxed);
            float h2l = hiss_[4].load(std::memory_order_relaxed), h2p = hiss_[5].load(std::memory_order_relaxed);
            x += (v0_.next(n, h0l, h0p) + v1_.next(n, h1l, h1p) + v2_.next(n, h2l, h2p)) * 0.5f;

            boomLP_ += (n - boomLP_) * (0.02f + 0.12f * boomVal_);
            x += boomLP_ * boomVal_ * 1.6f;
            boomVal_ *= 0.99985f;
            if (boomVal_ < 0.01f) boomVal_ = 0.0f;

            x += (n * 0.2f + std::sin(t_ * 2.0f * kPi * 110.0f) * 0.3f) * clickVal_;
            clickVal_ *= 0.9985f;

            t_ += dt;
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
            ph1_ += freq * dt;
            ph1_ -= std::floor(ph1_);
            float ph2 = ph1_ < 0.5f ? 1.0f : -1.0f;
            x += ph2 * 0.07f * gate;

            hold_ = muted.load(std::memory_order_relaxed)
                ? 0.0f
                : clampf(std::round(x * 128.0f) / 128.0f, -0.9f, 0.9f);
        }
        ++count_;
        out[i] = hold_ * 0.8f;
    }
    return AAUDIO_CALLBACK_RESULT_CONTINUE;
}

} // namespace dws

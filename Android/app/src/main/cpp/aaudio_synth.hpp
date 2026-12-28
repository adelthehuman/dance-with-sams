#pragma once

#include <atomic>
#include <array>
#include <mutex>
#include <cstdint>
#include <aaudio/AAudio.h>
#include "core/acoustics.hpp"

namespace dws {

class AAudioSynth {
public:
    enum class Tone : int { None = 0, Tracked, Launch, PullUp };
    static constexpr int kVoices = 4;
    static constexpr int kSlots = 8;
    static constexpr int kBlastVoices = 5;
    static constexpr int kClapVoices = 3;

    std::atomic<bool> muted{false};
    std::atomic<float> engineLevel{0.0f};
    std::atomic<float> afterburner{0.0f};
    std::atomic<int> tone{0};
    std::atomic<float> rain{0.0f};
    std::atomic<float> seeker{0.0f};
    std::atomic<float> guns{0.0f};
    std::atomic<float> gunPitch{1.0f};
    std::atomic<float> gunFar{0.0f};
    std::atomic<bool> hush{false};

    AAudioSynth() = default;
    ~AAudioSynth() { stop(); }

    void setHiss(int i, float level, float pitch, float far = 0.0f) {
        if (i < 0 || i >= kVoices) return;
        hiss_[i * 3 + 1].store(pitch, std::memory_order_relaxed);
        hiss_[i * 3 + 2].store(Acoustics::openness(far), std::memory_order_relaxed);
        hiss_[i * 3].store(level, std::memory_order_relaxed);
    }

    void boom(float v, float pitch = 1.0f, float far = 1500.0f) {
        postBang(v, pitch, far, false);
    }

    void thunder(float v, float pitch = 1.0f, float far = 1500.0f) {
        postBang(v, pitch, far, true);
    }

    void click() { clickTrigger_.store(1.0f, std::memory_order_relaxed); }

    void silence() {
        engineLevel.store(0.0f, std::memory_order_relaxed);
        afterburner.store(0.0f, std::memory_order_relaxed);
        tone.store(static_cast<int>(Tone::None), std::memory_order_relaxed);
        rain.store(0.0f, std::memory_order_relaxed);
        seeker.store(0.0f, std::memory_order_relaxed);
        guns.store(0.0f, std::memory_order_relaxed);
        hush.store(true, std::memory_order_relaxed);
        for (int i = 0; i < kVoices; ++i) hiss_[i * 3].store(0.0f, std::memory_order_relaxed);
    }

    void start();
    void stop();

    aaudio_data_callback_result_t onAudioReady(float* out, int32_t numFrames);

private:
    struct BangSlot {
        float level = 0.0f;
        float pitch = 1.0f;
        float far = 1500.0f;
        bool thunder = false;
    };

    std::array<std::atomic<float>, kVoices * 3> hiss_{};
    std::mutex bangMtx_;
    std::array<BangSlot, kSlots> bangs_{};
    std::atomic<float> clickTrigger_{0.0f};
    AAudioStream* stream_ = nullptr;
    int32_t sampleRate_ = 48000;

    uint32_t seed_ = 22222u;
    float hold_ = 0.0f, t_ = 0.0f;
    double phase_ = 1.0;
    float lp_ = 0.0f, lp2_ = 0.0f, clickVal_ = 0.0f;
    float level_ = 0.0f, ab_ = 0.0f, ph1_ = 0.0f, whine_ = 0.0f;
    float ph3_ = 0.0f, beat_ = 0.0f;
    float gun_ = 0.0f, gunPitch_ = 1.0f, gunPhase_ = 0.0f, gunLP_ = 0.0f, gunDull_ = 0.0f;
    HissVoice v_[kVoices];
    BlastVoice blasts_[kBlastVoices];
    ThunderVoice claps_[kClapVoices];

    void postBang(float v, float pitch, float far, bool isThunder) {
        if (v <= 0.0f) return;
        std::lock_guard<std::mutex> lk(bangMtx_);
        int best = 0;
        for (int i = 1; i < kSlots; ++i) {
            if (bangs_[i].level < bangs_[best].level) best = i;
        }
        if (bangs_[best].level < v) {
            bangs_[best] = {v, pitch, far, isThunder};
        }
    }
};

} // namespace dws

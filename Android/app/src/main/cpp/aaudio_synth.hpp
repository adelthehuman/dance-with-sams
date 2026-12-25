#pragma once

#include <atomic>
#include <array>
#include <cstdint>
#include <aaudio/AAudio.h>
#include "core/acoustics.hpp"

namespace dws {

class AAudioSynth {
public:
    enum class Tone : int { None = 0, Tracked, Launch, PullUp };
    static constexpr int kVoices = 3;

    std::atomic<bool> muted{false};
    std::atomic<float> engineLevel{0.0f};
    std::atomic<float> afterburner{0.0f};
    std::atomic<int> tone{0};
    std::atomic<float> rain{0.0f};

    AAudioSynth() = default;
    ~AAudioSynth() { stop(); }

    void setHiss(int i, float level, float pitch) {
        if (i < 0 || i >= kVoices) return;
        hiss_[i * 2 + 1].store(pitch, std::memory_order_relaxed);
        hiss_[i * 2].store(level, std::memory_order_relaxed);
    }

    void boom(float v) {
        float cur = boomTrigger_.load(std::memory_order_relaxed);
        while (v > cur && !boomTrigger_.compare_exchange_weak(cur, v, std::memory_order_relaxed)) {}
    }

    void click() { clickTrigger_.store(1.0f, std::memory_order_relaxed); }

    void silence() {
        engineLevel.store(0.0f, std::memory_order_relaxed);
        afterburner.store(0.0f, std::memory_order_relaxed);
        tone.store(static_cast<int>(Tone::None), std::memory_order_relaxed);
        rain.store(0.0f, std::memory_order_relaxed);
        for (int i = 0; i < kVoices; ++i) hiss_[i * 2].store(0.0f, std::memory_order_relaxed);
    }

    void start();
    void stop();

    aaudio_data_callback_result_t onAudioReady(float* out, int32_t numFrames);

private:
    std::array<std::atomic<float>, kVoices * 2> hiss_{};
    std::atomic<float> boomTrigger_{0.0f};
    std::atomic<float> clickTrigger_{0.0f};
    AAudioStream* stream_ = nullptr;

    uint32_t seed_ = 22222u;
    float hold_ = 0.0f, t_ = 0.0f;
    uint64_t count_ = 0;
    float lp_ = 0.0f, lp2_ = 0.0f, boomLP_ = 0.0f, boomVal_ = 0.0f, clickVal_ = 0.0f;
    float level_ = 0.0f, ab_ = 0.0f, ph1_ = 0.0f, whine_ = 0.0f;
    HissVoice v0_, v1_, v2_;
};

} // namespace dws

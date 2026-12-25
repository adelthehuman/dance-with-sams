#pragma once

#include <atomic>
#include <thread>
#include <array>
#include "../core/acoustics.hpp"

namespace dws {

class AudioEngine {
public:
    enum class Tone : int { None = 0, Tracked, Launch, PullUp };
    static constexpr int kVoices = 3;

    std::atomic<bool> muted{false};
    std::atomic<float> engineLevel{0.0f};
    std::atomic<float> afterburner{0.0f};
    std::atomic<int> tone{0};
    std::atomic<float> rain{0.0f};

    AudioEngine() = default;
    ~AudioEngine() { stop(); }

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

private:
    std::array<std::atomic<float>, kVoices * 2> hiss_{};
    std::atomic<float> boomTrigger_{0.0f};
    std::atomic<float> clickTrigger_{0.0f};
    std::atomic<bool> running_{false};
    std::thread thread_;

    void renderLoop();
};

} // namespace dws

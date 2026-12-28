#pragma once

#include <cmath>
#include <algorithm>
#include <utility>
#include "math.hpp"

namespace dws {

// Turns a stick, d-pad or arrow keys into single menu steps: one at once, then repeating while held.
struct MenuPad {
    static constexpr float kPress = 0.55f;
    static constexpr float kRelease = 0.35f;
    static constexpr float kDelay = 0.42f;
    static constexpr float kEvery = 0.16f;

    int x = 0, y = 0;
    float clock = 0.0f;
    bool waiting = false;

    void reset() {
        x = 0;
        y = 0;
        waiting = true;
    }

    // x right, y down. Returns the step to take this frame.
    std::pair<int, int> step(float dt, float ix, float iy) {
        if (waiting) {
            if (std::max(std::fabs(ix), std::fabs(iy)) < kRelease) waiting = false;
            return {0, 0};
        }
        if (ix * static_cast<float>(x) + iy * static_cast<float>(y) > kRelease) {
            clock -= dt;
            if (clock > 0.0f) return {0, 0};
            clock += kEvery;
            return {x, y};
        }
        x = 0;
        y = 0;
        if (std::max(std::fabs(ix), std::fabs(iy)) <= kPress) return {0, 0};
        if (std::fabs(ix) > std::fabs(iy)) x = ix > 0.0f ? 1 : -1;
        else y = iy > 0.0f ? 1 : -1;
        clock = kDelay;
        return {x, y};
    }
};

// Power on a controller: hold a trigger to speed up or slow down, let go and the slider eases back to idle.
namespace PadPower {
    constexpr float kIdle = 0.22f;
    constexpr float kFall = 0.2f;
    constexpr float kRise = 0.5f;

    inline float step(float v, float trigger, float rate, float dt) {
        if (trigger != 0.0f) return clampf(v + trigger * rate * dt, 0.0f, 1.0f);
        return v > kIdle ? std::max(kIdle, v - kFall * dt) : std::min(kIdle, v + kRise * dt);
    }
}

} // namespace dws

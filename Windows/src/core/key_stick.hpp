#pragma once

#include <cmath>
#include <algorithm>

namespace dws {

struct KeyStick {
    static constexpr float kPress = 0.32f;
    static constexpr float kRelease = 0.14f;
    float x = 0.0f;
    float y = 0.0f;

    void step(float dt, float wx, float wy) {
        x = move(x, wx, dt);
        y = move(y, wy, dt);
    }

    void centre() { x = 0.0f; y = 0.0f; }

private:
    static float move(float v, float want, float dt) {
        bool back = (want == 0.0f) || (v * want < 0.0f);
        if (back) {
            float n = std::max(0.0f, std::fabs(v) - dt / kRelease);
            return v < 0.0f ? -n : n;
        }
        return v < want ? std::min(want, v + dt / kPress) : std::max(want, v - dt / kPress);
    }
};

} // namespace dws

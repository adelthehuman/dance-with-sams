#pragma once

#include <cmath>
#include <algorithm>
#include "math.hpp"
#include "aircraft.hpp"
#include "threats.hpp"

namespace dws {

struct SoundWave {
    V3 pos;
    float born = 0.0f;
    float loud = 0.0f;
    float reach = 0.0f;
};

namespace Acoustics {
    constexpr float kSpeed = 343.0f;
    constexpr float kHissRange = 3200.0f;

    inline float doppler(const V3& source, const V3& sv, const V3& listener, const V3& lv) {
        V3 r = listener - source;
        float closing = dot(sv - lv, r / std::max(length(r), 0.1f));
        return std::exp(std::tanh(closing / 450.0f));
    }

    struct Hiss {
        float level = 0.0f;
        float pitch = 1.0f;
    };

    inline Hiss hiss(const Missile& m, const Aircraft& jet) {
        float nearVal = clampf(1.0f - distance(m.pos, jet.pos) / kHissRange, 0.0f, 1.0f);
        return {
            nearVal * nearVal * (m.burning() ? 1.0f : 0.7f),
            doppler(m.pos, m.vel, jet.pos, jet.vel)
        };
    }
}

struct HissVoice {
    static constexpr float kRate = 11025.0f;
    static constexpr float kCentre = 1300.0f;

    float low = 0.0f;
    float band = 0.0f;
    float level = 0.0f;
    float pitch = 1.0f;

    float next(float noise, float l, float p) {
        if (level < 0.001f) pitch = p;
        level += (l - level) * 0.003f;
        pitch += (p - pitch) * 0.004f;
        if (level <= 0.0005f) {
            low = 0.0f;
            band = 0.0f;
            return 0.0f;
        }
        float f = 2.0f * std::sin(kPi * std::min(kCentre * pitch, 1800.0f) / kRate);
        float high = noise - low - 0.42f * band;
        band += f * high;
        low += f * band;
        float air = clampf(pitch - 1.38f, 0.0f, 1.0f);
        return (band * 0.5f + high * 0.4f * air) * level;
    }
};

} // namespace dws

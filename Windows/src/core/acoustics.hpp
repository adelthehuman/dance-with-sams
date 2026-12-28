#pragma once

#include <cmath>
#include <cstdint>
#include <algorithm>
#include <optional>
#include <limits>
#include "math.hpp"
#include "aircraft.hpp"
#include "threats.hpp"
#include "flight_log.hpp"

namespace dws {

struct SoundWave {
    V3 pos;
    float born = 0.0f;
    float loud = 0.0f;
    float reach = 0.0f;
    bool thunder = false;
};

struct HissVoice {
    static constexpr float kRate = 11025.0f;
    static constexpr float kCentre = 1300.0f;

    float low = 0.0f;
    float band = 0.0f;
    float level = 0.0f;
    float pitch = 1.0f;
    float dull = 0.0f;

    float next(float noise, float l, float p, float open = 1.0f) {
        if (level < 0.001f) pitch = p;
        level += (l - level) * 0.003f;
        pitch += (p - pitch) * 0.004f;
        if (level <= 0.0005f) {
            low = 0.0f;
            band = 0.0f;
            dull = 0.0f;
            return 0.0f;
        }
        float f = 2.0f * std::sin(kPi * std::min(kCentre * pitch, 1800.0f) / kRate);
        float high = noise - low - 0.42f * band;
        band += f * high;
        low += f * band;
        float air = clampf(pitch - 1.38f, 0.0f, 1.0f);
        dull += ((band * 0.5f + high * 0.4f * air) * level - dull) * open;
        return dull;
    }
};

struct BlastVoice {
    float level = 0.0f;
    float pitch = 1.0f;
    float bright = 1.0f;
    float low = 0.0f;

    void start(float l, float p, float far) {
        level = l;
        pitch = p;
        bright = 2.0f * std::exp(-far / 700.0f) + 1.0f / (1.0f + far / 4000.0f);
    }

    float next(float noise) {
        if (level <= 0.01f) {
            level = 0.0f;
            low = 0.0f;
            return 0.0f;
        }
        low += (noise - low) * std::min(0.7f, (0.02f + 0.12f * level) * pitch * bright);
        float out = std::tanh(low * level * 2.6f);
        level *= 1.0f - 0.00015f * pitch;
        return out;
    }
};

struct ThunderVoice {
    float level = 0.0f;
    float pitch = 1.0f;
    float far = 0.0f;
    float t = 0.0f;
    float span = 0.0f;
    float wait = 0.0f;
    uint32_t seed = 1u;
    float want = 0.0f;
    float body = 0.0f;
    float snap = 0.0f;
    float low = 0.0f;
    float low2 = 0.0f;

    void start(float l, float p, float f, uint32_t s) {
        *this = ThunderVoice{};
        level = l;
        pitch = p;
        far = f;
        seed = s | 1u;
        span = lerpf(2.6f, 5.5f, std::min(1.0f, far / 7000.0f));
    }

    void hush() {
        level *= 0.9994f;
        if (level < 0.005f) level = 0.0f;
    }

    float next(float noise) {
        if (level <= 0.0f) return 0.0f;
        constexpr float step = 1.0f / HissVoice::kRate;
        float away = std::min(1.0f, far / 7000.0f);
        if (wait <= 0.0f && t < span) {
            float s = (t == 0.0f ? 1.0f : roll(0.35f, 1.0f)) * (1.0f - 0.65f * t / span);
            want = std::max(want, s);
            snap = std::max(snap, s * std::exp(-far / 1500.0f));
            wait = roll(0.07f, 0.5f) * (1.0f + away);
        }
        t += step;
        wait -= step;
        body += (want - body) * lerpf(0.05f, 0.0012f, away);
        want *= 1.0f - step / lerpf(0.35f, 0.8f, away);
        snap *= 1.0f - step / 0.05f;
        if (t > span && body < 0.01f) {
            level = 0.0f;
            return 0.0f;
        }
        float a = 1.0f - std::exp(-2.0f * kPi * pitch * (170.0f + 1500.0f / (1.0f + far / 900.0f)) * (0.5f + 0.5f * body) * step);
        low += (noise - low) * a;
        low2 += (low - low2) * a;
        return (std::tanh(low2 * 3.5f / std::sqrt(a) * body * 1.2f) * 0.62f + noise * snap * 0.55f) * level;
    }

private:
    float roll(float a, float b) {
        seed = seed * 1664525u + 1013904223u;
        return lerpf(a, b, static_cast<float>(seed >> 16) / 65536.0f);
    }
};

namespace Acoustics {
    constexpr float kSpeed = 343.0f;
    constexpr float kHissRange = 3200.0f;
    constexpr float kHissSpeed = 1500.0f;

    inline float doppler(const V3& source, const V3& sv, const V3& listener, const V3& lv) {
        V3 r = listener - source;
        float closing = dot(sv - lv, r / std::max(length(r), 0.1f));
        return std::exp(std::tanh(closing / 450.0f));
    }

    inline float loudness(float d, float half, float reach) {
        return clampf((reach - d) / (reach * 0.3f), 0.0f, 1.0f) / (1.0f + d / half);
    }

    inline float openness(float far) {
        return 1.0f - std::exp(-2.0f * kPi * 5500.0f / (1.0f + far / 900.0f) / HissVoice::kRate);
    }

    struct Hiss {
        float level = 0.0f;
        float pitch = 1.0f;
        float far = 0.0f;
    };

    inline std::optional<Hiss> hiss(const FlightLog::Track& k, float now, const Aircraft& jet) {
        float end = std::min(k.end.has_value() ? *k.end : now, now);
        float litVal = k.lit.has_value() ? *k.lit : std::numeric_limits<float>::infinity();
        float first = std::max(litVal, now - kHissRange / kHissSpeed);
        constexpr float dt = 0.1f;

        auto shortFn = [&](float t) -> std::optional<float> {
            auto p = k.pos(t);
            if (!p) return std::nullopt;
            return distance(*p, jet.pos) - kHissSpeed * (now - t);
        };

        if (end <= first) return std::nullopt;
        auto aheadOpt = shortFn(end);
        if (!aheadOpt || *aheadOpt <= 0.0f) return std::nullopt;
        float ahead = *aheadOpt;
        float t = end;
        while (t > first) {
            float u = std::max(first, t - dt);
            auto fOpt = shortFn(u);
            if (!fOpt) return std::nullopt;
            float f = *fOpt;
            if (f <= 0.0f) {
                float at = u + (t - u) * (-f) / std::max(ahead - f, 1e-3f);
                float from = std::max(k.born, at - 0.2f);
                auto p = k.pos(at);
                auto q = k.pos(from);
                if (!p || !q) return std::nullopt;
                V3 v = (*p - *q) / std::max(at - from, 1e-2f);
                float d = distance(*p, jet.pos);
                float nearVal = clampf(1.0f - d / kHissRange, 0.0f, 1.0f);
                float factor = (k.kind == FlightLog::Track::Kind::Bomb || at - k.born < Missile::kBoostTime) ? 1.0f : 0.7f;
                return Hiss{nearVal * nearVal * factor, doppler(*p, v, jet.pos, jet.vel), d};
            }
            ahead = f;
            t = u;
        }
        return std::nullopt;
    }
}

} // namespace dws

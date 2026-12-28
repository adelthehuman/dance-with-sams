#pragma once

#include <cmath>
#include <algorithm>
#include "math.hpp"

namespace dws {

// The ring a blast drives across the ground. A bomb's is a quick puff of dust; the nuclear one crosses miles.
struct Shock {
    static constexpr float kBombLife = 1.1f;
    static constexpr float kNukeLife = 12.0f;
    static constexpr float kSafeRadius = 8400.0f;

    V3 pos{};
    float born = 0.0f;
    bool nuclear = false;
    bool reachedJet = false;
    bool hit = false;

    Shock() = default;
    Shock(const V3& p, float b, bool n) : pos(p), born(b), nuclear(n) {}

    float life() const { return nuclear ? kNukeLife : kBombLife; }

    float radius(float t) const {
        float a = std::max(0.0f, t - born);
        return nuclear
            ? 800.0f * a + 1800.0f * (1.0f - std::exp(-a / 2.0f))
            : 170.0f * (1.0f - std::exp(-a / 0.35f));
    }

    static float reachTime() {
        static const float kT = []() {
            float t = 0.0f;
            Shock s(V3{}, 0.0f, true);
            while (s.radius(t) < kSafeRadius) t += 0.02f;
            return t;
        }();
        return kT;
    }
};

} // namespace dws

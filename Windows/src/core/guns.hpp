#pragma once

#include <optional>
#include <vector>
#include <utility>
#include <algorithm>
#include "math.hpp"
#include "aircraft.hpp"
#include "terrain.hpp"
#include "acoustics.hpp"

namespace dws {

struct Round {
    V3 pos;
    V3 vel;
    float age = 0.0f;
    bool orange = false;
};

// Close-in weapon system: a radar-aimed rotary cannon.
class CIWS {
public:
    static constexpr float kMuzzle = 1050.0f;
    static constexpr float kRate = 40.0f;
    static constexpr float kDamage = 0.15f;
    static constexpr float kSpread = 0.0016f;
    static constexpr float kRoundLife = 4.2f;

    struct Burst { float from, to; };
    struct Heard { float level, pitch, far; };

    V3 pos;
    std::optional<int> mount;
    bool dead = false;
    V3 aim{0.0f, 0.5f, -1.0f};
    bool firing = false;
    std::vector<Burst> bursts;

    CIWS(const V3& pos_, std::optional<int> mount_, float wait)
        : pos(pos_), mount(mount_), pause_(wait) {}

    V3 muzzlePos() const { return pos + V3{0.0f, 3.2f, 0.0f}; }

    std::optional<Round> step(float dt, const Aircraft& jet, const Terrain& terrain, float range, RNG& rng) {
        clock_ += dt;
        firing = false;
        if (dead || !jet.alive || jet.onGround) return std::nullopt;
        V3 mp = muzzlePos();
        V3 d = jet.pos - mp;
        float dist = length(d);
        if (dist >= range * 1.5f) {
            seenVel_ = jet.vel;
            return std::nullopt;
        }
        seenVel_ += (jet.vel - seenVel_) * std::min(1.0f, dt / 0.5f);
        look_ -= dt;
        if (look_ <= 0.0f) {
            look_ = 0.25f;
            visible_ = terrain.lineOfSight(mp, jet.pos);
        }
        if (!visible_) return std::nullopt;

        float t = dist / kMuzzle;
        for (int k = 0; k < 2; ++k) {
            t = length(d + seenVel_ * t) / kMuzzle;
        }
        aim = normalize(d + seenVel_ * t + V3{0.0f, 0.5f * kGravity * t * t, 0.0f});
        if (burst_ <= 0.0f && dist >= range) return std::nullopt;
        if (burst_ <= 0.0f) {
            pause_ -= dt;
            if (pause_ <= 0.0f) {
                burst_ = rng.f(0.7f, 1.2f);
                pause_ = rng.f(2.0f, 3.6f);
                bursts.push_back({clock_, clock_});
                if (bursts.size() > 4) bursts.erase(bursts.begin());
            }
            return std::nullopt;
        }
        burst_ -= dt;
        nextRound_ -= dt;
        firing = true;
        if (!bursts.empty()) bursts.back().to = clock_;
        if (nextRound_ > 0.0f) return std::nullopt;
        nextRound_ += 1.0f / kRate;
        count_ += 1;
        if (nextRound_ < 0.0f) nextRound_ = 0.0f;
        constexpr float e = kSpread;
        V3 dir = normalize(aim + V3{rng.f(-e, e), rng.f(-e, e), rng.f(-e, e)});
        return Round{mp + dir * 4.0f, dir * kMuzzle, 0.0f, (count_ % 3) != 0};
    }

    Heard heard(const Aircraft& jet) const {
        V3 p = jet.pos;
        float r = distance(p, pos);
        float t = clock_ - r / Acoustics::kSpeed;
        bool active = false;
        for (const auto& b : bursts) {
            if (b.from <= t && t <= b.to) { active = true; break; }
        }
        if (!active) return {0.0f, 1.0f, r};
        float nearVal = clampf(1.0f - r / 6000.0f, 0.0f, 1.0f);
        return {nearVal * nearVal, Acoustics::doppler(pos, V3{}, p, jet.vel), r};
    }

private:
    V3 seenVel_{};
    float burst_ = 0.0f;
    float pause_ = 0.0f;
    float nextRound_ = 0.0f;
    int count_ = 0;
    float clock_ = 0.0f;
    bool visible_ = false;
    float look_ = 0.0f;
};

} // namespace dws

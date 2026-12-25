#pragma once

#include <optional>
#include <utility>
#include <algorithm>
#include "math.hpp"
#include "aircraft.hpp"
#include "terrain.hpp"

namespace dws {

struct Round {
    V3 pos;
    V3 vel;
    float age = 0.0f;
    bool orange = false;
};

struct Shell {
    V3 pos;
    float timer = 0.0f;
};

class AAGun {
public:
    static constexpr float kMuzzle = 950.0f;
    static constexpr float kShellSpeed = 650.0f;
    static constexpr float kFlakRange = 4600.0f;
    static constexpr float kFlakFloor = 550.0f;
    static constexpr float kFlakCeiling = 4200.0f;

    V3 pos;
    std::optional<int> mount;
    bool dead = false;
    V3 aim{0.0f, 0.5f, -1.0f};

    AAGun(const V3& pos_, std::optional<int> mount_, float wait)
        : pos(pos_), mount(mount_), pause_(wait), nextShell_(wait + 1.0f) {}

    V3 muzzlePos() const { return pos + V3{0.0f, 2.4f, 0.0f}; }

    struct Shot {
        std::optional<Round> round;
        std::optional<Shell> shell;
    };

    Shot step(float dt, const Aircraft& jet, const Terrain& terrain, float range, RNG& rng) {
        if (dead || !jet.alive || jet.onGround) return {};
        V3 mp = muzzlePos();
        V3 d = jet.pos - mp;
        float dist = length(d);
        if (dist >= kFlakRange + 600.0f) {
            seenVel_ = jet.vel;
            return {};
        }
        seenVel_ += (jet.vel - seenVel_) * std::min(1.0f, dt / 0.6f);
        look_ -= dt;
        if (look_ <= 0.0f) {
            look_ = 0.25f;
            visible_ = terrain.lineOfSight(mp, jet.pos);
        }
        if (!visible_) return {};

        float t = dist / kMuzzle;
        for (int k = 0; k < 2; ++k) {
            t = length(d + seenVel_ * t) / kMuzzle;
        }
        aim = normalize(d + seenVel_ * t + V3{0.0f, 0.5f * kGravity * t * t, 0.0f});

        float height = jet.pos.y - terrain.surface(jet.pos);
        Shot out;
        if (dist < range && height < 1100.0f) {
            if (burst_ > 0.0f) {
                burst_ -= dt;
                nextRound_ -= dt;
                if (nextRound_ <= 0.0f) {
                    nextRound_ = 0.283f;
                    count_ += 1;
                    constexpr float e = 0.013f;
                    V3 dir = normalize(aim + V3{rng.f(-e, e), rng.f(-e, e), rng.f(-e, e)});
                    out.round = Round{mp + dir * 4.0f, dir * kMuzzle, 0.0f, (count_ % 2) == 0};
                }
                if (burst_ <= 0.0f) {
                    pause_ = rng.f(1.6f, 3.2f);
                }
            } else {
                pause_ -= dt;
                if (pause_ <= 0.0f) {
                    burst_ = rng.f(0.8f, 1.5f);
                }
            }
        }
        nextShell_ -= dt;
        if (nextShell_ <= 0.0f && dist < kFlakRange && height > kFlakFloor && height < kFlakCeiling) {
            nextShell_ = rng.f(1.5f, 2.7f);
            float ft = dist / kShellSpeed;
            float e = 24.0f + ft * 11.0f;
            V3 p = jet.pos + seenVel_ * ft + V3{rng.f(-e, e), rng.f(-e, e) * 0.7f, rng.f(-e, e)};
            out.shell = Shell{p, ft};
        }
        return out;
    }

private:
    V3 seenVel_{};
    float burst_ = 0.0f;
    float pause_ = 0.0f;
    float nextRound_ = 0.0f;
    float nextShell_ = 0.0f;
    int count_ = 0;
    bool visible_ = false;
    float look_ = 0.0f;
};

} // namespace dws

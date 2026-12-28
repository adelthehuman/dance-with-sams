#pragma once

#include <vector>
#include <memory>
#include <optional>
#include <cmath>
#include <algorithm>
#include "math.hpp"
#include "aircraft.hpp"
#include "terrain.hpp"
#include "flight_log.hpp"

namespace dws {

class SAMSite {
public:
    enum class State { Search, Track, Guide, Dead };
    static constexpr float kDetectRange = 10000.0f;
    static constexpr float kLaunchRange = 8200.0f;
    static constexpr float kMinRange = 900.0f;

    V3 pos;
    State state = State::Search;
    float radarYaw = 0.0f;
    float elevation = 0.6f;
    float seen = 0.0f;
    float lost = 9.0f;
    float notch = 0.0f;
    bool los = false;
    bool inReach = false;
    float losTimer = 0.0f;
    int rounds = 3;
    int spares = 0;
    float cooldown = 0.0f;
    float reload = 0.0f;
    float lockTime = 2.5f;
    bool ambush = false;
    bool shield = false;
    bool awake = true;

    SAMSite(const V3& pos_, float yaw_, float lockTime_, bool ambush_ = false, bool shield_ = false)
        : pos(pos_), radarYaw(yaw_), losTimer(std::fabs(yaw_) * 0.03f),
          lockTime(lockTime_), ambush(ambush_), shield(shield_), awake(!ambush_) {}

    bool alive() const { return state != State::Dead; }
    V3 antenna() const { return pos + V3{0.0f, 9.0f, 0.0f}; }
    bool illuminating() const { return alive() && seen > 0.0f && lost < 1.0f; }

    void snap() {
        seen = std::max(seen, 1.0f);
        lost = 0.0f;
        state = State::Track;
    }

    bool step(float dt, const Aircraft& jet, const Terrain& terrain) {
        if (!alive() || !awake) return false;
        cooldown -= dt;
        if (rounds == 0 && spares > 0) {
            reload -= dt;
            if (reload <= 0.0f) {
                rounds = 3;
                spares -= 1;
            }
        }
        V3 ant = antenna();
        V3 rel = jet.pos - ant;
        float range = length(rel);
        V3 dir = rel / std::max(range, 1.0f);
        losTimer -= dt;
        if (losTimer <= 0.0f) {
            losTimer = 0.1f;
            los = range < kDetectRange * 1.1f && terrain.lineOfSight(ant, jet.pos);
        }

        float agl = jet.pos.y - terrain.surface(jet.pos);
        float normal = kDetectRange * lerpf(0.5f, 1.0f, sstep(40.0f, 250.0f, agl));
        float detect = normal * (state == State::Guide ? 1.0f : jet.signature);
        bool hidden = range > normal * jet.stealth;
        if (std::fabs(dot(jet.vel, dir)) < 32.0f && dir.y < 0.1f) notch += dt;
        else notch = 0.0f;

        inReach = jet.alive && los && range < normal && notch < 0.8f && range > kMinRange && range < kLaunchRange;
        if (jet.alive && los && range < detect && notch < 0.8f) {
            seen += dt;
            lost = 0.0f;
        } else {
            lost += dt;
            if (lost > 1.0f) seen = 0.0f;
        }

        if (seen > 0.8f) {
            if (state == State::Search) state = State::Track;
            float want = std::atan2(rel.x, -rel.z);
            float d = want - radarYaw;
            d = std::atan2(std::sin(d), std::cos(d));
            radarYaw += clampf(d, -2.5f * dt, 2.5f * dt);
            elevation += (clampf(std::asin(dir.y), 0.3f, 1.2f) - elevation) * dt * 2.0f;
        } else {
            state = State::Search;
            radarYaw += dt * 1.6f;
        }

        return state != State::Search && seen > lockTime && lost == 0.0f && !hidden && cooldown <= 0.0f
            && rounds > 0 && range > kMinRange && range < kLaunchRange;
    }
};

struct Decoy {
    V3 pos;
    V3 vel;
    float age = 0.0f;

    Decoy(const V3& p, const V3& v) : pos(p), vel(v) {}
    void step(float dt) {
        age += dt;
        vel *= 1.0f - std::min(1.0f, dt * 2.5f);
        vel.y -= 2.0f * dt;
        pos += vel * dt;
    }
};

struct Trail {
    static constexpr float kLife = 14.0f;
    struct Point { V3 pos; float born; float strength; };
    std::vector<Point> points;
    std::optional<Point> head;
};

class Missile {
public:
    static constexpr float kBoostTime = 3.6f;
    static constexpr float kBoostAccel = 290.0f;
    static constexpr float kMaxG = 60.0f;
    static constexpr float kGrip = 0.55e-3f;
    static constexpr float kTurnDrag = 380.0f;
    static constexpr float kNavConstant = 2.6f;
    static constexpr float kFinLag = 0.12f;
    static constexpr float kFuzeRadius = 12.0f;
    static constexpr float kHomingRange = 2780.0f;

    struct FiredState {
        float yaw = 0.0f;
        float elevation = 0.0f;
        int rounds = 0;
    };

    V3 pos;
    V3 prevPos;
    V3 vel;
    float age = 0.0f;
    bool guiding = true;
    bool homing = false;
    float lostFor = 0.0f;
    bool done = false;
    bool passed = false;
    bool hit = false;
    std::shared_ptr<Decoy> decoy;
    float distracted = 0.0f;
    std::shared_ptr<Trail> trail = std::make_shared<Trail>();
    std::vector<FlightFrame> path;
    FiredState fired{};
    std::shared_ptr<FlightLog::Track> track;
    SAMSite* site = nullptr;

    Missile(SAMSite* site_, const V3& aim) : site(site_) {
        pos = site->pos + V3{0.0f, 7.0f, 0.0f};
        prevPos = pos;
        V3 d = normalize(aim - pos);
        d.y = std::max(d.y, 0.32f);
        vel = normalize(d) * 45.0f;
    }

    bool fooled() const { return decoy != nullptr && distracted <= 0.0f; }
    float speed() const { return length(vel); }
    float turnLimit() const {
        float s = speed();
        return std::min(kMaxG * kGravity, kGrip * s * s * std::exp(-std::max(0.0f, pos.y) / 9000.0f));
    }
    bool burning() const { return age < kBoostTime; }

    Missile copy() const {
        Missile m(site, pos + vel);
        m.pos = pos; m.prevPos = prevPos; m.vel = vel; m.age = age; m.guiding = guiding; m.homing = homing;
        m.lostFor = lostFor; m.passed = passed; m.accel_ = accel_; m.decoy = decoy; m.distracted = distracted;
        return m;
    }

    static V3 intercept(const V3& o, const V3& p, const V3& v, float s) {
        V3 r = p - o;
        float a = dot(v, v) - s * s;
        float b = 2.0f * dot(r, v);
        float c = dot(r, r);
        float disc = b * b - 4.0f * a * c;
        if (disc <= 0.0f || std::fabs(a) <= 1.0f) return p;
        float q = std::sqrt(disc);
        float t1 = (-b - q) / (2.0f * a);
        float t2 = (-b + q) / (2.0f * a);
        float best = std::numeric_limits<float>::infinity();
        if (t1 > 0.0f) best = std::min(best, t1);
        if (t2 > 0.0f) best = std::min(best, t2);
        if (!std::isfinite(best)) best = 0.0f;
        return p + v * std::min(best, 20.0f);
    }

    float step(float dt, const Aircraft& jet) {
        age += dt;
        float v = std::max(speed(), 1.0f);
        V3 dir = vel / v;
        if (distracted > 0.0f) {
            distracted -= dt;
            if (distracted <= 0.0f) decoy.reset();
        }
        V3 goal = decoy ? decoy->pos : jet.pos;
        V3 goalVel = decoy ? decoy->vel : jet.vel;
        V3 r = goal - pos;
        float range = std::max(length(r), 0.1f);
        V3 rv = goalVel - vel;
        float closing = -dot(r, rv) / range;

        if (guiding) {
            if (distance(jet.pos, pos) < kHomingRange && dot(r / range, dir) > 0.42f && (site->illuminating() || homing)) {
                homing = true;
            }
            if (!(homing || site->illuminating()) || (age > 1.2f && dot(r / range, dir) < 0.42f)) {
                guiding = false;
            }
        }
        if (!guiding) lostFor += dt;

        V3 cmd{};
        if (guiding && age > 0.35f) {
            V3 omega = cross(r, rv) / (range * range);
            cmd = cross(omega, r / range) * (kNavConstant * std::max(closing, 150.0f));
            cmd.y += kGravity;
            cmd -= dir * dot(cmd, dir);
            float limit = turnLimit();
            float l = length(cmd);
            if (l > limit) cmd *= (limit / l);
        }
        accel_ += (cmd - accel_) * std::min(1.0f, dt / kFinLag);

        float lat2 = lengthSq(accel_);
        float axial = -4e-5f * v * v - kTurnDrag * lat2 / std::max(v * v, 1e4f);
        if (burning()) axial += kBoostAccel;
        vel += (accel_ + dir * axial + V3{0.0f, -kGravity, 0.0f}) * dt;
        pos += vel * dt;

        V3 q = jet.pos - pos + (vel - jet.vel) * dt;
        V3 qv = jet.vel - vel;
        float t = clampf(-dot(q, qv) / std::max(lengthSq(qv), 1.0f), 0.0f, dt);
        return length(q + qv * t);
    }

private:
    V3 accel_{};
};

} // namespace dws

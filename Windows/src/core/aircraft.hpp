#pragma once

#include <cmath>
#include <algorithm>
#include "math.hpp"
#include "airframe.hpp"

namespace dws {

struct FlightInput {
    float roll = 0.0f;     // +1 = roll right
    float pitch = 0.0f;    // +1 = pull, nose up
    float throttle = 0.7f;
    float rudder = 0.0f;   // +1 = nose right
};

struct FlightFrame {
    float t = 0.0f;
    V3 pos{};
    V3 vel{};
};

struct Aircraft {
    static constexpr float kAbThreshold = 0.8f;
    static constexpr float kBrakeZone = 0.12f;
    static constexpr float kCornerSpeed = 160.0f;
    static constexpr float kMaxG = 22.0f;
    static constexpr float kTank = 1000.0f;

    Airframe kind = Airframe::Striker;
    float stealth = 1.0f;
    float signature = 1.0f;

    V3 pos{0.0f, 1000.0f, 0.0f};
    V3 vel{0.0f, 0.0f, -280.0f};
    Quat rot{0.0f, 0.0f, 0.0f, 1.0f};
    float engine = 0.7f;
    float rollRate = 0.0f;
    float g = 1.0f;
    float hp = 100.0f;
    bool alive = true;
    bool stalled = false;
    float stall = 0.0f;
    float gear = 0.0f;
    float flaps = 0.0f;
    bool onGround = false;
    float climbOut = 0.0f;
    float fuel = 1.0f;
    float brake = 0.0f;
    float sweep = 0.0f;
    float beta = 0.0f;
    V3 jolt{};
    float stallClock = 0.0f;

    void setKind(Airframe k) {
        kind = k;
        stealth = airframeSignature(k);
        signature = stealth;
    }

    float shownG() const { return g > 1.0f ? 1.0f + (g - 1.0f) * 8.0f / (kMaxG - 1.0f) : g; }

    void burn(float dt) {
        float rate = engine <= kAbThreshold
            ? 0.3f + engine
            : 1.1f + (engine - kAbThreshold) / (1.0f - kAbThreshold) * 1.4f;
        fuel = std::max(0.0f, fuel - rate * dt / kTank);
    }

    static float sweepFor(float v) { return sstep(165.0f, 310.0f, v); }

    V3 fwd() const { return rot.act({0.0f, 0.0f, -1.0f}); }
    V3 up() const { return rot.act({0.0f, 1.0f, 0.0f}); }
    V3 right() const { return rot.act({1.0f, 0.0f, 0.0f}); }
    float speed() const { return length(vel); }
    bool afterburner() const { return engine > kAbThreshold + 0.02f; }
    float heading() const { V3 f = fwd(); return std::atan2(f.x, -f.z); }
    float pitchAngle() const { return std::asin(clampf(fwd().y, -1.0f, 1.0f)); }
    float bankAngle() const { return std::atan2(-right().y, up().y); }

    float thrust() const {
        if (fuel <= 0.0f) return 0.0f;
        return engine <= kAbThreshold
            ? 0.4f + std::max(0.0f, engine - kBrakeZone) / (kAbThreshold - kBrakeZone) * 8.6f
            : 9.0f + (engine - kAbThreshold) / (1.0f - kAbThreshold) * 6.0f;
    }

    void roll(float dt, const FlightInput& i) {
        engine += (clampf(i.throttle, 0.0f, 1.0f) - engine) * dt / 0.7f;
        brake += ((i.throttle < kBrakeZone ? 1.0f : 0.0f) - brake) * std::min(1.0f, dt / 0.25f);
        float v = flatLength(vel);
        v = std::max(0.0f, v + (thrust() - 0.7f - 2e-4f * v * v - brake * 12.0f - (i.throttle < 0.25f ? 2.0f : 0.0f)) * dt);
        float steer = clampf(i.rudder + i.roll, -1.0f, 1.0f);
        float yaw = heading() + steer * 0.6f * clampf(v / 6.0f, 0.0f, 1.0f) * clampf(30.0f / std::max(v, 1.0f), 0.12f, 1.0f) * dt;
        float nose = v > 55.0f ? clampf(i.pitch, 0.0f, 1.0f) * 0.18f : 0.0f;
        float pitch = pitchAngle() + (nose - pitchAngle()) * std::min(1.0f, dt * 3.0f);
        rot = (Quat::fromAngleAxis(-yaw, {0.0f, 1.0f, 0.0f}) * Quat::fromAngleAxis(pitch, {1.0f, 0.0f, 0.0f})).normalized();
        vel = V3{std::sin(yaw), 0.0f, -std::cos(yaw)} * v;
        pos += vel * dt;
        sweep = std::max(0.0f, sweep - 0.8f * dt);
        g = 1.0f;
        rollRate = 0.0f;
        beta = 0.0f;
        stall = 0.0f;
        stalled = false;
    }

    void step(float dt, const FlightInput& i) {
        float v = std::max(speed(), 30.0f);
        V3 f = fwd(), u = up(), r = right();
        engine += (clampf(i.throttle, 0.0f, 1.0f) - engine) * dt / 0.7f;

        bool flapsOut = flaps > 0.5f;
        bool over = climbOut <= 0.0f && (v < (flapsOut ? 62.0f : 88.0f) || (v < (flapsOut ? 72.0f : 115.0f) && i.pitch > 0.7f));
        stall = clampf(stall + (over ? dt / 0.6f : (v > (flapsOut ? 70.0f : 100.0f) ? -dt / 0.8f : 0.0f)), 0.0f, 1.0f);
        if (stall >= 1.0f) stalled = true;
        else if (stall <= 0.0f) stalled = false;
        stallClock = stalled ? stallClock + dt : 0.0f;

        brake += ((i.throttle < kBrakeZone ? 1.0f : 0.0f) - brake) * std::min(1.0f, dt / 0.25f);

        float wantSweep = (flaps > 0.1f || !airframeSwings(kind)) ? 0.0f : sweepFor(v);
        sweep += clampf(wantSweep - sweep, -0.8f * dt, 0.8f * dt);

        float rollAuthority = clampf(v / 180.0f, 0.35f, 1.0f) * (stalled ? 0.4f : 1.0f);
        float rock = stalled ? std::sin(stallClock * 4.5f) * 0.9f : 0.0f;
        rollRate += (clampf(i.roll, -1.0f, 1.0f) * (3.7f - 1.1f * gear) * airframeRoll(kind) * rollAuthority + rock - rollRate) * std::min(1.0f, dt / 0.1f);

        float cosPitch = std::max(0.05f, std::sqrt(std::max(0.0f, 1.0f - f.y * f.y)));
        float cb = clampf(u.y / cosPitch, -1.0f, 1.0f);
        float trim = cosPitch * (cb > 0.5f ? 1.0f / cb : (cb > 0.0f ? lerpf(1.0f, 2.0f, cb * 2.0f) : lerpf(1.0f, -1.0f, -cb)));

        float corner = lerpf(kCornerSpeed, 135.0f, flaps);
        float kindMaxG = airframeMaxG(kind);
        float nMax = kindMaxG * std::min(1.0f, (v / corner) * (v / corner)) * (stalled ? 0.3f : 1.0f) * (1.0f - 0.5f * gear);
        float p = clampf(i.pitch, -1.0f, 1.0f);
        float want = clampf(p >= 0.0f ? lerpf(trim, kindMaxG, p) : lerpf(trim, -7.0f, -p), -std::min(7.0f, nMax), nMax);
        g += (want - g) * std::min(1.0f, dt / 0.11f);

        float pitchRate = (g * kGravity - kGravity * u.y) / v;
        float slip = clampf(i.rudder, -1.0f, 1.0f) * 0.11f;
        float dBeta = (slip - beta) * std::min(1.0f, dt / 0.25f);
        beta += dBeta;
        float yawRate = -kGravity * r.y / v + dBeta / dt + beta / 0.1f * 2.5f * kGravity / v;
        Quat dq = Quat::fromAngleAxis(rollRate * dt, f)
                * Quat::fromAngleAxis(pitchRate * dt, r)
                * Quat::fromAngleAxis(-yawRate * dt, u);
        if (stalled && f.y > -0.6f) {
            V3 axis = cross(f, {0.0f, -1.0f, 0.0f});
            float l = length(axis);
            if (l > 0.05f) {
                dq = Quat::fromAngleAxis(0.8f * dt, axis / l) * dq;
            }
        }
        if (lengthSq(jolt) > 1e-6f) {
            V3 now = jolt * std::min(1.0f, dt / 0.22f);
            jolt -= now;
            dq = Quat::fromAngleAxis(now.x, r)
               * Quat::fromAngleAxis(-now.y, u)
               * Quat::fromAngleAxis(now.z, f)
               * dq;
        }
        rot = (dq * rot).normalized();

        float drag = 7.9e-5f * airframeDrag(kind) * v * v
                   + 1750.0f * airframeTurnDrag(kind) * g * g / (v * v)
                   + std::fabs(beta) * 25.0f
                   + brake * (3.0f + 2.2e-4f * v * v)
                   + gear * (1.8f + 7e-5f * v * v);
        float thin = clampf(1.0f - (pos.y - 7000.0f) / 6000.0f, 0.0f, 1.0f);
        float aoa = clampf(0.03f * (g - 1.0f) * (200.0f / v) * (200.0f / v), -0.1f, 0.3f);
        V3 wantDir = normalize(fwd() * std::cos(aoa) - up() * std::sin(aoa) - right() * std::sin(beta));
        V3 curDir = vel / std::max(speed(), 1.0f);
        V3 dir = normalize(mix(curDir, wantDir, 1.0f - std::exp(-dt * 8.0f)));
        float nv = std::max(30.0f, v + (thrust() * thin - drag - kGravity * dir.y) * dt);
        vel = dir * nv;
        pos += vel * dt;
    }
};

struct JetFrame {
    float t = 0.0f;
    Aircraft jet;
    float bay = 0.0f;
};

} // namespace dws

#pragma once

#include <vector>
#include <string>
#include <memory>
#include <optional>
#include <functional>
#include <cmath>
#include "math.hpp"
#include "stage.hpp"
#include "difficulty.hpp"
#include "terrain.hpp"
#include "aircraft.hpp"
#include "threats.hpp"
#include "guns.hpp"
#include "acoustics.hpp"
#include "flight_log.hpp"
#include "trophies.hpp"

namespace dws {

struct Route {
    V3 center;
    float radius = 0.0f;
    float phase = 0.0f;
    float speed = 0.0f;
    float bend = 0.0f;

    struct PosYaw { float x, z, yaw; };
    PosYaw at(float t) const {
        auto p = [&](float a) -> V2 {
            float r = radius * (1.0f + 0.18f * std::sin(2.0f * a + bend));
            return {center.x + std::cos(a) * r, center.z + std::sin(a) * r};
        };
        float a = phase + t * speed / radius;
        V2 u = p(a);
        V2 d = p(a + 0.01f) - u;
        return {u.x, u.y, std::atan2(d.x, -d.y)};
    }
};

struct Structure {
    enum class Kind { Bunker, Silo, Hangar, Tower, Ship, Tank, Truck };
    Kind kind;
    V3 pos;
    V3 prevPos;
    V3 half;
    float hp = 100.0f;
    bool primary = false;
    std::optional<Route> route;
    float yaw = 0.0f;
    float prevYaw = 0.0f;

    bool alive() const { return hp > 0.0f; }

    V3 local(const V3& p) const {
        V3 d = p - pos;
        if (yaw == 0.0f) return d;
        float c = std::cos(yaw), s = std::sin(yaw);
        return {d.x * c + d.z * s, d.y, -d.x * s + d.z * c};
    }

    V3 world(const V3& o) const {
        if (yaw == 0.0f) return pos + o;
        float c = std::cos(yaw), s = std::sin(yaw);
        return pos + V3{o.x * c - o.z * s, o.y, o.x * s + o.z * c};
    }
};

struct Bomb {
    V3 pos;
    V3 prevPos;
    V3 vel;
    float age = 0.0f;
    std::optional<V3> aim;
    std::optional<int> target;
    std::shared_ptr<FlightLog::Track> track;
};

struct Particle {
    enum class Look { Smoke, Fire, Spark };
    V3 pos, vel;
    float life, maxLife;
    float size, grow;
    V4 color;
    Look look;
};

struct GameEvent {
    enum class Kind {
        BombAway, Explosion, Launch, Hit, Evaded, Crash,
        TargetDown, Won, NoBombs, Touchdown, Serviced, Chaff
    };
    Kind kind;
    float value = 0.0f;
};

enum class Outcome { Success, ShotDown, Crashed, LeftArea };

struct ApproachAdvice {
    std::string speed;
    std::string height;
    bool good = false;
};

struct ILS {
    float course = 0.0f;
    float slope = 0.0f;
};

struct DropSolution {
    V3 point;
    float time = 0.0f;
};

struct LockResult {
    V3 point;
    std::optional<int> structure;
};

struct StrikeInfo {
    float start = 0.0f;
    int id = 0;
};

struct BoltInfo {
    int id = 0;
    V3 top;
};

class Game {
public:
    static constexpr int kBombLoad = 8;
    static constexpr int kChaffLoad = 3;
    static constexpr float kLowFuel = 0.25f;
    static constexpr float kBombSteer = 18.0f;
    static constexpr float kChaffMin = 1.0f;
    static constexpr float kChaffMax = 3.0f;

    static int finalSortie() { return static_cast<int>(Stage::all().size()); }

    float egressRange = 8000.0f;
    float egressHeading = 0.0f;
    Difficulty difficulty = Difficulty::Medium;

    int sortie = 1;
    Stage stage;
    Terrain terrain;
    V3 targetCenter{};
    Aircraft jet;
    V3 prevJetPos{};
    Quat prevJetRot = Quat::identity();
    float renderAlpha() const { return attract ? 1.0f : clampf(acc_ * 120.0f, 0.0f, 1.0f); }
    V3 renderJetPos() const { float a = renderAlpha(); return prevJetPos + (jet.pos - prevJetPos) * a; }
    Quat renderJetRot() const { return slerp(prevJetRot, jet.rot, renderAlpha()); }
    float renderTime() const { return attract ? time : (time - (1.0f - renderAlpha()) * (1.0f / 120.0f)); }
    std::vector<std::unique_ptr<SAMSite>> sams;
    std::vector<std::unique_ptr<Missile>> missiles;
    std::vector<std::unique_ptr<AAGun>> guns;
    std::vector<Round> rounds;
    std::vector<Shell> shells;
    int gunsKilled = 0;
    float aaDamage = 0.0f;
    std::vector<std::shared_ptr<Trail>> trails;
    std::vector<Bomb> bombs;
    std::vector<Structure> structures;
    std::vector<Particle> particles;
    std::vector<GameEvent> events;
    std::vector<SoundWave> waves;
    std::optional<BoltInfo> bolt;
    FlightInput input;

    int bombsLeft = kBombLoad;
    int chaffLeft = kChaffLoad;
    std::vector<std::shared_ptr<Decoy>> decoys;
    float time = 0.0f;
    int evaded = 0;
    int samsKilled = 0;
    std::optional<Outcome> outcome;
    float endTimer = 0.0f;
    std::string message;
    float messageTime = 0.0f;
    float shake = 0.0f;
    float hitFlash = 0.0f;
    std::optional<V3> impactPoint;
    bool bombBlocked = false;
    std::optional<V3> bombLock;
    bool attract = false;
    bool servicing = false;
    FlightLog log;
    float damageTaken = 0.0f;
    int bombsDropped = 0;
    int landings = 0;
    float softest = std::numeric_limits<float>::infinity();
    RNG rng;

    Game(int sortie_, int layout = 0, Difficulty difficulty_ = Difficulty::Medium);

    V3 egressDir() const { return {std::sin(egressHeading), 0.0f, -std::cos(egressHeading)}; }
    V3 exitPoint() const { return targetCenter + egressDir() * egressRange; }
    bool throughExit() const;
    int exitDegrees() const { return (static_cast<int>(std::round(egressHeading * 180.0f / kPi)) % 360 + 360) % 360; }

    static int gunCount(int sortie) { return sortie < 4 ? 0 : std::min(6, 2 + (sortie - 4) / 2); }
    float tracerRange() const {
        if (stage.sky == Sky::Fog) return 1500.0f;
        if (stage.sky == Sky::Night || stage.sky == Sky::Rain || stage.sky == Sky::Storm) return 1900.0f;
        return 2300.0f;
    }

    int targetsLeft() const;
    bool egress() const { return targetsLeft() == 0; }
    float agl() const { return jet.pos.y - terrain.surface(jet.pos); }
    std::vector<Missile*> inbound() const;
    Missile* closestMissile() const;

    static std::vector<V2> placeSites(int n, const SAMZone& zone, int seed, MapKind map,
                                      const std::vector<V2>& avoiding, float gapStart, float clear,
                                      const std::function<bool(const V2&)>& fits, RNG& r);

    struct ExitPlacement { float heading; std::vector<V2> sites; };
    static ExitPlacement placeExit(int n, float range, int seed, MapKind map,
                                   const std::vector<V2>& avoiding, int layout, int id);

    static std::optional<StrikeInfo> strike(float t);
    static float lightning(float t);

    struct Placed { V3 pos; float yaw; };
    Placed place(int i, float t) const;

    void say(const std::string& s, float t = 2.5f) { message = s; messageTime = t; }

    void update(float dt);
    void step(float dt);

    std::optional<std::string> landingFault() const;
    bool needsBase() const { return bombsLeft == 0 || jet.hp < 60.0f || jet.fuel < kLowFuel; }
    std::optional<ApproachAdvice> approachAdvice() const;
    float landingDirection() const { return jet.pos.z < Airbase::kZ ? 1.0f : -1.0f; }
    std::optional<ILS> ils() const;
    bool showGuides() const;

    void launch(SAMSite* s);
    static float timeToImpact(const Missile& m, const Aircraft& j);
    void releaseChaff();
    void dropBomb();
    static void bombStep(V3& p, V3& v, float dt);
    std::optional<V3> predictImpact() const;
    std::optional<DropSolution> solveDrop() const;
    static float lockRadius(float fall);
    std::optional<LockResult> lock(const V3& impact, float fall) const;
    std::optional<V3> lockTarget(const V3& impact, float fall) const;
    bool blocked(const LockResult& k) const;

    bool collides(const V3& p) const;
    void damageJet(float d);
    bool finished() const;
    int score() const;
    bool groundWarning(float horizon = 4.0f) const;

    float parTime() const { return 115.0f + 85.0f * static_cast<float>(stage.targets); }
    int rating() const;
    Medal medal() const;
    std::vector<Trophy> trophies() const;

    void puff(const V3& p, const V3& v, float life, float size, float grow, const V4& c);
    void explode(const V3& p, float s, float sound);

private:
    bool exitCalled_ = false;
    std::vector<V3> gunOffset_;
    bool leaving_ = false;
    float aaTalk_ = 0.0f;
    float chaffWait_ = 0.0f;
    float service_ = 0.0f;
    bool toldEmpty_ = false;
    int fuelCalls_ = 0;
    float acc_ = 0.0f;
    float burn_ = 0.0f;

    void moveTargets();
    void updateAttract(float dt);
    void touchdown();
    void groundRoll(float dt);
    void stepMissile(Missile& m, float dt);
    void stepGuns(float dt);
    void graze(float d);
    void guide(Bomb& b, float dt, float now) const;
    void stepBombs(float dt);
    void detonate(const V3& p);
    void killJet(Outcome why);
    void checkMission(float dt);
    void smokeColumn(const V3& p, float s);
    void stepSound();
    void stepParticles(float dt);
};

} // namespace dws

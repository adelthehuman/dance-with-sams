#pragma once

#include <vector>
#include <memory>
#include <optional>
#include <string>
#include <unordered_set>
#include <utility>
#include "math.hpp"
#include "stage.hpp"
#include "difficulty.hpp"
#include "airframe.hpp"
#include "terrain.hpp"
#include "aircraft.hpp"
#include "roads.hpp"
#include "strike.hpp"
#include "survival.hpp"
#include "flight_log.hpp"
#include "threats.hpp"
#include "guns.hpp"
#include "acoustics.hpp"
#include "trophies.hpp"

namespace dws {

struct Structure {
    enum class Kind { Bunker, Silo, Hangar, Tower, Ship, Tank, Truck, Plant };
    Kind kind = Kind::Bunker;
    V3 pos{};
    V3 prevPos{};
    V3 half{};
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
    V3 pos{};
    V3 prevPos{};
    V3 vel{};
    float age = 0.0f;
    std::optional<V3> aim;
    std::optional<int> target;
    bool nuclear = false;
    std::shared_ptr<Trail> trail;
    std::shared_ptr<FlightLog::Track> track;
};

struct Particle {
    enum class Look { Smoke, Fire, Spark };
    V3 pos{};
    V3 vel{};
    float life = 0.0f, maxLife = 1.0f;
    float size = 1.0f, grow = 0.0f;
    V4 color{1, 1, 1, 1};
    Look look = Look::Smoke;
};

struct GameEvent {
    enum class Kind {
        BombAway, Explosion, Thunder, Launch, Hit, Evaded, Crash,
        TargetDown, Won, NoBombs, Touchdown, Serviced, Chaff
    };
    Kind kind;
    float value = 0.0f;
    float pitch = 1.0f;
    float far = 1500.0f;
};

enum class Outcome { Success, ShotDown, Crashed, LeftArea, Escaped };

enum class StrikeCue { TooFar, TurnIn, Locking, Ready, TooClose };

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

struct ExitPlan {
    float heading = 0.0f;
    std::vector<V2> sites;
};

struct StrikePlacement {
    V2 at{};
    std::vector<V2> sites;
};

struct MoverInfo {
    int index = 0;
    float left = 0.0f;
};

class Game {
public:
    static constexpr float kLowFuel = 0.25f;
    static constexpr float kBombSteer = 18.0f;
    static constexpr float kChaffMin = 1.0f;
    static constexpr float kChaffMax = 3.0f;
    static constexpr float kGunRange = 3800.0f;

    // Stealth bomb bay
    static constexpr float kBayTravel = 0.5f;
    static constexpr float kBayHold = 1.0f;

    // Nuclear strike
    static constexpr int kFirstStrike = 10;
    static constexpr float kSafeRadius = Shock::kSafeRadius;
    static constexpr float kMinRelease = 2200.0f;
    static constexpr float kLockTime = 2.2f;
    static constexpr float kLockCone = 0.45f;
    static constexpr float kMissileSpeed = 560.0f;
    static constexpr float kBurstHeight = 120.0f;
    static constexpr float kBombBlast = 90.0f;

    static int finalSortie() { return static_cast<int>(Stage::all().size()); }
    static int gunCount(int sortie) { return sortie < 4 ? 0 : std::min(6, 2 + (sortie - 4) / 2); }
    static int guards(Difficulty d) {
        static const int kVals[4] = {4, 5, 5, 6};
        return kVals[difficultyIndex(d)];
    }

    float egressRange = 8000.0f;
    float egressHeading = 0.0f;
    Difficulty difficulty = Difficulty::Medium;
    std::vector<ExitPlan> exits;
    std::optional<V3> updateBearing;

    bool survival = false;
    int wave = 0;
    float outside = 0.0f;
    std::shared_ptr<Missile> killer;
    std::vector<JetFrame> jetPath;

    int sortie = 1;
    Stage stage;
    Terrain terrain;
    V3 targetCenter{};
    Aircraft jet;
    V3 prevJetPos{};
    Quat prevJetRot = Quat::identity();
    bool stagedReplay = false; // true while KillCam stages past states

    float renderAlpha() const { return (attract || stagedReplay) ? 1.0f : clampf(acc_ * 120.0f, 0.0f, 1.0f); }
    V3 renderJetPos() const { float a = renderAlpha(); return prevJetPos + (jet.pos - prevJetPos) * a; }
    Quat renderJetRot() const { return slerp(prevJetRot, jet.rot, renderAlpha()); }
    float renderTime() const { return (attract || stagedReplay) ? time : (time - (1.0f - renderAlpha()) * (1.0f / 120.0f)); }

    std::vector<std::shared_ptr<SAMSite>> sams;
    std::vector<std::shared_ptr<Missile>> missiles;
    std::vector<std::unique_ptr<CIWS>> guns;
    std::vector<Round> rounds;
    int gunsKilled = 0;
    float aaDamage = 0.0f;
    std::vector<std::shared_ptr<Trail>> trails;
    std::vector<Bomb> bombs;
    std::vector<Structure> structures;
    std::vector<Particle> particles;
    std::vector<GameEvent> events;
    std::vector<Shock> shocks;
    std::optional<int> stronghold;
    bool revealed = false;
    float updatedAt = -99.0f;
    int bombsSpared = 0;
    float seeker = 0.0f;
    float flash = 0.0f;
    std::vector<SoundWave> waves;
    std::optional<BoltInfo> bolt;
    FlightInput input;

    int bombsLeft = 8;
    float bay = 0.0f;
    std::vector<std::optional<LockResult>> bayQueue;
    bool bayNuke = false;
    float bayUntil = 0.0f;
    float bayRoll = 0.0f;
    std::vector<std::pair<std::shared_ptr<SAMSite>, float>> snaps;

    int chaffLeft = 5;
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

    explicit Game(int sortie_, int layout = 0, Difficulty difficulty_ = Difficulty::Medium,
                  Airframe airframe_ = Airframe::Striker, bool survival_ = false);

    // Computed properties
    V3 egressDir() const { return {std::sin(egressHeading), 0.0f, -std::cos(egressHeading)}; }
    V3 exitPoint() const { return targetCenter + egressDir() * egressRange; }
    bool throughExit() const;
    int targetsLeft() const;
    bool egress() const { return !survival && targetsLeft() == 0; }
    float agl() const { return jet.pos.y - terrain.surface(jet.pos); }
    std::vector<Missile*> inbound() const;
    Missile* closestMissile() const;
    int exitDegrees() const;
    bool finished() const;
    int score() const;
    bool groundWarning(float horizon = 4.0f) const;

    // Airframe / bay
    int chaffLoad() const { return airframeChaff(jet.kind, difficulty); }
    float snapShot() const {
        static const float kVals[4] = {0.1f, 0.15f, 0.2f, 0.25f};
        return kVals[difficultyIndex(difficulty)];
    }
    float visibility() const { return lerpf(jet.stealth, 1.0f, sstep(0.0f, 1.0f, bay)); }
    bool stealthy() const { return jet.signature < 1.0f; }
    float bayDelay() const { return airframeHasBay(jet.kind) ? (1.0f - bay) * kBayTravel : 0.0f; }
    void refit(Airframe k);

    // Strike / nuclear missile
    const Structure* strikeTarget() const { return stronghold.has_value() ? &structures[*stronghold] : nullptr; }
    Structure* strikeTargetMut() { return stronghold.has_value() ? &structures[*stronghold] : nullptr; }
    bool strikeOn() const { return revealed && strikeTarget() != nullptr && strikeTarget()->alive(); }
    const Bomb* nukeInFlight() const;
    int fullLoad() const { return strikeOn() ? 1 : std::max(stage.targets, airframeBombs(jet.kind, difficulty)); }
    int targetCount() const { return stage.targets + (stronghold.has_value() ? 1 : 0); }
    std::optional<StrikeCue> strikeCue() const;
    std::optional<float> fuse() const;
    void skipToStrike();
    void shockForTest(const V3& p);

    // Survival
    float countdown() const { return survival ? std::max(0.0f, Survival::kCountdown - time) : 0.0f; }
    float survived() const { return std::max(0.0f, (outcome.has_value() ? log.jetEnd() : time) - Survival::kCountdown); }

    // Landing
    std::optional<std::string> landingFault() const;
    bool needsBase() const;
    std::optional<ApproachAdvice> approachAdvice() const;
    float landingDirection() const { return jet.pos.z < Airbase::kZ ? 1.0f : -1.0f; }
    std::optional<ILS> ils() const;
    bool showGuides() const;

    // Trophies & rating
    float parTime() const { return 115.0f + 85.0f * static_cast<float>(targetCount()); }
    int rating() const;
    Medal medal() const;
    std::vector<Trophy> trophies() const;

    // Static helpers
    static std::vector<V2> placeSites(int n, const SAMZone& zone, int seed, MapKind map,
                                      const std::vector<V2>& avoiding, float startGap, float clear,
                                      bool (*fitsFn)(const V2&, void*), void* ctx, RNG& r);
    static ExitPlan placeExit(int n, float range, int seed, MapKind map,
                              const std::vector<V2>& avoiding, int layout, int id,
                              std::optional<int> sector = std::nullopt);
    static StrikePlacement placeStrike(int n, int seed, MapKind map, const std::vector<V2>& avoiding,
                                       float heading, int layout, int id);
    static std::optional<StrikeInfo> strike(float t);
    static float lightning(float t);
    static float timeToImpact(const Missile& m, const Aircraft& j);
    static void bombStep(V3& p, V3& v, float dt);
    static float lockRadius(float fall);

    // Moving targets
    struct Placement { V3 pos; float yaw; };
    Placement place(int i, float t) const;
    std::vector<MoverInfo> movers() const;
    void moveTargets();

    // Simulation
    void say(const std::string& s, float t = 2.5f);
    void update(float dt);
    void step(float dt);
    void launch(SAMSite* s);
    void launchSmoke(const SAMSite& s);
    void releaseChaff();
    void dropBomb();
    void fireNuke();
    void release(const std::optional<LockResult>& k);
    std::optional<V3> predictImpact() const;
    std::optional<DropSolution> solveDrop() const;
    std::optional<LockResult> lock(const V3& impact, float fall) const;
    std::optional<V3> lockTarget(const V3& impact, float fall) const;
    bool blocked(const LockResult& k) const;
    bool collides(const V3& p) const;
    void damageJet(float d, bool armour = true);
    void puff(const V3& p, const V3& v, float life, float size, float grow, const V4& c);
    void explode(const V3& p, float s, float sound);
    void burst(const V3& p, float s);
    void smoulder(float dt);
    void stepParticles(float dt);

private:
    bool exitCalled_ = false;
    std::vector<V3> gunOffset_;
    bool leaving_ = false;
    float aaTalk_ = 0.0f;
    float chaffWait_ = 0.0f;
    float service_ = 0.0f;
    bool toldEmpty_ = false;
    int fuelCalls_ = 0;
    bool gearCalled_ = false;
    std::unordered_set<int> warned_;
    float acc_ = 0.0f;
    float burn_ = 0.0f;

    void updateAttract(float dt);
    void touchdown();
    void groundRoll(float dt);
    void stepBay(float dt);
    void stepSurvival(float dt);
    void stepSeeker(float dt);
    void stepMissile(Missile& m, float dt);
    void stepGuns(float dt);
    void graze(float d);
    void guide(Bomb& b, float dt, float now) const;
    void flyNuke(Bomb& b, float dt) const;
    void stepBombs(float dt);
    void nuke(const V3& p);
    void stepShocks();
    void detonate(const V3& p);
    void killJet(Outcome why);
    void checkArrivals();
    void checkMission(float dt);
    void chooseExit();
    void endGame();
    void smokeColumn(const V3& p, float s);
    void stepSound();
};

} // namespace dws

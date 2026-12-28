// Headless checks of the Windows/Android C++ simulation core (v1.5 parity with Tests/main.swift).
#include <iostream>
#include <iomanip>
#include <sstream>
#include <vector>
#include <set>
#include <map>
#include <string>
#include <thread>
#include <mutex>
#include <atomic>
#include <cstdlib>
#include <algorithm>
#include <numeric>
#include <functional>
#include "../src/core/game.hpp"
#include "../src/core/killcam.hpp"
#include "../src/core/key_stick.hpp"
#include "../src/core/pad_input.hpp"

using namespace dws;

static int failures = 0;

static int stageByName(const std::string& name) {
    const auto& all = Stage::all();
    for (size_t i = 0; i < all.size(); ++i) {
        if (name == all[i].name) return static_cast<int>(i) + 1;
    }
    std::abort();
}

static void check(bool ok, const std::string& what) {
    std::cout << (ok ? "PASS " : "FAIL ") << what << "\n";
    if (!ok) ++failures;
}

template <typename Fn>
static void parallelFor(int count, Fn&& fn) {
    int threads = std::max(1u, std::thread::hardware_concurrency());
    std::atomic<int> next{0};
    std::vector<std::thread> workers;
    workers.reserve(threads);
    for (int t = 0; t < threads; ++t) {
        workers.emplace_back([&]() {
            while (true) {
                int idx = next.fetch_add(1);
                if (idx >= count) break;
                fn(idx);
            }
        });
    }
    for (auto& w : workers) w.join();
}

using PilotFn = std::function<FlightInput(const Aircraft&, const Missile*)>;

static std::pair<bool, float> duel(float range, float bearing, float alt, const PilotFn& pilot) {
    Game g(1);
    g.sams.resize(1);
    SAMSite* s = g.sams[0].get();
    g.jet.pos = s->pos + V3{0.0f, alt, range};
    g.jet.rot = Quat::fromAngleAxis(bearing, {0.0f, 1.0f, 0.0f});
    g.jet.vel = g.jet.fwd() * 280.0f;
    s->seen = 5.0f; s->lost = 0.0f; s->los = true;
    g.launch(s); s->rounds = 0; s->reload = 999.0f;
    float best = 1e9f;
    for (int i = 0; i < 30 * 120 && !g.missiles.empty() && g.jet.hp > 99.0f; ++i) {
        Missile* m = g.missiles[0].get();
        g.input = pilot(g.jet, m);
        g.step(1.0f / 120.0f);
        if (!g.missiles.empty()) best = std::min(best, distance(g.jet.pos, g.missiles[0]->pos));
    }
    return {g.jet.hp < 99.0f, best};
}

static FlightInput levelPilot(const Aircraft&, const Missile*) {
    return FlightInput{0.0f, 0.0f, 0.8f, 0.0f};
}

static PilotFn breaker(float at) {
    return [at](const Aircraft& j, const Missile* m) -> FlightInput {
        if (!m || distance(m->pos, j.pos) >= at) return levelPilot(j, m);
        return FlightInput{std::fabs(j.bankAngle()) < 1.4f ? 1.0f : 0.0f, 1.0f, 1.0f, 0.0f};
    };
}

static Game approach(float speed, float sink) {
    Game g(1);
    g.sams.clear();
    g.jet.pos = Airbase::center() + V3{5.0f, 60.0f, 1300.0f};
    g.jet.vel = {0.0f, -sink, -speed};
    g.jet.hp = 40.0f;
    g.bombsLeft = 1;
    g.jet.gear = 1.0f;
    g.jet.flaps = 1.0f;
    return g;
}

static std::optional<std::string> unsound(const Game& g) {
    const auto& l = g.log;
    int bombTracks = 0, openTracks = 0;
    for (const auto& tr : l.tracks) {
        if (tr->kind == FlightLog::Track::Kind::Bomb) ++bombTracks;
        if (!tr->end.has_value()) ++openTracks;
    }
    if (bombTracks != g.bombsDropped) return "bombs";
    int deadStruct = 0;
    for (const auto& s : g.structures) if (!s.alive()) ++deadStruct;
    if (static_cast<int>(l.structureLost.size()) != deadStruct) return "structures";
    if (static_cast<int>(l.siteLost.size()) != g.samsKilled) return "sites";
    if (openTracks != static_cast<int>(g.missiles.size() + g.bombs.size())) return "open";
    auto endSample = l.sample(l.jetEnd());
    float gap = (endSample && !l.jet.empty()) ? distance(endSample->pos, l.jet.back().pos) : 99.0f;
    if (gap < 1.0f) return std::nullopt;
    return "end gap " + std::to_string(gap);
}

static V3 runFrom(const V3& p, const Aircraft& j) {
    float away = std::atan2(j.pos.x - p.x, -(j.pos.z - p.z));
    float off = std::atan2(std::sin(away - j.heading()), std::cos(away - j.heading()));
    float h = j.heading() + clampf(off, -1.4f, 1.4f);
    return j.pos + V3{std::sin(h), 0.0f, -std::cos(h)} * 6000.0f;
}

int main() {
    int sea = stageByName("BLUE WATER");

    // 1. Flight model basics
    {
        Aircraft a; a.pos = {0, 3000, 0};
        for (int i = 0; i < 20 * 120; ++i) a.step(1.0f / 120.0f, {0, 0, 0.7f, 0});
        check(std::fabs(a.pos.y - 3000.0f) < 60.0f, "hands-off flight holds altitude");
        float y0 = a.pitchAngle();
        for (int i = 0; i < 60; ++i) a.step(1.0f / 120.0f, {0, 1, 1, 0});
        check(a.pitchAngle() > y0 + 0.05f, "pulling raises the nose");

        Aircraft b;
        for (int i = 0; i < 30; ++i) b.step(1.0f / 120.0f, {1, 0, 0.7f, 0});
        check(b.bankAngle() > 0.3f, "stick right banks right");
        float h0 = b.heading();
        for (int i = 0; i < 240; ++i) b.step(1.0f / 120.0f, FlightInput{});
        check(b.heading() > h0 + 0.02f, "right bank turns right");

        auto rate = [](float v) -> float {
            Aircraft x; x.pos.y = 4000.0f; x.vel = {0, 0, -v};
            float best = 0.0f;
            for (int i = 0; i < 120; ++i) {
                V3 f = x.fwd();
                x.step(1.0f / 120.0f, {0, 1, 1, 0});
                best = std::max(best, std::acos(std::min(1.0f, dot(f, x.fwd()))) * 120.0f * 57.3f);
            }
            return best;
        };
        check(rate(180) > rate(250) && rate(250) > rate(350), "slower jet pitches faster above corner speed");
        check(rate(130) < rate(175), "pitch rate falls away below corner speed");

        Aircraft st; st.pos.y = 4000.0f; st.vel = {0, 0, -115.0f};
        bool hit = false;
        for (int i = 0; i < 360; ++i) { st.step(1.0f / 120.0f, {0, 1, 0.3f, 0}); hit = hit || st.stalled; }
        check(hit && st.fwd().y < 0.3f, "slow hard pull stalls and the nose drops");
        for (int i = 0; i < 12 * 120; ++i) st.step(1.0f / 120.0f, {0, 0, 1, 0});
        check(!st.stalled && st.speed() > 125.0f, "easing off with power recovers");

        Aircraft r;
        for (int i = 0; i < 240; ++i) r.step(1.0f / 120.0f, {0, 0, 0.7f, 1});
        check(r.heading() > 0.15f && std::fabs(r.bankAngle()) < 0.2f, "right rudder yaws right");

        auto slow = [](float t) -> float {
            Aircraft x; x.pos.y = 3000.0f;
            for (int i = 0; i < 4 * 120; ++i) x.step(1.0f / 120.0f, {0, 0, t, 0});
            return x.speed();
        };
        check(slow(0.0f) < slow(0.13f) - 25.0f, "speedbrake slows the jet much faster than idle power");
    }

    // 2. SAM clocks, fuel, and CIWS
    {
        Game g(6);
        std::vector<float> before;
        for (const auto& s : g.sams) before.push_back(s->cooldown);
        g.launch(g.sams[0].get());
        bool unchanged = true;
        for (size_t i = 1; i < g.sams.size(); ++i) if (g.sams[i]->cooldown != before[i]) unchanged = false;
        check(unchanged, "one site firing leaves the others' cooldowns alone");
        std::set<float> uniq(before.begin(), before.end());
        check(uniq.size() == before.size(), "sites start on different clocks");

        Game gf(1); gf.sams.clear(); gf.jet.pos = {0, 3000, 9000}; gf.jet.fuel = 0.0001f;
        float v0 = gf.jet.speed();
        gf.input = {0, 0, 1, 0};
        for (int i = 0; i < 6 * 120; ++i) gf.step(1.0f / 120.0f);
        check(gf.jet.alive && gf.jet.fuel == 0.0f && gf.jet.speed() < v0 - 8.0f && !gf.jet.afterburner(),
              "an empty tank stops the engine but the jet still glides");

        bool gunStagesOk = true;
        for (int n = 1; n <= 3; ++n) if (!Game(n).guns.empty()) gunStagesOk = false;
        for (int n = 4; n <= Game::finalSortie(); ++n) if (Game(n).guns.empty()) gunStagesOk = false;
        check(gunStagesOk, "CIWS guns appear from stage 4");

        // CIWS leads the jet and weaving reduces damage
        auto pass = [&](bool weave) -> float {
            float total = 0.0f;
            for (int k = 0; k < 16; ++k) {
                Game gc(sea, k + 1); gc.sams.clear();
                gc.jet.pos = {static_cast<float>(k) * 40.0f - 320.0f, 450.0f, 3000.0f};
                gc.jet.vel = {0, 0, -230.0f};
                for (int i = 0; i < 18 * 120 && gc.jet.alive; ++i) {
                    float t = static_cast<float>(i) / 120.0f;
                    float bank = std::sin(t * 1.3f) > 0.0f ? 1.15f : -1.15f;
                    gc.input = weave
                        ? FlightInput{clampf((bank - gc.jet.bankAngle()) * 2.0f, -1.0f, 1.0f), 0.45f, 0.9f, 0.0f}
                        : FlightInput{0.0f, 0.0f, 0.75f, 0.0f};
                    gc.step(1.0f / 120.0f);
                }
                total += gc.aaDamage;
            }
            return total / 16.0f;
        };
        float straightHit = pass(false), weaveHit = pass(true);
        check(straightHit > weaveHit, "weaving spoils CIWS aim (" + std::to_string(straightHit) + " vs " + std::to_string(weaveHit) + ")");
    }

    // 3. Landing, service, takeoff
    {
        Game g(12); g.sams.clear();
        g.jet.pos = Airbase::center() + V3{20, 420, 8000};
        g.jet.vel = {0, 0, -170};
        g.jet.hp = 30; g.bombsLeft = 0; g.jet.fuel = 0.2f; g.chaffLeft = 0;
        for (int i = 0; i < 200 * 120 && g.jet.alive; ++i) {
            const auto& j = g.jet;
            float out = j.pos.z - (Airbase::kZ + 1000.0f);
            float h = j.pos.y - Airbase::kRestHeight;
            if (!j.onGround) {
                float sink = h < 12.0f ? -2.0f : clampf((std::max(out, 0.0f) * 0.052f - h) * 0.15f - j.speed() * 0.052f, -9.0f, 3.0f);
                g.input = {
                    clampf(-j.bankAngle() * 2.0f - j.pos.x * 0.002f - j.vel.x * 0.01f, -0.4f, 0.4f),
                    clampf((sink / j.speed() - j.pitchAngle()) * 3.0f, -0.4f, 0.4f),
                    j.speed() > 125.0f ? 0.0f : (j.speed() > 108.0f ? 0.2f : 0.5f),
                    0.0f
                };
            } else {
                g.input = {0, 0, 0, 0};
            }
            g.step(1.0f / 120.0f);
            if (g.jet.onGround && g.bombsLeft == g.fullLoad() && g.jet.hp >= 100.0f && !g.servicing) break;
        }
        check(g.jet.alive && g.jet.onGround && g.bombsLeft == g.fullLoad() && g.chaffLeft == g.chaffLoad() && g.jet.fuel > 0.99f,
              "normal approach lands and rearms/refuels/repairs");
        for (int i = 0; i < 40 * 120 && g.jet.alive && g.agl() < 200.0f; ++i) {
            g.input = {0, flatLength(g.jet.vel) > 85.0f ? 0.35f : 0.0f, 1.0f, 0.0f};
            g.step(1.0f / 120.0f);
        }
        check(g.jet.alive && !g.jet.onGround && g.agl() >= 200.0f, "takes off again under full power");

        Game fast = approach(170, 5);
        for (int i = 0; i < 12 * 120 && fast.jet.alive && !fast.jet.onGround; ++i) { fast.input = {0, -0.05f, 0.7f, 0}; fast.step(1.0f / 120.0f); }
        check(!fast.jet.alive, "touching down far too fast crashes");
    }

    // 4. Moving targets & roads
    {
        bool ok = true;
        for (int n = 1; n <= Game::finalSortie(); ++n) {
            for (int l = 1; l <= 4; ++l) {
                Game g(n, l);
                int primaryCount = 0, movingCount = 0;
                for (const auto& s : g.structures) {
                    if (s.primary) { ++primaryCount; if (s.route.has_value()) ++movingCount; }
                }
                if (primaryCount != g.stage.targets || movingCount != g.stage.moving) ok = false;
                for (size_t i = 0; i < g.structures.size(); ++i) {
                    if (!g.structures[i].route) continue;
                    float dl = g.structures[i].route->deadline;
                    for (float t = 0.0f; t <= dl; t += 15.0f) {
                        V3 p = g.place(static_cast<int>(i), t).pos;
                        float h = g.terrain.height(p.x, p.z);
                        if (g.stage.map == MapKind::Ocean) {
                            if (h > -1.0f) ok = false;
                        } else {
                            if (h < 3.0f || g.terrain.surface(p) > h + 0.2f) ok = false;
                        }
                    }
                }
            }
        }
        check(ok, "convoys and ships keep to clear roads and open sea");
    }

    // 5. Guided bomb + egress + SAM duels + chaff
    {
        Game g(1); g.sams.clear(); g.jet.pos = {0, 900, 6000}; g.input.throttle = 0.7f;
        for (int i = 0; i < 60 * 120; ++i) {
            if (g.bombsLeft == g.fullLoad()) {
                if (auto p = g.predictImpact(); p && p->z < 5.0f) g.dropBomb();
            }
            g.step(1.0f / 120.0f);
            if (g.bombsLeft < g.fullLoad() && g.bombs.empty()) break;
        }
        check(g.egress(), "bomb released on the pipper destroys the bunker");
        g.jet.rot = Quat::fromAngleAxis(-g.egressHeading, {0, 1, 0});
        g.jet.vel = g.jet.fwd() * 250.0f;
        for (int i = 0; i < 60 * 120 && !g.outcome.has_value(); ++i) {
            g.input.pitch = g.jet.pitchAngle() < 0.3f ? 0.2f : 0.0f;
            g.step(1.0f / 120.0f);
        }
        check(g.outcome == Outcome::Success, "flying out on the egress heading wins");

        auto rateFn = [](const PilotFn& p) -> std::pair<int, int> {
            std::atomic<int> hits{0};
            constexpr int n = 45;
            parallelFor(n, [&](int k) {
                if (duel(3000.0f + 600.0f * static_cast<float>(k / 9), -1.6f + 0.4f * static_cast<float>(k % 9), 2500.0f, p).first) {
                    hits.fetch_add(1);
                }
            });
            return {hits.load(), n};
        };
        auto s = rateFn(levelPilot);
        auto br = rateFn(breaker(2500.0f));
        check(s.first * 5 > s.second * 4 && br.first * 5 < br.second * 2,
              "level jet is hit (" + std::to_string(s.first) + "/" + std::to_string(s.second)
              + ") and break defeats most (" + std::to_string(br.first) + "/" + std::to_string(br.second) + ")");
    }

    // 6. Chaff counts per difficulty & two jets (Striker vs Ghost)
    {
        bool chaffOk = true;
        const int wantChaff[4] = {6, 5, 4, 3};
        for (int d = 0; d < 4; ++d) {
            if (Game(1, 0, static_cast<Difficulty>(d)).chaffLeft != wantChaff[d]) chaffOk = false;
        }
        check(chaffOk, "chaff: 6 Easy, 5 Medium, 4 Hard, 3 Top Gun");

        bool loadOk = true;
        for (Airframe k : kAllAirframes) {
            for (int d = 0; d < 4; ++d) {
                for (int n = 1; n <= Game::finalSortie(); ++n) {
                    Game g(n, 0, static_cast<Difficulty>(d), k);
                    if (g.bombsLeft < g.targetsLeft() || g.bombsLeft != g.fullLoad()) loadOk = false;
                }
            }
        }
        check(loadOk, "no jet ever takes off with fewer bombs than targets");

        Game gs(1, 0, Difficulty::Medium, Airframe::Striker);
        Game gg(1, 0, Difficulty::Medium, Airframe::Ghost);
        check(gs.bombsLeft == 8 && gg.bombsLeft == 6 && gs.chaffLeft == 5 && gg.chaffLeft == 4,
              "on Medium: Striker 8/5, Ghost 6/4");

        auto hits = [](Airframe k) {
            Game g(1, 0, Difficulty::Medium, k);
            int n = 0;
            while (g.jet.alive) { g.damageJet(45.0f); ++n; }
            return n;
        };
        check(hits(Airframe::Ghost) < hits(Airframe::Striker), "Ghost is more fragile than Striker");

        auto topSpeed = [](Airframe k, float t) {
            Aircraft a; a.setKind(k); a.vel = {0, 0, -250};
            for (int i = 0; i < 160 * 120; ++i) { a.pos.y = 1000.0f; a.fuel = 1.0f; a.step(1.0f / 120.0f, {0, 0, t, 0}); }
            return a.speed();
        };
        float ratio = topSpeed(Airframe::Ghost, 0.8f) / topSpeed(Airframe::Striker, 0.8f);
        check(std::fabs(ratio - 1.08f) < 0.015f, "Ghost is 8% faster than Striker (x" + std::to_string(ratio) + ")");

        // Stealth detection & bomb bay
        auto seenAt = [](Airframe k, bool bayOpen) {
            Game g(1, 0, Difficulty::Medium, k);
            auto s = g.sams[0]; g.sams = {s}; g.guns.clear(); s->cooldown = 99.0f;
            g.jet.pos = s->pos + V3{0, 2500, 11000}; g.jet.vel = {0, 0, -280};
            for (int i = 0; i < 60 * 120; ++i) {
                if (bayOpen) g.bayUntil = g.time + 1.0f;
                g.input = {0, 0, 0.8f, 0};
                g.step(1.0f / 120.0f);
                if (s->state != SAMSite::State::Search) return distance(s->pos, g.jet.pos);
            }
            return 0.0f;
        };
        float farD = seenAt(Airframe::Striker, false), nearD = seenAt(Airframe::Ghost, false), openD = seenAt(Airframe::Ghost, true);
        check(nearD < farD * 0.45f && nearD > 1500.0f && openD > farD * 0.9f,
              "SAMs detect Ghost only up close unless bomb bay is open");

        // Ghost bomb bay timing and snap shots
        int shots = 0, tries = 0;
        float openFor = 0.0f, left = 0.0f;
        for (int l = 1; l <= 300; ++l) {
            Game g(1, l % 10 + 1, Difficulty::Medium, Airframe::Ghost);
            g.guns.clear(); g.rng = RNG(l * 77 + 5); for (int j = 0; j < 8; ++j) (void)g.rng.next();
            std::vector<std::shared_ptr<SAMSite>> pri;
            for (auto& s : g.sams) if (!s->ambush && pri.size() < 3) { s->cooldown = 0.0f; pri.push_back(s); }
            g.sams = pri;
            g.jet.pos = pri[0]->pos + V3{0, 3500, 6500}; g.jet.vel = {0, 0, -250};
            for (int i = 0; i < 60; ++i) { g.input = {0, 0, 0.8f, 0}; g.step(1.0f / 120.0f); }
            int inR = 0; for (auto& s : g.sams) if (s->inReach) ++inR;
            if (inR != 3 || !g.missiles.empty()) continue;
            ++tries; float t0 = g.time; g.dropBomb();
            bool fired = false; float a = 0.0f;
            for (int i = 0; i < 3 * 120; ++i) {
                g.step(1.0f / 120.0f);
                if (g.bay > 0.0f) a = g.time - t0;
                if (g.bombsLeft == 5 && left == 0.0f) left = g.time - t0;
                if (!g.missiles.empty()) fired = true;
            }
            openFor = std::max(openFor, a);
            if (fired) ++shots;
        }
        check(tries > 20 && std::fabs(openFor - 2.0f) < 0.1f && std::fabs(left - 0.5f) < 0.05f,
              "Ghost bomb bay opens for 2 s and releases at 0.5 s");
        check(shots * 100 > tries * 15 && shots * 100 < tries * 65,
              "snap-shot probability during bay open (" + std::to_string(shots) + "/" + std::to_string(tries) + ")");
    }

    // 7. Nuclear strike, shockwaves, missile sweep, fireball, and exit re-selection
    {
        bool early = true, refused = true, swap = true;
        int escaped = 0, killedStaying = 0;
        for (int n = Game::kFirstStrike; n <= Game::finalSortie(); ++n) {
            for (int l = 1; l <= 3; ++l) {
                for (float wait : {0.0f, 99.0f}) {
                    Game g(n, l); g.guns.clear();
                    const Structure* plant = g.strikeTarget();
                    if (!plant || plant->primary || g.strikeOn()) early = false;
                    g.bombsLeft = 5; g.skipToStrike();
                    g.step(1.0f / 120.0f);
                    bool allShieldAwake = true;
                    for (const auto& s : g.sams) if (s->shield && !s->awake) allShieldAwake = false;
                    if (!g.strikeOn() || g.egress() || g.outcome.has_value() || g.bombsLeft != 1 || g.bombsSpared != 5 || !allShieldAwake) swap = false;
                    g.dropBomb();
                    if (g.bombsLeft != 1 || g.strikeCue() != StrikeCue::TooFar) refused = false;
                    float shot = -1.0f;
                    for (int step = 0; step < 100 * 30 && g.jet.alive; ++step) {
                        for (auto& s : g.sams) s->cooldown = 1e6f;
                        const auto& j = g.jet;
                        if (g.strikeCue() == StrikeCue::Ready) { g.dropBomb(); shot = g.time; }
                        V3 targetPos = (shot >= 0.0f && g.time - shot >= wait) ? runFrom(plant->pos, j) : plant->pos;
                        V3 to = targetPos - j.pos;
                        float flat = std::max(flatLength(to), 1.0f);
                        float floor = 0.0f;
                        for (int k = 0; k <= 12; ++k) floor = std::max(floor, g.terrain.surface(j.pos + j.vel * (static_cast<float>(k) * 0.7f)));
                        V3 want = normalize({to.x / flat, clampf((floor + 500.0f - j.pos.y) / 1500.0f, -0.25f, 0.5f), to.z / flat});
                        V3 b = j.rot.inverse().act(want);
                        float off = std::acos(clampf(-b.z, -1.0f, 1.0f));
                        float roll = off < 0.02f ? -j.bankAngle() : std::atan2(b.x, b.y);
                        g.input = {clampf(roll * 1.5f, -1.0f, 1.0f), std::fabs(roll) < 0.8f ? clampf(off * 4.0f, 0.0f, 1.0f) : 0.1f, 0.95f, 0.0f};
                        for (int k = 0; k < 4; ++k) g.step(1.0f / 120.0f);
                        g.events.clear(); g.particles.clear();
                        bool doneWave = false;
                        for (const auto& w : g.shocks) if (w.nuclear && w.reachedJet) doneWave = true;
                        if (doneWave && g.egress()) break;
                    }
                    if (wait == 0.0f && g.jet.hp >= 90.0f) ++escaped;
                    if (wait == 99.0f && g.jet.hp <= 0.0f) ++killedStaying;
                }
            }
        }
        check(early && swap && refused, "nuclear mission update reveals plant, wakes guards, swaps bombs, requires lock");
        check(escaped >= 11 && killedStaying >= 11, "turning away escapes the blast (" + std::to_string(escaped) + "/12), staying does not (" + std::to_string(killedStaying) + "/12)");

        // Shockwave destroys missiles in air as it reaches them
        Game gs(10, 2); gs.guns.clear();
        for (auto& s : gs.sams) s->cooldown = 1e6f;
        SAMSite* site = gs.sams[0].get();
        gs.jet.pos = {0, 3000, 14000}; gs.jet.vel = {0, 0, 200};
        std::vector<std::shared_ptr<Missile>> born;
        std::vector<float> hitTimes;
        for (float x : {900.0f, 2500.0f, 4500.0f, 7000.0f}) {
            site->seen = 5; site->lost = 0; site->los = true; gs.launch(site);
            auto m = gs.missiles.back(); m->pos = {x, 2500, 0}; m->vel = {0, 0, 300};
            born.push_back(m); hitTimes.push_back(-1.0f);
        }
        gs.shockForTest({0, 0, 0});
        float t0 = gs.time;
        for (int step = 0; step < 11 * 120; ++step) {
            for (size_t i = 0; i < born.size(); ++i) {
                if (hitTimes[i] < 0.0f) {
                    born[i]->pos = {born[i]->pos.x, 2500, 0}; born[i]->vel = {0, 0, 300};
                    born[i]->guiding = false; born[i]->lostFor = 0; born[i]->age = 1.0f;
                }
            }
            gs.input = {0, 0, 0.8f, 0};
            gs.step(1.0f / 120.0f);
            for (size_t i = 0; i < born.size(); ++i) {
                if (hitTimes[i] < 0.0f && std::find(gs.missiles.begin(), gs.missiles.end(), born[i]) == gs.missiles.end()) {
                    hitTimes[i] = gs.time - t0;
                }
            }
        }
        bool sweptOk = true;
        for (float ht : hitTimes) if (ht <= 0.0f) sweptOk = false;
        for (size_t i = 0; i + 1 < hitTimes.size(); ++i) if (hitTimes[i] >= hitTimes[i + 1]) sweptOk = false;
        check(sweptOk, "nuclear shockwave sweeps missiles in order");

        // Replay fireball & bangs
        FlightLog fl;
        fl.blasts.push_back({1.0f, {0, 0, 0}, 52.0f});
        fl.blasts.push_back({2.0f, {0, 0, 9000}, 52.0f});
        fl.blasts.push_back({3.0f, {0, 0, 0}, 12.0f});
        fl.blasts.push_back({4.0f, {0, 0, 0}, 5.0f});
        fl.blasts.push_back({5.0f, {0, 0, 0}, 900.0f});
        auto bgs = fl.bangs(0.0f, 6.0f, {0, 0, -2000}, 10);
        auto fb0 = fl.fireball(4.5f, 3.0f);
        auto fb1 = fl.fireball(5.0f + Shock::reachTime() + 1.5f, 3.0f);
        auto fb2 = fl.fireball(5.0f + Shock::reachTime() + 3.1f, 3.0f);
        check(bgs.size() == 4 && bgs[0].level > 2.0f && !fb0.has_value() && fb1.has_value() && fb1->radius == Game::kSafeRadius && !fb2.has_value(),
              "replay fireball and bangs match nuclear blast and exclude chaff");
    }

    // 8. Survival mode, ScoreBoard, Initials, PadInput
    {
        Game s(1, 1, Difficulty::Medium, Airframe::Striker, true);
        s.dropBomb(); s.releaseChaff();
        for (int i = 0; i < 120; ++i) s.step(1.0f / 120.0f);
        check(s.bombs.empty() && s.decoys.empty() && s.bombsLeft == 0 && s.chaffLeft == 0 && s.jet.fuel == 1.0f
              && !s.needsBase() && !s.egress() && s.sams.size() == Survival::kSites && s.guns.size() == Survival::kGuns,
              "survival has 24 SAMs, 22 CIWS, no bombs, no chaff, no fuel burn, no base");

        bool early = false; int late = 0, shots = 0;
        for (int k = 1; k <= 4; ++k) {
            Game g(1, k, Difficulty::Medium, Airframe::Striker, true);
            for (int i = 0; i < 22 * 120 && !g.outcome.has_value(); ++i) {
                g.input = {clampf((0.9f - g.jet.bankAngle()) * 2.0f, -1.0f, 1.0f), 0.4f, 0.7f, 0.0f};
                g.step(1.0f / 120.0f);
                if (g.countdown() > 0.0f) {
                    if (!g.missiles.empty() || !g.rounds.empty() || g.survived() != 0.0f || g.score() != 0) early = true;
                }
            }
            late += static_cast<int>(g.log.tracks.size());
            shots += static_cast<int>(g.log.shots.size());
        }
        check(!early && late > 4 && shots > 0, "nothing fires during survival countdown, everything after");

        Game a(1, 1, Difficulty::Medium, Airframe::Striker, true);
        a.jet.pos = {0, 2800, -9800}; a.jet.vel = {0, 0, -260}; a.sams.clear(); a.guns.clear();
        for (int i = 0; i < 9 * 120; ++i) { a.input = {0, 0, 0.8f, 0}; a.step(1.0f / 120.0f); }
        check(a.outcome == Outcome::LeftArea, "leaving survival arena ends the run");

        ScoreBoard b;
        for (int k = 1; k <= 10; ++k) b.add({"AAA", k * 100, 1, 0, 0, 1});
        auto pos = b.add({"BBB", 500, 1, 0, 0, 1});
        auto again = ScoreBoard::deserialize(b.serialize());
        check(!b.accepts(100) && !b.accepts(0) && b.accepts(201) && pos == 6 && b.entries.size() == 10
              && b.entries[5].name == "AAA" && b.entries.back().score == 200 && again.entries == b.entries,
              "scoreboard ranks top 10, older first on ties, and survives serialization");

        Initials ini("AAA"); ini.turn(-1); ini.move(1); ini.turn(2); ini.move(1); ini.move(1); ini.type('Q');
        check(ini.text() == "ZCQ" && ini.slot == 2 && Initials("x").text() == "AAA", "initials turn, wrap, and type");

        MenuPad mp; mp.reset();
        auto r0 = mp.step(0.05f, 1.0f, 0.0f);
        auto r1 = mp.step(0.05f, 0.0f, 0.0f);
        auto r2 = mp.step(0.05f, 1.0f, 0.0f);
        check(r0.first == 0 && r1.first == 0 && r2.first == 1, "MenuPad waits for release after reset then steps");
        float pw = PadPower::step(0.9f, 0.0f, 1.8f, 1.0f);
        check(pw < 0.9f && pw >= PadPower::kIdle, "PadPower eases back toward idle");
    }

    // 9. KillCam: frames site & jet, tracks missile, restores game state exactly
    {
        int films = 0; bool framed = true, smooth = true, same = true, ends = true;
        for (int k = 0; k < 12; ++k) {
            Game g(1 + k % 13, k + 1, Difficulty::Medium, k % 4 == 3 ? Airframe::Ghost : Airframe::Striker, false);
            g.guns.clear();
            g.jet.pos = {static_cast<float>(k % 5) * 700.0f - 1400.0f, 1600.0f + static_cast<float>(k % 3) * 700.0f, 9000.0f};
            g.jet.hp = 1.0f;
            float height = g.jet.pos.y;
            for (int i = 0; i < 150 * 120 && !g.outcome.has_value(); ++i) {
                bool far = flatLength(g.jet.pos) > 7000.0f;
                float e = std::atan2(-g.jet.pos.x, g.jet.pos.z) - g.jet.heading();
                float rollTarget = far ? clampf(std::atan2(std::sin(e), std::cos(e)), -1.0f, 1.0f) : 0.3f;
                g.input = {
                    clampf((rollTarget - g.jet.bankAngle()) * 2.0f, -1.0f, 1.0f),
                    clampf((height - g.jet.pos.y) / 600.0f - g.jet.vel.y / 150.0f + 0.06f, -0.3f, 0.5f),
                    0.7f, 0.0f
                };
                g.step(1.0f / 120.0f);
            }
            while (!g.finished()) g.step(1.0f / 120.0f);
            if (g.outcome != Outcome::ShotDown) continue;
            auto f = KillCam::create(g);
            if (!f) continue;
            ++films;
            f->end();
            float tBefore = g.time; V3 pBefore = g.jet.pos; int scBefore = g.score(); size_t mBefore = g.missiles.size();
            f = KillCam::create(g);
            if (std::fabs(f->launch - f->time - 0.5f) > 0.05f) framed = false;
            auto lastV = f->view();
            float close = 1e9f;
            while (!f->over()) {
                (void)f->advance(1.0f / 60.0f);
                auto v = f->view();
                float turn = std::acos(clampf(dot(v.look, lastV.look), -1.0f, 1.0f)) * 60.0f * 57.3f;
                lastV = v;
                if (turn > 260.0f || v.pos.y < g.terrain.surface(v.pos) + 2.0f) smooth = false;
                if (f->launched() && !f->struck()) close = std::min(close, distance(f->shot().pos, f->jet().pos));
            }
            if (close > 40.0f || g.jet.alive) ends = false;
            f->end();
            if (g.time != tBefore || distance(g.jet.pos, pBefore) > 1e-4f || g.score() != scBefore || g.missiles.size() != mBefore) same = false;
        }
        check(films >= 6 && framed && smooth && ends && same,
              "KillCam frames launch, follows missile smoothly, and restores game (" + std::to_string(films) + " runs)");
        Game c(1); c.sams.clear();
        while (!c.finished()) { c.input = {0, -1, 1, 0}; c.step(1.0f / 120.0f); }
        check(c.outcome == Outcome::Crashed && KillCam::create(c) == nullptr, "no KillCam for a crash");
    }

    // 10. Acoustics: Doppler, BlastVoice, ThunderVoice, HissVoice distance attenuation
    {
        auto measure = [](std::function<float()> make) -> std::tuple<float, float, float> {
            std::vector<float> s; s.reserve(12 * 11025);
            float lp = 0, hi = 0, all = 0, best = 0, sum = 0; int last = 0;
            for (int i = 0; i < 12 * 11025; ++i) {
                float x = make(); s.push_back(x * x); sum += x * x;
                if (i >= 5512) sum -= s[i - 5512];
                best = std::max(best, sum / 5512.0f);
                lp += (x - lp) * 0.36f; hi += (x - lp) * (x - lp); all += x * x;
                if (std::fabs(x) > 0.03f) last = i;
            }
            return {std::sqrt(best), hi / std::max(all, 1e-9f), static_cast<float>(last) / 11025.0f};
        };
        uint32_t seed = 7u;
        auto noise = [&]() { seed = seed * 1664525u + 1013904223u; return static_cast<float>(seed >> 16) / 32768.0f - 1.0f; };
        auto [bNearL, bNearH, bNearT] = measure([&]() {
            static BlastVoice bv; static bool init = false;
            if (!init) { bv.start(Acoustics::loudness(300.0f, 2000.0f, 8000.0f), 1.0f, 300.0f); init = true; }
            return bv.next(noise());
        });
        auto [bFarL, bFarH, bFarT] = measure([&]() {
            static BlastVoice bv; static bool init = false;
            if (!init) { bv.start(Acoustics::loudness(6000.0f, 2000.0f, 8000.0f), 1.0f, 6000.0f); init = true; }
            return bv.next(noise());
        });
        (void)bNearT; (void)bFarT;
        ThunderVoice tv; tv.start(Acoustics::loudness(1500.0f, 4000.0f, 10000.0f), 1.4f, 1500.0f, 77u);
        auto [tL, tH, tDur] = measure([&]() { return tv.next(noise()); });
        (void)tH;
        check(bNearL > bFarL && bNearH > bFarH, "bombs are quieter and duller further away");
        check(tL > 0.25f && tDur > 2.2f && tDur < 9.0f, "thunder is loud and rolls for seconds (" + std::to_string(tDur) + " s)");
    }

    // 11. All 13 stages winnable by bot & flight recordings sound
    {
        int sorties = Game::finalSortie();
        constexpr int runs = 12;
        std::mutex mtx;
        int badLogs = 0;
        std::vector<int> wins(sorties, 0);

        parallelFor(sorties * runs, [&](int idx) {
            int sortie = idx / runs + 1;
            int k = idx % runs;
            float offset = -6000.0f + 12000.0f * static_cast<float>(k) / static_cast<float>(runs - 1);
            Game g(sortie, k + 1, Difficulty::Medium, Airframe::Striker);
            g.jet.pos.x = offset;
            float lastDrop = -9.0f;
            while (!g.finished() && g.time < 1200.0f) {
                const Aircraft& j = g.jet;
                V3 want{};
                float gain = 4.0f;
                Missile* threat = g.closestMissile();
                if (threat && distance(threat->pos, j.pos) < 2100.0f) {
                    V3 los = normalize(threat->pos - j.pos);
                    V3 side = cross(los, {0, 1, 0});
                    want = normalize(side * (dot(side, j.right()) > 0.0f ? 1.0f : -1.0f) + V3{0, 0.25f, 0});
                    gain = 30.0f;
                } else if (!g.egress() && g.needsBase()) {
                    V3 d = Airbase::center() - j.pos;
                    float flat = std::max(flatLength(d), 1.0f);
                    float floor = 0.0f;
                    for (int s = 1; s <= 12; ++s) floor = std::max(floor, g.terrain.surface(j.pos + j.vel * (static_cast<float>(s) * 0.7f)));
                    want = normalize({d.x / flat, clampf((floor + 330.0f - j.pos.y) / 1200.0f, -0.3f, 0.5f), d.z / flat});
                    if (flat < 900.0f) {
                        g.jet.fuel = 1.0f; g.jet.hp = 100.0f; g.chaffLeft = g.chaffLoad(); g.bombsLeft = g.fullLoad();
                        g.time += 60.0f;
                    }
                } else {
                    bool running = g.nukeInFlight() != nullptr;
                    for (const auto& sh : g.shocks) if (sh.nuclear && !sh.reachedJet && g.time - sh.born < 25.0f) running = true;
                    if (g.strikeCue() == StrikeCue::Ready) g.dropBomb();
                    std::optional<V3> flee;
                    if ((running || g.strikeCue() == StrikeCue::TooClose) && g.strikeTarget()) {
                        flee = runFrom(g.strikeTarget()->pos, j);
                    }
                    V3 t = g.exitPoint() + g.egressDir() * 1500.0f;
                    if (flee) {
                        t = *flee;
                    } else {
                        std::set<int> falling;
                        for (const auto& b : g.bombs) if (b.target) falling.insert(*b.target);
                        auto mvs = g.movers();
                        bool picked = false;
                        for (const auto& m : mvs) {
                            if (m.left < 130.0f && !falling.count(m.index)) { t = g.structures[m.index].pos; picked = true; break; }
                        }
                        if (!picked) {
                            float bestD = 1e9f;
                            for (size_t i = 0; i < g.structures.size(); ++i) {
                                if (g.structures[i].primary && g.structures[i].alive() && !falling.count(static_cast<int>(i))) {
                                    float d2 = flatLength(g.structures[i].pos - j.pos);
                                    if (d2 < bestD) { bestD = d2; t = g.structures[i].pos; picked = true; }
                                }
                            }
                            if (!picked) {
                                for (const auto& s : g.structures) {
                                    if (s.primary && s.alive()) {
                                        float d2 = flatLength(s.pos - j.pos);
                                        if (d2 < bestD) { bestD = d2; t = s.pos; }
                                    }
                                }
                            }
                        }
                    }
                    V3 d = t - j.pos;
                    float flat = std::max(flatLength(d), 1.0f);
                    float floor = 0.0f;
                    for (int s = 1; s <= 12; ++s) floor = std::max(floor, g.terrain.surface(j.pos + j.vel * (static_cast<float>(s) * 0.7f)));
                    float wantAlt = g.strikeOn() ? 700.0f : (g.stage.map == MapKind::City && !g.egress() ? 1300.0f : 330.0f);
                    want = normalize({d.x / flat, clampf((floor + wantAlt - j.pos.y) / 1200.0f, -0.3f, 0.5f), d.z / flat});
                    if (!g.egress() && !flee && !g.strikeOn() && flat < (g.stage.map == MapKind::City ? 5200.0f : 2200.0f)
                        && dot({j.fwd().x, 0, j.fwd().z}, d / flat) < 0.6f) {
                        want.x = j.fwd().x; want.z = j.fwd().z;
                    }
                    if (!g.egress() && !g.strikeOn() && g.time - lastDrop > 1.2f) {
                        if (auto s = g.solveDrop()) {
                            if (auto lk = g.lock(s->point, s->time)) {
                                bool already = false;
                                for (const auto& b : g.bombs) if (b.aim && flatLength(*b.aim - t) < 5.0f) already = true;
                                if (flatLength(lk->point - t) < 5.0f && !g.blocked(*lk) && !already) {
                                    g.dropBomb(); lastDrop = g.time;
                                }
                            }
                        }
                    }
                }
                bool lowAhead = false;
                for (float s : {0.5f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f}) {
                    V3 q = j.pos + j.vel * s;
                    if (q.y - g.terrain.surface(q) < 60.0f + 25.0f * s) { lowAhead = true; break; }
                }
                if (lowAhead) { want = normalize({j.fwd().x, 0.9f, j.fwd().z}); gain = 30.0f; }

                V3 b = j.rot.inverse().act(want);
                float off = std::acos(clampf(-b.z, -1.0f, 1.0f));
                float roll = off < 0.02f ? -j.bankAngle() : std::atan2(b.x, b.y);
                g.input = {clampf(roll * 1.5f, -1.0f, 1.0f), std::fabs(roll) < 0.8f ? clampf(off * gain, 0.0f, 1.0f) : 0.1f, 0.95f, 0.0f};
                if (threat) {
                    float tti = Game::timeToImpact(*threat, j);
                    if (tti >= 1.3f && tti <= 2.6f) g.releaseChaff();
                }
                for (int s = 0; s < 4; ++s) g.step(1.0f / 120.0f);
                g.events.clear(); g.particles.clear();
            }
            std::lock_guard<std::mutex> lk(mtx);
            if (g.outcome == Outcome::Success) wins[sortie - 1] += 1;
            if (auto why = unsound(g)) { ++badLogs; std::cout << "  bad log " << sortie << " " << k + 1 << ": " << *why << "\n"; }
        });

        for (int n = 1; n <= sorties; ++n) {
            check(wins[n - 1] >= 2, "sortie " + std::to_string(n) + " (" + Stage::number(n).name + ") winnable (" + std::to_string(wins[n - 1]) + "/" + std::to_string(runs) + ")");
        }
        check(badLogs == 0, "every flight recording matches its mission (" + std::to_string(badLogs) + " bad)");
    }

    std::cout << "\nTotal failures: " << failures << "\n";
    return failures == 0 ? 0 : 1;
}

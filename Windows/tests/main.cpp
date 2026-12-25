// Headless checks of the Windows C++ simulation port (1:1 port of Tests/main.swift).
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
#include "../src/core/game.hpp"
#include "../src/core/key_stick.hpp"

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
    Missile* m = g.missiles[0].get();
    float best = 1e9f;
    for (int i = 0; i < 30 * 120 && !g.missiles.empty() && g.jet.hp > 99.0f; ++i) {
        m = g.missiles[0].get();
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

static std::optional<FlightInput> evade(const Game& g, const FlightInput& mission, bool& danger) {
    danger = false;
    std::vector<const Missile*> close;
    for (Missile* m : g.inbound()) {
        V3 d = g.jet.pos - m->pos;
        float closing = dot(m->vel - g.jet.vel, normalize(d));
        if (closing > 50.0f && length(d) / closing < 4.5f) close.push_back(m);
    }
    if (close.empty()) return std::nullopt;

    auto pull = [](const Aircraft& j, float bank) -> FlightInput {
        float e = std::atan2(std::sin(bank - j.bankAngle()), std::cos(bank - j.bankAngle()));
        return {clampf(e * 2.5f, -1.0f, 1.0f), std::fabs(e) < 0.7f ? 1.0f : 0.2f, 1.0f, 0.0f};
    };

    auto outcomeFn = [&](std::optional<float> bank, float delay) -> float {
        Aircraft j = g.jet;
        float worst = 60.0f, t = 0.0f;
        std::vector<Missile> ms;
        ms.reserve(close.size());
        for (const Missile* m : close) ms.push_back(m->copy());
        constexpr float dt = 1.0f / 60.0f;
        while (t < 5.0f && !ms.empty()) {
            j.step(dt, (t < delay || !bank.has_value()) ? mission : pull(j, *bank));
            if (static_cast<int>(t * 60.0f) % 6 == 0 && j.pos.y < g.terrain.surface(j.pos) + 25.0f) return -1.0f;
            for (auto& m : ms) {
                float miss = m.step(dt, j);
                if (m.age > 0.8f) worst = std::min(worst, miss);
            }
            ms.erase(std::remove_if(ms.begin(), ms.end(), [&](const Missile& m) {
                return dot(j.pos - m.pos, j.vel - m.vel) > 0.0f;
            }), ms.end());
            t += dt;
        }
        V3 end = j.pos + j.vel * 2.0f;
        return end.y < g.terrain.surface(end) + 20.0f ? std::min(worst, 3.0f) : worst;
    };

    constexpr float safe = 28.0f;
    if (outcomeFn(std::nullopt, 0.0f) >= safe) return std::nullopt;
    float bestO = -2.0f, bestBank = 0.0f, bestDelay = 0.0f;
    for (float delay : {1.4f, 0.7f, 0.0f}) {
        for (float deg : {-150.0f, -110.0f, -80.0f, -50.0f, 0.0f, 50.0f, 80.0f, 110.0f, 150.0f}) {
            float o = std::min(outcomeFn(deg * kPi / 180.0f, delay), safe + 6.0f);
            if (o > bestO + 0.5f) { bestO = o; bestBank = deg * kPi / 180.0f; bestDelay = delay; }
        }
    }
    danger = bestO < 16.0f;
    return bestDelay > 0.0f ? std::nullopt : std::optional<FlightInput>(pull(g.jet, bestBank));
}

int main() {
    int sea = stageByName("BLUE WATER");

    // Flight model
    {
        Aircraft a; a.pos = {0, 3000, 0};
        for (int i = 0; i < 20 * 120; ++i) a.step(1.0f / 120.0f, {0, 0, 0.7f, 0});
        check(std::fabs(a.pos.y - 3000.0f) < 60.0f, "hands-off flight holds altitude (" + std::to_string(a.pos.y) + ")");
        float y0 = a.pitchAngle();
        for (int i = 0; i < 60; ++i) a.step(1.0f / 120.0f, {0, 1, 1, 0});
        check(a.pitchAngle() > y0 + 0.05f, "pulling raises the nose");

        Aircraft b;
        for (int i = 0; i < 30; ++i) b.step(1.0f / 120.0f, {1, 0, 0.7f, 0});
        check(b.bankAngle() > 0.3f, "stick right banks right (" + std::to_string(b.bankAngle()) + ")");
        float h0 = b.heading();
        for (int i = 0; i < 240; ++i) b.step(1.0f / 120.0f, FlightInput{});
        check(b.heading() > h0 + 0.02f, "right bank turns right");

        Aircraft c;
        for (int i = 0; i < 90 * 120; ++i) { c.pos.y = 1000.0f; c.step(1.0f / 120.0f, {0, 0, 1, 0}); }
        std::cout << "  top speed " << c.speed() << "\n";
        Aircraft d;
        for (int i = 0; i < 6 * 120; ++i) d.step(1.0f / 120.0f, {0, 1, 1, 0});
        std::cout << "  speed after 6 s of full pull " << d.speed() << " g " << d.g << "\n";
    }
    {
        auto rate = [](float v) -> float {
            Aircraft a; a.pos.y = 4000.0f; a.vel = {0, 0, -v};
            float best = 0.0f;
            for (int i = 0; i < 120; ++i) {
                V3 f = a.fwd();
                a.step(1.0f / 120.0f, {0, 1, 1, 0});
                best = std::max(best, std::acos(std::min(1.0f, dot(f, a.fwd()))) * 120.0f * 57.3f);
            }
            return best;
        };
        check(rate(180) > rate(250) && rate(250) > rate(350), "slower jet pitches faster above corner speed");
        check(rate(130) < rate(175), "pitch rate falls away below corner speed");

        Aircraft a; a.pos.y = 4000.0f; a.vel = {0, 0, -115.0f};
        bool hit = false;
        for (int i = 0; i < 360; ++i) { a.step(1.0f / 120.0f, {0, 1, 0.3f, 0}); hit = hit || a.stalled; }
        check(hit && a.fwd().y < 0.3f, "slow hard pull stalls and the nose drops");
        for (int i = 0; i < 12 * 120; ++i) a.step(1.0f / 120.0f, {0, 0, 1, 0});
        check(!a.stalled && a.speed() > 125.0f, "easing off with power recovers");

        Aircraft r;
        for (int i = 0; i < 240; ++i) r.step(1.0f / 120.0f, {0, 0, 0.7f, 1});
        check(r.heading() > 0.15f && std::fabs(r.bankAngle()) < 0.2f, "right rudder yaws right");
    }
    {
        auto slow = [](float t) -> float {
            Aircraft a; a.pos.y = 3000.0f;
            for (int i = 0; i < 4 * 120; ++i) a.step(1.0f / 120.0f, {0, 0, t, 0});
            return a.speed();
        };
        check(slow(0.0f) < slow(0.13f) - 25.0f, "speedbrake slows the jet much faster than idle power");
    }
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
    }
    {
        Game g(1); g.sams.clear(); g.jet.pos = {0, 3000, 9000}; g.jet.fuel = 0.0001f;
        float v0 = g.jet.speed();
        g.input = {0, 0, 1, 0};
        for (int i = 0; i < 6 * 120; ++i) g.step(1.0f / 120.0f);
        check(g.jet.alive && g.jet.fuel == 0.0f && g.jet.speed() < v0 - 8.0f && !g.jet.afterburner(),
              "an empty tank stops the engine but the jet still glides");
    }
    {
        struct PassRes { float hits; bool fired; bool flak; };
        auto pass = [&](float height, bool weave) -> PassRes {
            float total = 0.0f; bool fired = false, flak = false;
            for (int k = 0; k < 20; ++k) {
                Game g(sea, k + 1); g.sams.clear();
                float y = g.terrain.surface(0, 0) + height;
                g.jet.pos = {static_cast<float>(k) * 40.0f - 400.0f, std::max(y, 60.0f), 3000.0f};
                g.jet.vel = {0, 0, -230.0f};
                for (int i = 0; i < 20 * 120 && g.jet.alive; ++i) {
                    float t = static_cast<float>(i) / 120.0f;
                    float bank = std::sin(t * 1.3f) > 0.0f ? 1.15f : -1.15f;
                    g.input = weave
                        ? FlightInput{clampf((bank - g.jet.bankAngle()) * 2.0f, -1.0f, 1.0f), 0.45f, 0.9f, 0.0f}
                        : FlightInput{0.0f, 0.0f, 0.75f, 0.0f};
                    g.step(1.0f / 120.0f);
                    fired = fired || !g.rounds.empty();
                    flak = flak || !g.shells.empty();
                }
                total += g.aaDamage;
            }
            return {total / 20.0f, fired, flak};
        };
        auto low = pass(400, false), lowW = pass(400, true), high = pass(1500, false), highW = pass(1500, true);
        check(low.fired && high.flak && !high.fired, "tracers low, flak high");
        check(low.hits > lowW.hits && high.hits > highW.hits, "weaving spoils the gunners' aim");
        bool gunStagesOk = true;
        for (int n = 1; n <= 3; ++n) if (!Game(n).guns.empty()) gunStagesOk = false;
        for (int n = 4; n <= Game::finalSortie(); ++n) if (Game(n).guns.empty()) gunStagesOk = false;
        check(gunStagesOk, "guns appear from stage 4");
    }
    {
        std::vector<float> ahead, lead;
        for (int k = 0; k < 12; ++k) {
            Game g(sea, 1); g.sams.clear();
            if (g.guns.empty()) break;
            g.guns.resize(1);
            AAGun* gun = g.guns[0].get();
            g.jet.pos = {gun->pos.x + 500.0f + static_cast<float>(k) * 70.0f, 350.0f, gun->pos.z + 1300.0f};
            g.jet.vel = {0, 0, -220.0f};
            for (int i = 0; i < 11 * 120; ++i) {
                g.input = {0, 0, 0.75f, 0};
                g.step(1.0f / 120.0f);
                for (const auto& r : g.rounds) {
                    if (r.age >= 1.0f / 100.0f) continue;
                    V3 a = r.pos, b = g.jet.pos, v = r.vel;
                    float best = 1e9f, at = 0.0f;
                    for (int s = 0; s < 400; ++s) {
                        a += v * 0.005f; v.y -= kGravity * 0.005f; b += g.jet.vel * 0.005f;
                        float d = distance(a, b);
                        if (d < best) { best = d; at = dot(a - b, normalize(g.jet.vel)); }
                    }
                    ahead.push_back(at);
                    lead.push_back(std::acos(clampf(dot(normalize(r.vel), normalize(g.jet.pos - r.pos)), -1.0f, 1.0f)) * 57.3f);
                }
            }
        }
        float mean = ahead.empty() ? 0.0f : std::accumulate(ahead.begin(), ahead.end(), 0.0f) / static_cast<float>(ahead.size());
        float maxLead = lead.empty() ? 0.0f : *std::max_element(lead.begin(), lead.end());
        check(ahead.size() > 100 && std::fabs(mean) < 5.0f && maxLead > 8.0f, "AA leads the jet instead of trailing it");
    }
    {
        int land = 0, tried = 0;
        for (int n = 4; n <= Game::finalSortie(); ++n) {
            if (Stage::number(n).map == MapKind::Ocean) continue;
            Game g(n, 3); g.sams.clear();
            auto room = [&](const AAGun& a) {
                float best = 1e9f;
                for (const auto& s : g.structures) if (s.primary) best = std::min(best, flatLength(s.pos - a.pos));
                return best;
            };
            size_t bestI = 0;
            for (size_t i = 1; i < g.guns.size(); ++i) if (room(*g.guns[i]) > room(*g.guns[bestI])) bestI = i;
            std::unique_ptr<AAGun> gun = std::move(g.guns[bestI]);
            g.guns.clear();
            AAGun* gunPtr = gun.get();
            g.guns.push_back(std::move(gun));
            tried += 1;
            g.jet.pos = gunPtr->pos + V3{0, 1300, 3600};
            g.jet.vel = {0, 0, -200};
            for (int i = 0; i < 40 * 120 && g.jet.alive && !gunPtr->dead; ++i) {
                g.input = {0, 0, 0.7f, 0};
                if (g.bombsDropped == 0) {
                    if (auto s = g.solveDrop()) {
                        if (auto k = g.lockTarget(s->point, s->time)) {
                            if (flatLength(*k - gunPtr->pos) < 1.0f) g.dropBomb();
                        }
                    }
                }
                g.step(1.0f / 120.0f);
            }
            if (gunPtr->dead && g.gunsKilled == 1 && g.bombsDropped == 1) land += 1;
        }
        check(land >= tried - 1, "one guided bomb destroys an AA gun (" + std::to_string(land) + "/" + std::to_string(tried) + ")");

        Game g(sea); g.sams.clear();
        int ship = *g.guns[0]->mount;
        int on = 0;
        for (const auto& gun : g.guns) if (gun->mount == ship) ++on;
        g.jet.pos = g.structures[ship].pos + V3{0, 1300, 3600};
        g.jet.vel = {0, 0, -200};
        for (int i = 0; i < 40 * 120 && g.jet.alive && g.structures[ship].alive(); ++i) {
            g.input = {0, 0, 0.7f, 0};
            if (g.bombs.empty()) {
                if (auto s = g.solveDrop()) {
                    if (auto k = g.lockTarget(s->point, s->time)) {
                        if (flatLength(*k - g.structures[ship].pos) < 1.0f) g.dropBomb();
                    }
                }
            }
            g.step(1.0f / 120.0f);
        }
        int deadOnShip = 0;
        for (const auto& gun : g.guns) if (gun->mount == ship && gun->dead) ++deadOnShip;
        check(!g.structures[ship].alive() && deadOnShip == on, "sinking a ship silences its guns");
    }
    // Ground collision
    {
        Game g(1); g.sams.clear();
        g.jet.pos = {3000, 2500, 3000};
        g.input = {0, -1, 0.8f, 0};
        for (int i = 0; i < 60 * 120 && g.jet.alive; ++i) g.step(1.0f / 120.0f);
        check(g.outcome == Outcome::Crashed, "flying into the ground crashes");
        check(std::fabs(g.agl()) < 12.0f, "crash happens at the surface");
    }
    // Landing, service and takeoff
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
            if (g.jet.onGround && g.bombsLeft == Game::kBombLoad && g.jet.hp >= 100.0f && !g.servicing) break;
        }
        check(g.jet.alive && g.jet.onGround, "a normal approach lands safely");
        check(g.bombsLeft == Game::kBombLoad && g.jet.hp >= 100.0f && g.jet.fuel > 0.99f && g.chaffLeft == Game::kChaffLoad,
              "stopping on the runway rearms, repairs and refuels");
        for (int i = 0; i < 40 * 120 && g.jet.alive && g.agl() < 200.0f; ++i) {
            g.input = {0, flatLength(g.jet.vel) > 85.0f ? 0.35f : 0.0f, 1.0f, 0.0f};
            g.step(1.0f / 120.0f);
        }
        check(g.jet.alive && !g.jet.onGround && g.agl() >= 200.0f, "takes off again under full power");

        Game firm = approach(110, 15);
        firm.jet.rot = Quat::fromAngleAxis(-0.13f, {1, 0, 0});
        for (int i = 0; i < 12 * 120 && firm.jet.alive && !firm.jet.onGround; ++i) { firm.input = {0, 0, 0.4f, 0}; firm.step(1.0f / 120.0f); }
        check(firm.jet.alive && firm.jet.onGround, "a steep 3000 ft/min arrival with no flare is still a landing");

        Game fast = approach(170, 5);
        for (int i = 0; i < 12 * 120 && fast.jet.alive && !fast.jet.onGround; ++i) { fast.input = {0, -0.05f, 0.7f, 0}; fast.step(1.0f / 120.0f); }
        check(!fast.jet.alive, "touching down far too fast crashes");

        Game hard = approach(105, 34);
        hard.jet.rot = Quat::fromAngleAxis(-0.33f, {1, 0, 0});
        for (int i = 0; i < 12 * 120 && hard.jet.alive && !hard.jet.onGround; ++i) { hard.input = {0, -0.1f, 0.5f, 0}; hard.step(1.0f / 120.0f); }
        check(!hard.jet.alive, "diving into the runway crashes");

        bool clear = true;
        for (int n = 1; n <= Game::finalSortie(); ++n) {
            Game gn(n, n);
            for (int k = 0; k <= 50; ++k) {
                float d = static_cast<float>(k) * 100.0f;
                for (float s : {-1.0f, 1.0f}) {
                    if (gn.terrain.surface(0.0f, Airbase::kZ + s * (Airbase::kHalfLength + d)) > Airbase::kLevel + 5.0f + d * 0.052f) clear = false;
                }
            }
            for (const auto& s : gn.sams) if (flatLength(s->pos - Airbase::center()) < SAMSite::kLaunchRange) clear = false;
        }
        check(clear, "every stage has clear approaches and a base out of SAM reach");
    }
    // Take-off
    {
        bool allGood = true;
        for (float pull : {0.25f, 0.5f, 0.8f, 1.0f}) {
            for (float late : {80.0f, 95.0f, 120.0f}) {
                Game g(1); g.sams.clear();
                g.jet.pos = Airbase::center() + V3{0, 2.9f, 1300};
                g.jet.vel = {}; g.jet.onGround = true; g.jet.gear = 1; g.jet.flaps = 1;
                int lifts = 0; bool was = true, up = false; float low = 1e9f;
                for (int i = 0; i < 40 * 120 && g.jet.alive && g.agl() < 260.0f; ++i) {
                    g.input = {0, flatLength(g.jet.vel) > late ? (g.jet.pitchAngle() > 0.5f ? 0.0f : pull) : 0.0f, 1.0f, 0.0f};
                    g.step(1.0f / 120.0f);
                    if (was && !g.jet.onGround) ++lifts;
                    was = g.jet.onGround;
                    if (lifts > 0) low = std::min(low, g.jet.vel.y);
                    if (g.jet.gear == 0.0f) up = true;
                }
                if (!g.jet.alive || lifts != 1 || g.landings > 0 || low < -0.5f || !up) allGood = false;
            }
        }
        check(allGood, "take-off is clean and the wheels come up");
    }
    // Target spacing & moving targets
    {
        float near = 1e9f; bool ok = true;
        for (int n = 1; n <= Game::finalSortie(); ++n) {
            for (int l = 1; l <= 12; ++l) {
                Game g(n, l);
                std::vector<const Structure*> t;
                int movingCount = 0;
                for (const auto& s : g.structures) {
                    if (s.primary) { t.push_back(&s); if (s.route.has_value()) ++movingCount; }
                }
                if (static_cast<int>(t.size()) != g.stage.targets || movingCount != g.stage.moving) ok = false;
                float least = 1e9f;
                for (size_t i = 0; i < t.size(); ++i) {
                    for (size_t k = i + 1; k < t.size(); ++k) {
                        V3 pi = t[i]->route ? t[i]->route->center : t[i]->pos;
                        V3 pk = t[k]->route ? t[k]->route->center : t[k]->pos;
                        least = std::min(least, flatLength(pi - pk));
                    }
                }
                if (t.size() > 1) near = std::min(near, least);
                for (size_t i = 0; i < g.structures.size(); ++i) {
                    if (!g.structures[i].route) continue;
                    for (float s = 0.0f; s < 400.0f; s += 5.0f) {
                        V3 p = g.place(static_cast<int>(i), s).pos;
                        bool isSea = g.stage.map == MapKind::Ocean;
                        float h = g.terrain.height(p.x, p.z);
                        if (isSea ? (h > -1.0f) : (h < 3.0f || g.terrain.surface(p) > h + 0.1f)) ok = false;
                    }
                }
            }
        }
        check(near > 1500.0f, "targets are far apart");
        check(ok, "moving targets keep to clear ground and open sea");
    }
    // Guided bomb leads moving targets
    {
        int hits = 0, tries = 0;
        const auto& all = Stage::all();
        for (size_t idx = 0; idx < all.size(); ++idx) {
            if (all[idx].moving <= 0) continue;
            int n = static_cast<int>(idx) + 1;
            for (int l = 1; l <= 4; ++l) {
                Game g(n, l); g.sams.clear(); g.guns.clear();
                int i = -1;
                for (size_t k = 0; k < g.structures.size(); ++k) {
                    if (g.structures[k].primary && g.structures[k].route) { i = static_cast<int>(k); break; }
                }
                g.jet.pos = g.structures[i].pos + V3{0, 1500, 6500};
                g.jet.vel = {0, 0, -220};
                tries += 1;
                for (int step = 0; step < 40 * 120 && g.jet.alive && g.structures[i].alive(); ++step) {
                    V3 d = g.structures[i].pos - g.jet.pos;
                    float e = std::atan2(d.x, -d.z) - g.jet.heading();
                    g.input = {clampf((clampf(e * 2.0f, -0.5f, 0.5f) - g.jet.bankAngle()) * 2.0f, -1.0f, 1.0f), 0.0f, 0.7f, 0.0f};
                    if (g.bombsDropped == 0) {
                        if (auto f = g.solveDrop()) {
                            if (auto k = g.lock(f->point, f->time)) {
                                if (k->structure == i && !g.blocked(*k)) g.dropBomb();
                            }
                        }
                    }
                    g.step(1.0f / 120.0f);
                }
                if (!g.structures[i].alive() && g.bombsDropped == 1) hits += 1;
            }
        }
        check(hits >= tries - 1, "one guided bomb kills a moving target (" + std::to_string(hits) + "/" + std::to_string(tries) + ")");
    }
    // City towers block shallow drops
    {
        auto openShare = [](float height, float dive) -> float {
            int clear = 0, total = 0;
            for (const char* name : {"DOWNTOWN", "LAST DANCE"}) {
                int sIdx = stageByName(name);
                for (int l = 1; l <= 3; ++l) {
                    Game g(sIdx, l); g.sams.clear(); g.guns.clear();
                    for (size_t i = 0; i < g.structures.size(); ++i) {
                        if (!g.structures[i].primary) continue;
                        for (int h = 0; h < 24; ++h) {
                            Quat q = Quat::fromAngleAxis(static_cast<float>(h) * kPi / 12.0f, {0, 1, 0})
                                   * Quat::fromAngleAxis(-dive, {1, 0, 0});
                            V3 at = g.structures[i].pos;
                            g.jet.rot = q; g.jet.vel = g.jet.fwd() * 220.0f;
                            V3 p = at + V3{0, height, 0}, u = g.jet.vel, t{0, height, 0};
                            while (t.y > 0.0f) Game::bombStep(t, u, 0.05f);
                            p.x -= t.x; p.z -= t.z; g.jet.pos = p; total += 1;
                            if (!g.blocked({at + V3{0, g.structures[i].half.y, 0}, static_cast<int>(i)})) clear += 1;
                        }
                    }
                }
            }
            return static_cast<float>(clear) / static_cast<float>(total);
        };
        float r0 = openShare(300.0f, 0.0f);
        float r6 = openShare(1000.0f, 0.8f);
        check(r0 < 0.65f && r6 > 0.9f, "city towers block shallow drops but not steep ones");
    }
    // Missile agility
    {
        Game g(1);
        Missile m(g.sams[0].get(), {0, 5000, 0});
        auto lim = [&](float v, float y) { m.vel = {0, 0, -v}; m.pos.y = y; return m.turnLimit() / kGravity; };
        check(lim(700, 1000) > lim(350, 1000) * 3.0f && lim(500, 1000) > lim(500, 6000),
              "missile agility depends on speed and height");
    }
    // Bomb on pipper + egress
    {
        Game g(1); g.sams.clear(); g.jet.pos = {0, 900, 6000}; g.input.throttle = 0.7f;
        for (int i = 0; i < 60 * 120; ++i) {
            if (g.bombsLeft == 8) {
                if (auto p = g.predictImpact(); p && p->z < 5.0f) g.dropBomb();
            }
            g.step(1.0f / 120.0f);
            if (g.bombsLeft < 8 && g.bombs.empty()) break;
        }
        check(g.egress(), "bomb released on the pipper destroys the bunker");
        g.jet.rot = Quat::fromAngleAxis(-g.egressHeading, {0, 1, 0});
        g.jet.vel = g.jet.fwd() * 250.0f;
        for (int i = 0; i < 60 * 120 && !g.outcome.has_value(); ++i) {
            g.input.pitch = g.jet.pitchAngle() < 0.3f ? 0.2f : 0.0f;
            g.step(1.0f / 120.0f);
        }
        check(g.outcome == Outcome::Success, "flying out on the egress heading wins");
    }
    // Guided release off to one side
    {
        for (auto [alt, side] : std::vector<std::pair<float, float>>{{900, 200}, {400, 120}, {250, 60}}) {
            Game g(1); g.sams.clear(); g.input.throttle = 0.7f;
            Quat bestRun = Quat::identity();
            float bestPeak = 1e9f;
            for (int r = 0; r < 36; ++r) {
                Quat q = Quat::fromAngleAxis(static_cast<float>(r) * kPi / 18.0f, {0, 1, 0});
                float pk = -1e9f;
                for (int k = 0; k <= 35; ++k) pk = std::max(pk, g.terrain.surface(q.act({side, 0, static_cast<float>(k) * 100.0f})));
                if (pk < bestPeak) { bestPeak = pk; bestRun = q; }
            }
            g.jet.pos = bestRun.act({side, 0, 3500}) + V3{0, g.targetCenter.y + alt, 0};
            g.jet.rot = bestRun; g.jet.vel = g.jet.fwd() * 280.0f;
            for (int i = 0; i < 60 * 120; ++i) {
                if (g.bombsLeft == 8) {
                    if (auto s = g.solveDrop(); s && g.lockTarget(s->point, s->time).has_value()) g.dropBomb();
                }
                g.step(1.0f / 120.0f);
                if (g.bombsLeft < 8 && g.bombs.empty()) break;
            }
            check(g.egress(), "guided bomb from " + std::to_string(static_cast<int>(alt)) + " m hits off-axis");
        }
        Game g(1); g.sams.clear(); g.jet.pos = {900, 900, 5000};
        auto s = g.solveDrop();
        check(!s || !g.lockTarget(s->point, s->time).has_value(), "no lock when far off target");
    }
    // SAM duels
    auto rateFn = [](const PilotFn& p) -> std::pair<int, int> {
        std::atomic<int> hits{0};
        constexpr int n = 90;
        parallelFor(n, [&](int k) {
            if (duel(3000.0f + 500.0f * static_cast<float>(k / 9), -1.6f + 0.4f * static_cast<float>(k % 9), 2500.0f, p).first) {
                hits.fetch_add(1);
            }
        });
        return {hits.load(), n};
    };
    {
        auto s = rateFn(levelPilot);
        check(static_cast<float>(s.first) / static_cast<float>(s.second) > 0.8f,
              "non-maneuvering jet is usually hit (" + std::to_string(s.first) + "/" + std::to_string(s.second) + ")");
        auto br = rateFn(breaker(2500.0f));
        check(static_cast<float>(br.first) / static_cast<float>(br.second) < 0.4f,
              "a well-timed break defeats most shots (" + std::to_string(br.first) + "/" + std::to_string(br.second) + " hit)");
        auto r45 = rateFn([](const Aircraft&, const Missile*) {
            return FlightInput{0.707f * (0.45f + 0.55f * 0.707f), 0.707f * (0.65f + 0.35f * 0.707f), 1.0f, 0.0f};
        });
        check(r45.first * 2 > r45.second,
              "holding the stick at 45 degrees no longer beats missiles (" + std::to_string(r45.first) + "/" + std::to_string(r45.second) + " hit)");

        auto chaffHits = [](float at) -> int {
            std::atomic<int> hits{0};
            parallelFor(90, [&](int k) {
                Game g(1); g.sams.resize(1);
                SAMSite* s = g.sams[0].get();
                g.jet.pos = s->pos + V3{0, 2500, 3000.0f + 500.0f * static_cast<float>(k / 9)};
                g.jet.rot = Quat::fromAngleAxis(-1.6f + 0.4f * static_cast<float>(k % 9), {0, 1, 0});
                g.jet.vel = g.jet.fwd() * 280.0f;
                s->seen = 5; s->lost = 0; s->los = true; g.launch(s); s->rounds = 0;
                for (int i = 0; i < 30 * 120 && !g.missiles.empty() && g.jet.hp > 99.0f; ++i) {
                    Missile* m = g.missiles[0].get();
                    g.input = levelPilot(g.jet, m);
                    if (g.chaffLeft == Game::kChaffLoad && m->age > 1.0f && Game::timeToImpact(*m, g.jet) < at) g.releaseChaff();
                    g.step(1.0f / 120.0f);
                }
                if (g.jet.hp < 99.0f) hits.fetch_add(1);
            });
            return hits.load();
        };
        int c0 = chaffHits(0.5f), c2 = chaffHits(1.4f), c3 = chaffHits(2.0f), c4 = chaffHits(2.8f), c5 = chaffHits(5.0f), c6 = chaffHits(8.0f);
        check(c2 < 15 && c3 < 15 && c4 < 15, "well-timed chaff saves a jet flying straight");
        check(c0 > 55 && c5 > 50 && c6 > 50, "chaff too early or too late does not");
    }
    // Sound
    {
        auto delay = [](float d, bool away) -> float {
            Game g(1); g.sams.clear(); g.guns.clear();
            g.jet.pos = {0, 2500, 0}; g.jet.rot = Quat::identity(); g.jet.vel = g.jet.fwd() * 250.0f;
            g.input.throttle = 0.7f; g.explode(g.jet.pos + V3{0, 0, away ? d : -d}, 10.0f, 1.0f); g.events.clear();
            float t0 = g.time;
            for (int i = 0; i < 60 * 120; ++i) {
                g.step(1.0f / 120.0f);
                for (const auto& ev : g.events) if (ev.kind == GameEvent::Kind::Explosion) return g.time - t0;
            }
            return -1.0f;
        };
        float head = delay(2000, false), tail = delay(1000, true), now = delay(1, false);
        check(std::fabs(head - 2000.0f / (343.0f + 250.0f)) < 0.3f && tail > 8.0f && now < 0.1f, "explosions reach the jet at the speed of sound");

        V3 o{}, jet{0, 0, -250};
        float inboundD = Acoustics::doppler({0, 0, 900}, {0, 0, -800}, o, jet);
        float goneD = Acoustics::doppler({0, 0, -900}, {0, 0, -800}, o, jet);
        check(inboundD > 1.8f && goneD < 0.6f && std::fabs(Acoustics::doppler({0, 0, 900}, jet, o, jet) - 1.0f) < 0.01f,
              "missile pitch rises inbound and drops once past");

        auto tone = [](float pitch) -> std::pair<float, float> {
            HissVoice v; uint32_t seed = 1; float last = 0, sum = 0; int cross = 0;
            for (int i = 0; i < 33000; ++i) {
                seed = seed * 1664525u + 1013904223u;
                float x = v.next(static_cast<float>(seed >> 16) / 32768.0f - 1.0f, 1.0f, pitch);
                if (i > 11000) { if (x * last < 0.0f) ++cross; sum += x * x; }
                last = x;
            }
            return {static_cast<float>(cross) / 2.0f / (22000.0f / 11025.0f), std::sqrt(sum / 22000.0f)};
        };
        std::vector<std::pair<float, float>> hs;
        for (float p : {0.35f, 0.6f, 1.0f, 1.5f, 2.0f, 2.8f}) hs.push_back(tone(p));
        bool mono = true, steady = true;
        for (size_t i = 0; i + 1 < hs.size(); ++i) if (hs[i].first >= hs[i + 1].first) mono = false;
        for (const auto& h : hs) if (h.second <= 0.05f || h.second >= 1.0f) steady = false;
        check(mono && steady, "hiss follows the pitch and stays steady");
    }
    // KeyStick
    {
        auto hold = [](float t) { KeyStick k; for (int i = 0; i < static_cast<int>(t * 60.0f); ++i) k.step(1.0f / 60.0f, 1.0f, -1.0f); return k; };
        KeyStick tap = hold(0.07f), full = hold(0.4f), back = full;
        for (int i = 0; i < 10; ++i) back.step(1.0f / 60.0f, 0.0f, 0.0f);
        KeyStick taps; float top = 0;
        for (int i = 0; i < 120; ++i) { taps.step(1.0f / 60.0f, (i % 12 < 4) ? 1.0f : 0.0f, 0.0f); top = std::max(top, taps.x); }
        check(tap.x < 0.3f && tap.x > 0.1f && full.x == 1.0f && full.y == -1.0f && back.x == 0.0f && top < 0.35f,
              "keyboard taps give light control and holds give full");
    }
    // Landing needles
    {
        bool ok = true;
        for (float dir : {1.0f, -1.0f}) {
            for (float x : {-150.0f, 150.0f}) {
                for (float up : {-40.0f, 40.0f}) {
                    Game g(1); float out = 3000.0f; g.bombsLeft = 0;
                    g.jet.pos = {x, Airbase::kRestHeight + out * 0.052f + up, Airbase::kZ - dir * (Airbase::kHalfLength - 400.0f + out)};
                    g.jet.rot = Quat::fromAngleAxis(dir > 0.0f ? kPi : 0.0f, {0, 1, 0});
                    g.jet.vel = g.jet.fwd() * 115.0f;
                    bool toRight = dot({-x, 0, 0}, g.jet.rot.act({1, 0, 0})) > 0.0f;
                    auto n = g.ils();
                    if (!n || (n->course > 0.0f) != toRight || (n->slope > 0.0f) != (up < 0.0f) || std::fabs(n->course) >= 1.0f || std::fabs(n->slope) >= 1.0f) ok = false;
                    g.jet.pos.x = 0; g.jet.pos.y -= up;
                    auto m = g.ils();
                    if (!m || std::fabs(m->course) >= 0.01f || std::fabs(m->slope) >= 0.01f) ok = false;
                    g.jet.vel = -g.jet.vel;
                    if (g.ils().has_value()) ok = false;
                }
            }
        }
        check(ok, "landing needles point the right way, centre on the path, and hide when flying away");
    }
    // Missile lead
    {
        Game g(1); g.sams.resize(1); SAMSite* s = g.sams[0].get();
        g.jet.pos = s->pos + V3{-1500, 2000, 4500};
        g.jet.rot = Quat::fromAngleAxis(-kPi * 0.5f, {0, 1, 0});
        g.jet.vel = g.jet.fwd() * 280.0f;
        s->seen = 5; s->lost = 0; s->los = true; g.launch(s);
        for (int i = 0; i < 4 * 120; ++i) g.step(1.0f / 120.0f);
        Missile* m = g.missiles[0].get();
        V3 toJet = normalize(g.jet.pos - m->pos);
        float lead = dot(normalize(m->vel) - toJet, normalize(g.jet.vel));
        check(lead > 0.15f, "missile leads a crossing target");
    }
    // Sites on land
    for (int n = 1; n <= Game::finalSortie(); ++n) {
        Game g(n);
        bool onLand = true;
        for (const auto& s : g.sams) if (s->pos.y <= 5.0f) onLand = false;
        check(onLand, "sites are on land (sortie " + std::to_string(n) + ")");
    }

    // Bot simulations across all 13 stages
    int levelEnv = 1;
    if (const char* e = std::getenv("LEVEL")) levelEnv = std::atoi(e);
    Difficulty botLevel = static_cast<Difficulty>(clampf(static_cast<float>(levelEnv), 0.0f, 3.0f));

    std::mutex mtx;
    std::map<int, std::vector<int>> peaks;
    std::map<int, int> landingsMap, refuels;
    std::map<int, std::vector<int>> medals;
    std::map<int, std::vector<float>> burned;
    std::map<int, float> aaDamageMap;
    int badLogs = 0;

    auto fly = [&](int sortie, float offset, int layout, bool nonstop) -> std::unique_ptr<Game> {
        auto gp = std::make_unique<Game>(sortie, layout, botLevel);
        Game& g = *gp;
        g.jet.pos.x = offset;
        bool danger = false;
        int tick = 0;
        std::optional<FlightInput> dodge;
        float lastDrop = -9.0f, used = 0.0f;
        int peak = 0, stops = 0, fuelStops = 0;

        while (!g.finished() && g.time < 1200.0f) {
            auto inb = g.inbound();
            std::set<const SAMSite*> firingSites;
            for (Missile* m : inb) firingSites.insert(m->site);
            peak = std::max(peak, static_cast<int>(firingSites.size()));

            const Aircraft& j = g.jet;
            V3 want{};
            float gain = 4.0f;
            Missile* threat = g.closestMissile();

            if (!nonstop && threat && distance(threat->pos, j.pos) < 2100.0f) {
                V3 los = normalize(threat->pos - j.pos);
                V3 side = cross(los, {0, 1, 0});
                want = normalize(side * (dot(side, j.right()) > 0.0f ? 1.0f : -1.0f) + V3{0, 0.25f, 0});
                gain = 30.0f;
            } else if (!nonstop && !g.egress() && g.needsBase()) {
                V3 d = Airbase::center() - j.pos;
                float flat = std::max(flatLength(d), 1.0f);
                float floor = 0.0f;
                for (int k = 1; k <= 12; ++k) floor = std::max(floor, g.terrain.surface(j.pos + j.vel * (static_cast<float>(k) * 0.7f)));
                want = normalize({d.x / flat, clampf((floor + 330.0f - j.pos.y) / 1200.0f, -0.3f, 0.5f), d.z / flat});
                if (flat < 900.0f) {
                    used += 1.0f - g.jet.fuel;
                    if (g.jet.fuel < Game::kLowFuel) ++fuelStops;
                    g.jet.fuel = 1.0f; g.jet.hp = 100.0f; g.chaffLeft = Game::kChaffLoad; g.bombsLeft = Game::kBombLoad;
                    g.time += 60.0f; ++stops;
                }
            } else {
                V3 t = g.exitPoint() + g.egressDir() * 1500.0f;
                float bestT = 1e9f;
                for (const auto& s : g.structures) {
                    if (s.primary && s.alive()) {
                        float d2 = flatLength(s.pos - j.pos);
                        if (d2 < bestT) { bestT = d2; t = s.pos; }
                    }
                }
                V3 d = t - j.pos;
                float flat = std::max(flatLength(d), 1.0f);
                float floor = 0.0f;
                for (int k = 1; k <= 12; ++k) floor = std::max(floor, g.terrain.surface(j.pos + j.vel * (static_cast<float>(k) * 0.7f)));
                want = normalize({d.x / flat, clampf((floor + (g.stage.map == MapKind::City && !g.egress() ? 1300.0f : 330.0f) - j.pos.y) / 1200.0f, -0.3f, 0.5f), d.z / flat});
                if (!g.egress() && flat < (g.stage.map == MapKind::City ? 5200.0f : 2200.0f) && dot({j.fwd().x, 0, j.fwd().z}, d / flat) < 0.6f) {
                    want.x = j.fwd().x; want.z = j.fwd().z;
                }
                if (!g.egress() && g.time - lastDrop > 1.2f) {
                    if (auto s = g.solveDrop()) {
                        if (auto k = g.lock(s->point, s->time)) {
                            bool alreadyBombed = false;
                            for (const auto& b : g.bombs) if (b.aim && flatLength(*b.aim - t) < 5.0f) alreadyBombed = true;
                            if (flatLength(k->point - t) < 5.0f && !g.blocked(*k) && (!nonstop || !alreadyBombed)) {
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
            g.input = {clampf(roll * 1.5f, -1.0f, 1.0f), std::fabs(roll) < 0.8f ? clampf(off * gain, 0.0f, 1.0f) : 0.1f,
                       (nonstop && !threat) ? 0.79f : 0.95f, 0.0f};

            if (threat) {
                float tti = Game::timeToImpact(*threat, j);
                if (tti >= 1.3f && tti <= 2.6f && (!nonstop || danger)) g.releaseChaff();
            }
            if (nonstop) {
                if (tick % 6 == 0) dodge = evade(g, g.input, danger);
                if (dodge) g.input = *dodge;
                ++tick;
            }
            for (int k = 0; k < 4; ++k) g.step(1.0f / 120.0f);
            g.events.clear(); g.particles.clear();
        }
        if (!nonstop) {
            std::lock_guard<std::mutex> lk(mtx);
            peaks[sortie].push_back(peak);
            landingsMap[sortie] += stops;
            medals[sortie].push_back(static_cast<int>(g.medal()));
            if (auto why = unsound(g)) { ++badLogs; std::cout << "  bad log " << sortie << " " << layout << " " << *why << "\n"; }
            aaDamageMap[sortie] += g.aaDamage;
            refuels[sortie] += fuelStops > 0 ? 1 : 0;
            if (g.outcome == Outcome::Success) burned[sortie].push_back(used + 1.0f - g.jet.fuel);
        }
        return gp;
    };

    int sorties = Game::finalSortie();
    constexpr int runs = 32;
    std::vector<std::unique_ptr<Game>> games(sorties * runs);
    parallelFor(sorties * runs, [&](int k) {
        games[k] = fly(k / runs + 1, -6000.0f + 12000.0f * static_cast<float>(k % runs) / static_cast<float>(runs - 1), k % runs + 1, false);
    });

    int firstWins = 0;
    for (int n = 1; n <= sorties; ++n) {
        int wins = 0;
        for (int i = (n - 1) * runs; i < n * runs; ++i) if (games[i]->outcome == Outcome::Success) ++wins;
        if (n == 1) firstWins = wins;
        bool multi = false;
        for (int p : peaks[n]) if (p > 1) multi = true;
        check((wins >= 6 || difficultyIndex(botLevel) > 1) && multi,
              "sortie " + std::to_string(n) + " (" + Stage::number(n).name + ") winnable (" + std::to_string(wins) + "/" + std::to_string(runs) + ")");
    }
    check(firstWins >= 22 || difficultyIndex(botLevel) > 1, "sortie 1 is comfortable for a simple bot");

    constexpr int solo = 24;
    std::vector<std::unique_ptr<Game>> soloGames(sorties * solo);
    parallelFor(sorties * solo, [&](int k) {
        soloGames[k] = fly(k / solo + 1, -6000.0f + 12000.0f * static_cast<float>(k % solo) / static_cast<float>(solo - 1), 500 + k % solo, true);
    });
    for (int n = 1; n <= sorties; ++n) {
        int wins = 0; int minFuel = 100; bool okSolo = true;
        for (int i = (n - 1) * solo; i < n * solo; ++i) {
            if (soloGames[i]->outcome == Outcome::Success) {
                ++wins;
                int fl = static_cast<int>(soloGames[i]->jet.fuel * 100.0f);
                minFuel = std::min(minFuel, fl);
                if (soloGames[i]->landings != 0 || soloGames[i]->jet.fuel <= 0.0f) okSolo = false;
            }
        }
        check(wins >= 2 && minFuel >= 20 && okSolo,
              "stage " + std::to_string(n) + " can be won on one tank (" + std::to_string(wins) + "/" + std::to_string(solo) + ", min fuel " + std::to_string(minFuel) + "%)");
    }
    for (int n = 1; n <= 9; ++n) {
        int okCount = 0;
        for (float b : burned[n]) if (b <= 1.0f) ++okCount;
        check(okCount * 4 >= static_cast<int>(burned[n].size()) * 3, "sortie " + std::to_string(n) + " fits on one tank");
    }
    check(badLogs == 0, "every flight recording matches its mission");
    bool silverAll = true;
    for (int n = 1; n <= sorties; ++n) {
        bool has = false;
        for (int m : medals[n]) if (m >= 2) has = true;
        if (!has) silverAll = false;
    }
    check(silverAll, "silver or better is reachable on every stage");

    // Replay alignment & runway flat
    {
        Game g(3); g.sams.clear(); g.input = {0, 0, 0.7f, 0};
        for (int i = 0; i < 5 * 120; ++i) g.step(1.0f / 120.0f);
        auto smp = g.log.sample(2.5f);
        check(smp && distance(smp->pos, g.log.jet[25].pos) < 1.0f && std::fabs(g.log.length - 5.0f) < 0.05f,
              "replay time lines up with mission time");
    }
    {
        bool strip = true;
        for (int n = 1; n <= sorties; ++n) {
            Game g(n, n);
            for (const auto& s : g.structures) {
                if (Airbase::contains(s.pos + V3{s.half.x, 0, 0}) || Airbase::contains(s.pos - V3{s.half.x, 0, 0})) strip = false;
            }
            for (const auto& b : g.terrain.buildings) if (Airbase::keepClear(b.x, b.z)) strip = false;
            for (float x = -Airbase::kHalfWidth; x <= Airbase::kHalfWidth; x += 20.0f) {
                for (float z = -Airbase::kHalfLength; z <= Airbase::kHalfLength; z += 50.0f) {
                    if (std::fabs(g.terrain.surface(x, Airbase::kZ + z) - Airbase::kLevel) > 0.1f) strip = false;
                }
            }
        }
        check(strip, "the runway is flat and empty on every stage");
    }
    // Random layouts & egress
    {
        bool full = true, safe = true, quiet = true, near = true;
        std::set<int> sectors;
        for (Difficulty d : {Difficulty::Easy, Difficulty::Medium, Difficulty::Hard, Difficulty::TopGun}) {
            for (int n = 1; n <= sorties; ++n) {
                for (int l = 1; l <= 12; ++l) {
                    Game g(n, l, d);
                    int ambushCount = 0;
                    for (const auto& s : g.sams) {
                        if (!s->ambush) continue;
                        ++ambushCount;
                        if (flatLength(s->pos - Airbase::center()) <= SAMSite::kLaunchRange) safe = false;
                        V3 q = s->pos - g.targetCenter;
                        if (dot(q, g.egressDir()) <= 2500.0f || std::fabs(q.x * g.egressDir().z - q.z * g.egressDir().x) >= 2400.0f) near = false;
                        if (s->awake || s->step(1.0f, g.jet, g.terrain)) quiet = false;
                    }
                    if (ambushCount != difficultyEgressSites(d, n) || static_cast<int>(g.sams.size()) - ambushCount != Stage::number(n).sams + difficultyExtraSites(d, n)) full = false;
                    if (flatLength(g.exitPoint() - Airbase::center()) <= 9000.0f) safe = false;
                    sectors.insert(g.exitDegrees() / 30);
                }
            }
        }
        check(full, "every layout gets its full set of sites on all difficulties");
        check(safe, "the way out and its sites stay clear of the base");
        check(near, "egress sites sit along the heading out");
        check(quiet, "egress sites are silent until the targets are gone");
        check(sectors.size() >= 8, "the heading out varies (" + std::to_string(sectors.size()) + " of 12 sectors)");

        Game g(1, 5); g.guns.clear();
        for (auto& s : g.structures) if (s.primary) s.hp = 0;
        for (auto& s : g.sams) if (!s->ambush) s->state = SAMSite::State::Dead;
        g.jet.pos = g.targetCenter - g.egressDir() * 9500.0f + V3{0, 1500, 0};
        g.step(1.0f / 120.0f);
        bool allAwake = true;
        for (const auto& s : g.sams) if (s->ambush && !s->awake) allAwake = false;
        check(allAwake && !g.outcome.has_value(), "destroying the last target wakes the egress sites; the wrong way out does not win");
        g.jet.pos = g.exitPoint() + g.egressDir() * 100.0f + V3{0, 1500, 0};
        g.step(1.0f / 120.0f);
        check(g.outcome == Outcome::Success, "reaching the exit wins");
    }

    std::cout << "\nTotal failures: " << failures << "\n";
    return failures == 0 ? 0 : 1;
}

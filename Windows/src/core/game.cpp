#include "game.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace dws {

namespace {
struct OutpostCtx {
    bool town;
    bool sea;
    int seed;
    MapKind map;
    float course;
};

bool outpostFits(const V2& p, void* raw) {
    const auto* ctx = static_cast<const OutpostCtx*>(raw);
    if (ctx->town) {
        for (const auto& d : Terrain::districts()) {
            if (distance(d, p) <= 1300.0f) return false;
        }
        return true;
    }
    if (!ctx->sea) return true;
    for (int k = 0; k < 64; ++k) {
        float a = static_cast<float>(k) * kPi / 8.0f;
        float rad = (ctx->course + 170.0f) * static_cast<float>(k / 16 + 1) / 4.0f;
        V2 q = p + V2{std::cos(a), std::sin(a)} * rad;
        if (Terrain::natural(q.x, q.y, ctx->seed, ctx->map) >= -6.0f) return false;
    }
    return true;
}

bool alwaysTrue(const V2&, void*) { return true; }
} // namespace

std::vector<V2> Game::placeSites(int n, const SAMZone& zone, int seed, MapKind map,
                                 const std::vector<V2>& avoiding, float startGap, float clear,
                                 bool (*fitsFn)(const V2&, void*), void* ctx, RNG& r) {
    std::vector<V2> out;
    out.reserve(std::max(0, n));
    float gap = startGap;
    while (static_cast<int>(out.size()) < n) {
        bool placed = false;
        for (int attempt = 0; attempt < 60; ++attempt) {
            float a = r.f(0.0f, 2.0f * kPi);
            float d = std::sqrt(r.f(zone.inner * zone.inner, zone.outer * zone.outer));
            V2 p{std::sin(a) * d, std::cos(a) * d};
            if (!zone.allows(p, Terrain::natural(p.x, p.y, seed, map))) continue;
            bool ok = true;
            for (const auto& q : out) {
                if (distance(q, p) <= gap) { ok = false; break; }
            }
            if (!ok) continue;
            float lim = std::min(clear, gap * 1.5f);
            for (const auto& q : avoiding) {
                if (distance(q, p) <= lim) { ok = false; break; }
            }
            if (!ok) continue;
            if (fitsFn && !fitsFn(p, ctx)) continue;
            out.push_back(p);
            placed = true;
            break;
        }
        if (!placed) gap *= 0.85f;
    }
    return out;
}

ExitPlan Game::placeExit(int n, float range, int seed, MapKind map,
                         const std::vector<V2>& avoiding, int layout, int id,
                         std::optional<int> sector) {
    RNG r(static_cast<int64_t>(id) * 6151 + 71 + static_cast<int64_t>(layout) * 15485863
          + static_cast<int64_t>(sector.value_or(0)) * 6700417);
    for (int i = 0; i < 8; ++i) (void)r.next();
    SAMZone zone = SAMZone::of(map);
    V2 base{0.0f, Airbase::kZ};
    float heading = 0.0f;
    for (int round = 0; round < 40; ++round) {
        heading = r.f(-2.0f * kPi / 3.0f, 2.0f * kPi / 3.0f);
        if (sector.has_value()) {
            heading = heading / 5.0f + static_cast<float>(*sector - 2) * 4.0f * kPi / 15.0f;
        }
        V2 dir{std::sin(heading), -std::cos(heading)};
        V2 across{-dir.y, dir.x};
        std::vector<V2> out;
        float ease = 1.0f - static_cast<float>(round) / 80.0f;
        for (int attempt = 0; attempt < 200 && static_cast<int>(out.size()) < n; ++attempt) {
            V2 p = dir * r.f(std::max(3200.0f, zone.inner), range * 1.02f) + across * r.f(-2300.0f, 2300.0f);
            float ground = Terrain::natural(p.x, p.y, seed, map);
            if (ground < zone.ground.lo || ground > zone.ground.hi + static_cast<float>(round) * 15.0f) continue;
            if (map == MapKind::River && std::fabs(p.x - Terrain::riverX(p.y)) <= 950.0f) continue;
            if (map == MapKind::City && length(p) <= 4300.0f) continue;
            if (distance(p, base) <= SAMSite::kLaunchRange + 200.0f) continue;
            bool ok = true;
            for (const auto& q : out) {
                if (distance(q, p) <= 1700.0f * ease) { ok = false; break; }
            }
            if (!ok) continue;
            for (const auto& q : avoiding) {
                if (distance(q, p) <= 1500.0f * ease) { ok = false; break; }
            }
            if (!ok) continue;
            out.push_back(p);
        }
        if (static_cast<int>(out.size()) == n) {
            return {heading, std::move(out)};
        }
    }
    return {heading, {}};
}

StrikePlacement Game::placeStrike(int n, int seed, MapKind map, const std::vector<V2>& avoiding,
                                  float heading, int layout, int id) {
    RNG r(static_cast<int64_t>(id) * 9973 + 131 + static_cast<int64_t>(layout) * 32452843);
    for (int i = 0; i < 8; ++i) (void)r.next();
    V2 base{0.0f, Airbase::kZ};
    V2 out{std::sin(heading), -std::cos(heading)};
    StrikePlacement fallback{{-6500.0f, -3500.0f}, {}};

    for (int round = 0; round < 400; ++round) {
        float ease = 1.0f - static_cast<float>(round) / 800.0f;
        float a = r.f(0.0f, 2.0f * kPi);
        float d = r.f(6000.0f, 8800.0f);
        V2 p{std::sin(a) * d, std::cos(a) * d};
        float h = Terrain::natural(p.x, p.y, seed, map);
        if (h <= 12.0f || h >= 330.0f + static_cast<float>(round)) continue;
        if (distance(p, base) <= SAMSite::kLaunchRange + 2900.0f) continue;
        if (dot(p / d, out) >= 0.8f) continue;
        bool ok = true;
        for (const auto& q : avoiding) {
            if (distance(q, p) <= 3000.0f * ease) { ok = false; break; }
        }
        if (!ok) continue;

        std::vector<V2> ring;
        for (int attempt = 0; attempt < 200 && static_cast<int>(ring.size()) < n; ++attempt) {
            float b = r.f(0.0f, 2.0f * kPi);
            float dist = r.f(1100.0f, 2800.0f);
            V2 q = p + V2{std::sin(b) * dist, std::cos(b) * dist};
            float g = Terrain::natural(q.x, q.y, seed, map);
            if (g <= 12.0f || g >= 420.0f + static_cast<float>(round)) continue;
            bool rok = true;
            for (const auto& o : ring) {
                if (distance(o, q) <= 1300.0f * ease) { rok = false; break; }
            }
            if (!rok) continue;
            for (const auto& o : avoiding) {
                if (distance(o, q) <= 1000.0f) { rok = false; break; }
            }
            if (!rok) continue;
            ring.push_back(q);
        }
        if (static_cast<int>(ring.size()) == n) return {p, std::move(ring)};
        if (ring.size() > fallback.sites.size()) fallback = {p, std::move(ring)};
    }
    return fallback;
}

Game::Game(int sortie_, int layout, Difficulty difficulty_, Airframe airframe_, bool survival_)
    : difficulty(difficulty_), survival(survival_), sortie(sortie_),
      stage(survival_ ? Stage::survival() : Stage::number(sortie_)), rng(1) {
    if (survival) {
        bombsLeft = 0;
        chaffLeft = 0;
        RNG r(static_cast<int64_t>(stage.id) * 7919 + 17 + static_cast<int64_t>(layout) * 104729);
        for (int i = 0; i < 8; ++i) (void)r.next();
        int ground = stage.id * 31 + 5;
        SAMZone zone = SAMZone::of(stage.map);
        auto spots = placeSites(Survival::kSites, zone, ground, stage.map, {}, 1700.0f, 0.0f, alwaysTrue, nullptr, r);
        auto nests = placeSites(Survival::kGuns, zone, ground, stage.map, spots, 1900.0f, 700.0f, alwaysTrue, nullptr, r);
        std::vector<FlatSpot> flats;
        for (const auto& p : spots) flats.push_back({p.x, p.y, 230.0f, 520.0f, std::nullopt, 340.0f});
        for (const auto& p : nests) flats.push_back({p.x, p.y, 200.0f, 420.0f, std::nullopt, 340.0f});
        terrain = Terrain(ground, stage.map, flats);
        targetCenter = {0.0f, terrain.surface(0.0f, 0.0f), 0.0f};
        for (size_t k = 0; k < spots.size(); ++k) {
            const auto& p = spots[k];
            auto site = std::make_shared<SAMSite>(
                V3{p.x, terrain.surface(p.x, p.y), p.y},
                r.f(0.0f, 6.0f),
                2.2f * difficultyLock(difficulty) * r.f(0.8f, 1.4f),
                static_cast<int>(k) >= Survival::kAwakeAtStart,
                false);
            site->spares = 999;
            site->cooldown = Survival::kCountdown + r.f(0.0f, 9.0f);
            sams.push_back(std::move(site));
        }
        for (const auto& p : nests) {
            guns.push_back(std::make_unique<CIWS>(V3{p.x, terrain.surface(p.x, p.y), p.y}, std::nullopt, r.f(0.0f, 2.5f)));
            gunOffset_.push_back({});
        }
        rng = r;
        jet.setKind(airframe_);
        jet.pos = {0.0f, targetCenter.y + 900.0f, 0.0f};
        prevJetPos = jet.pos;
        prevJetRot = jet.rot;
        say("NO BOMBS. NO CHAFF. STAY ALIVE", 4.0f);
        return;
    }

    chaffLeft = airframeChaff(airframe_, difficulty);
    bombsLeft = std::max(stage.targets, airframeBombs(airframe_, difficulty));

    RNG r(static_cast<int64_t>(stage.id) * 7919 + 17 + static_cast<int64_t>(layout) * 104729);
    for (int i = 0; i < 8; ++i) (void)r.next();
    int n = stage.sams + difficultyExtraSites(difficulty, sortie);
    int ground = stage.id * 31 + 5;
    auto spots = placeSites(n, SAMZone::of(stage.map), ground, stage.map, {}, 2000.0f, 0.0f, alwaysTrue, nullptr, r);

    bool sea = (stage.map == MapKind::Ocean);
    SAMZone outer = SAMZone::of(stage.map);
    outer.inner = 2700.0f;
    outer.outer = 6500.0f;
    bool town = (stage.map == MapKind::City);
    if (town) { outer.inner = 2200.0f; outer.outer = 3300.0f; }
    if (outer.riverBank.has_value()) outer.riverBank = RangeF{1000.0f, 3400.0f};
    if (sea) outer.ground = RangeF{-50.0f, -12.0f};

    constexpr float course = 780.0f;
    OutpostCtx octx{town, sea, ground, stage.map, course};
    auto outposts = placeSites(stage.targets - 1, outer, ground, stage.map, spots, 4200.0f, 1450.0f, outpostFits, &octx, r);

    for (const auto& p : outposts) {
        egressRange = std::max(egressRange, length(p) + 2500.0f);
    }

    std::vector<V2> avoidExit = spots;
    avoidExit.insert(avoidExit.end(), outposts.begin(), outposts.end());
    auto out = placeExit(difficultyEgressSites(difficulty, sortie), egressRange, ground, stage.map, avoidExit, layout, stage.id);
    egressHeading = out.heading;

    exits.push_back(out);
    if (sortie >= kFirstStrike) {
        std::vector<V2> avoidSides = avoidExit;
        avoidSides.insert(avoidSides.end(), out.sites.begin(), out.sites.end());
        for (int sec = 0; sec < 5; ++sec) {
            auto side = placeExit(difficultyEgressSites(difficulty, sortie), egressRange, ground, stage.map, avoidSides, layout, stage.id, sec);
            if (side.sites.size() == out.sites.size()) {
                exits.push_back(std::move(side));
            }
        }
    }

    std::optional<StrikePlacement> strikePl;
    if (sortie >= kFirstStrike) {
        std::vector<V2> avoidStrike;
        avoidStrike.push_back({0.0f, 0.0f});
        avoidStrike.insert(avoidStrike.end(), spots.begin(), spots.end());
        avoidStrike.insert(avoidStrike.end(), outposts.begin(), outposts.end());
        for (const auto& ex : exits) {
            avoidStrike.insert(avoidStrike.end(), ex.sites.begin(), ex.sites.end());
        }
        strikePl = placeStrike(guards(difficulty), ground, stage.map, avoidStrike, out.heading, layout, stage.id);
    }

    bool river = (stage.map == MapKind::River);
    std::vector<FlatSpot> flats;
    if (!sea) {
        flats.push_back({0.0f, 0.0f, river ? 480.0f : 600.0f, river ? 900.0f : 1500.0f, std::nullopt, 0.0f});
    }
    for (size_t k = 0; k < outposts.size(); ++k) {
        if (sea) continue;
        const auto& p = outposts[k];
        if (static_cast<int>(k) < stage.moving) {
            flats.push_back({p.x, p.y, 640.0f, 1100.0f, std::nullopt, 300.0f});
        } else {
            flats.push_back({p.x, p.y, 290.0f, 750.0f, std::nullopt, 240.0f});
        }
    }
    for (const auto& p : spots) flats.push_back({p.x, p.y, 290.0f, 750.0f, std::nullopt, 340.0f});
    for (const auto& ex : exits) {
        for (const auto& p : ex.sites) flats.push_back({p.x, p.y, 290.0f, 750.0f, std::nullopt, 340.0f});
    }
    if (strikePl) {
        for (const auto& p : strikePl->sites) flats.push_back({p.x, p.y, 290.0f, 750.0f, std::nullopt, 340.0f});
        flats.push_back({strikePl->at.x, strikePl->at.y, 420.0f, 1000.0f, std::nullopt, 340.0f});
    }
    flats.push_back({0.0f, Airbase::kZ, 1500.0f, 2600.0f, Airbase::kLevel, 340.0f});

    terrain = Terrain(ground, stage.map, flats);
    targetCenter = {0.0f, terrain.surface(0.0f, 0.0f), 0.0f};
    rng = r;

    float lockT = std::max(2.0f, 3.4f - static_cast<float>(sortie) * 0.12f) * difficultyLock(difficulty);
    float wait = stage.cooldown * difficultyCooldown(difficulty);
    for (const auto& p : spots) {
        auto site = std::make_shared<SAMSite>(V3{p.x, terrain.surface(p.x, p.y), p.y}, r.f(0.0f, 6.0f), lockT * r.f(0.8f, 1.5f), false, false);
        site->cooldown = r.f(0.0f, wait * 0.6f);
        sams.push_back(std::move(site));
    }
    for (size_t k = 0; k < out.sites.size(); ++k) {
        const auto& p = out.sites[k];
        auto site = std::make_shared<SAMSite>(V3{p.x, terrain.surface(p.x, p.y), p.y}, static_cast<float>(k), lockT * 1.2f, true, false);
        site->cooldown = 1.0f + static_cast<float>(k) * std::min(5.0f, wait / std::max(1.0f, static_cast<float>(out.sites.size())));
        sams.push_back(std::move(site));
    }

    V3 t = targetCenter;
    auto addStruct = [&](Structure::Kind k, float x, float z, const V3& half, bool primary) {
        V3 p = t + V3{x, 0.0f, z};
        structures.push_back({k, p, p, half, 100.0f, primary, std::nullopt, 0.0f, 0.0f});
    };
    if (stage.map == MapKind::Ocean) {
        addStruct(Structure::Kind::Ship, 0.0f, 0.0f, {15.0f, 15.0f, 88.0f}, true);
        addStruct(Structure::Kind::Ship, 560.0f, -260.0f, {15.0f, 15.0f, 88.0f}, false);
    } else {
        addStruct(Structure::Kind::Bunker, 0.0f, 0.0f, {34.0f, 15.0f, 24.0f}, true);
        if (town) {
            addStruct(Structure::Kind::Silo, 110.0f, -70.0f, {15.0f, 21.0f, 15.0f}, false);
            addStruct(Structure::Kind::Hangar, -130.0f, 70.0f, {26.0f, 13.0f, 36.0f}, false);
        } else {
            addStruct(Structure::Kind::Silo, 190.0f, -90.0f, {15.0f, 21.0f, 15.0f}, false);
            addStruct(Structure::Kind::Silo, 232.0f, -90.0f, {15.0f, 21.0f, 15.0f}, false);
            addStruct(Structure::Kind::Hangar, -200.0f, 60.0f, {26.0f, 13.0f, 36.0f}, false);
            addStruct(Structure::Kind::Hangar, -200.0f, -50.0f, {26.0f, 13.0f, 36.0f}, false);
            addStruct(Structure::Kind::Tower, 70.0f, 130.0f, {7.0f, 27.0f, 7.0f}, false);
        }
    }

    // Journeys: every moving target crosses miles of country, or open sea, to reach its outpost.
    std::vector<Pathfinder::KeepOut> keepOut;
    for (const auto& p : spots) keepOut.push_back({p, 280.0f});
    for (const auto& p : out.sites) keepOut.push_back({p, 280.0f});
    if (strikePl) {
        for (const auto& p : strikePl->sites) keepOut.push_back({p, 280.0f});
        keepOut.push_back({strikePl->at, 900.0f});
    }
    keepOut.push_back({{0.0f, 0.0f}, 1100.0f});
    if (sea) keepOut.push_back({{560.0f, -260.0f}, 900.0f});
    for (size_t k = static_cast<size_t>(stage.moving); k < outposts.size(); ++k) {
        keepOut.push_back({outposts[k], 1050.0f});
    }
    std::unique_ptr<Pathfinder> ways;
    if (stage.moving > 0) ways = std::make_unique<Pathfinder>(terrain, std::move(keepOut));

    std::vector<V2> staticOthers;
    staticOthers.push_back({0.0f, 0.0f});
    for (size_t k = static_cast<size_t>(stage.moving); k < outposts.size(); ++k) {
        staticOthers.push_back(outposts[k]);
    }
    std::vector<Route> planOthers;

    for (size_t k = 0; k < outposts.size(); ++k) {
        const auto& p = outposts[k];
        V3 at{p.x, terrain.surface(p.x, p.y), p.y};
        Structure::Kind kind = sea ? Structure::Kind::Ship
            : (k % 3 == 0 ? Structure::Kind::Silo : (k % 3 == 1 ? Structure::Kind::Hangar : Structure::Kind::Bunker));
        V3 half = (kind == Structure::Kind::Ship) ? V3{15.0f, 15.0f, 88.0f}
                : (kind == Structure::Kind::Silo) ? V3{15.0f, 21.0f, 15.0f}
                : (kind == Structure::Kind::Hangar) ? V3{26.0f, 13.0f, 36.0f}
                : V3{34.0f, 15.0f, 24.0f};
        if (static_cast<int>(k) >= stage.moving || !ways) {
            structures.push_back({kind, at, at, half, 100.0f, true, std::nullopt, 0.0f, 0.0f});
            continue;
        }
        float tripTime = 200.0f + 30.0f * static_cast<float>(stage.targets) + 75.0f * static_cast<float>(k);
        float stop = sea ? 170.0f : 80.0f;
        ways->flood(p);
        auto from = ways->starts(tripTime * 23.0f, tripTime * 28.0f, 9000.0f);
        std::shared_ptr<Lane> bestLane;
        float bestScore = -1.0f;
        for (int trial = 0; trial < 40; ++trial) {
            std::shared_ptr<Lane> lane = from.empty()
                ? std::make_shared<Lane>(std::vector<V2>{p + V2{600.0f, 0.0f}, p})
                : ways->lane(from[r.next() % from.size()], p);
            Route trip(lane, at, stop, tripTime);
            float apart = 5000.0f;
            for (float ts = 0.0f; ts <= tripTime + 1e-3f; ts += 20.0f) {
                auto w = trip.at(ts);
                V2 wp{w.x, w.z};
                for (const auto& o : staticOthers) apart = std::min(apart, distance(o, wp));
                for (const auto& po : planOthers) {
                    auto ow = po.at(ts);
                    apart = std::min(apart, distance(V2{ow.x, ow.z}, wp));
                }
            }
            float direct = distance(lane->points.front(), p) / std::max(lane->length, 1.0f);
            float sc = std::min(apart, 3500.0f) + 2500.0f * direct
                     - (apart < 1600.0f ? 4000.0f : 0.0f) - (direct < 0.6f ? 3000.0f : 0.0f) + 20000.0f;
            if (!bestLane || sc > bestScore) {
                bestLane = std::move(lane);
                bestScore = sc;
            }
        }
        Route road(bestLane, at, stop, tripTime * difficultyDeadline(difficulty));
        Route plan(bestLane, at, stop, tripTime);
        planOthers.push_back(plan);
        if (sea) {
            structures.push_back({Structure::Kind::Ship, at, at, half, 100.0f, true, road, 0.0f, 0.0f});
            structures.push_back({Structure::Kind::Tower, at, at, {7.0f, 27.0f, 7.0f}, 100.0f, false, std::nullopt, 0.0f, 0.0f});
        } else {
            structures.push_back({Structure::Kind::Hangar, at, at, {26.0f, 13.0f, 36.0f}, 100.0f, false, std::nullopt, 0.0f, 0.0f});
            for (float s : {0.0f, -1.0f, 1.0f}) {
                Route way = road;
                way.lag = s * 48.0f;
                bool lead = (s == 0.0f && (k % 2 == 0));
                structures.push_back({
                    lead ? Structure::Kind::Tank : Structure::Kind::Truck,
                    at, at,
                    lead ? V3{5.0f, 3.2f, 9.0f} : V3{4.0f, 3.6f, 9.0f},
                    100.0f,
                    s == 0.0f,
                    way,
                    0.0f, 0.0f
                });
            }
        }
    }

    moveTargets();

    V3 h1 = Airbase::center() + V3{210.0f, 0.0f, -160.0f};
    V3 h2 = Airbase::center() + V3{210.0f, 0.0f, -40.0f};
    V3 tw = Airbase::center() + V3{190.0f, 0.0f, 90.0f};
    structures.push_back({Structure::Kind::Hangar, h1, h1, {26.0f, 13.0f, 36.0f}, 100.0f, false, std::nullopt, 0.0f, 0.0f});
    structures.push_back({Structure::Kind::Hangar, h2, h2, {26.0f, 13.0f, 36.0f}, 100.0f, false, std::nullopt, 0.0f, 0.0f});
    structures.push_back({Structure::Kind::Tower,  tw, tw, {7.0f, 27.0f, 7.0f},   100.0f, false, std::nullopt, 0.0f, 0.0f});

    if (strikePl) {
        V3 at{strikePl->at.x, terrain.surface(strikePl->at.x, strikePl->at.y), strikePl->at.y};
        stronghold = static_cast<int>(structures.size());
        structures.push_back({Structure::Kind::Plant, at, at, {70.0f, 34.0f, 55.0f}, 100.0f, false, std::nullopt, 0.0f, 0.0f});
        for (size_t k = 0; k < strikePl->sites.size(); ++k) {
            const auto& p = strikePl->sites[k];
            auto site = std::make_shared<SAMSite>(V3{p.x, terrain.surface(p.x, p.y), p.y}, static_cast<float>(k), lockT * 1.1f, true, true);
            site->cooldown = 1.0f + static_cast<float>(k) * std::min(5.0f, wait / std::max(1.0f, static_cast<float>(strikePl->sites.size())));
            sams.push_back(std::move(site));
        }
    }

    // Close-in guns ring the targets; at sea they ride on the target ships.
    std::vector<int> ships;
    for (size_t i = 0; i < structures.size(); ++i) {
        if (structures[i].kind == Structure::Kind::Ship) ships.push_back(static_cast<int>(i));
    }
    int gc = gunCount(sortie);
    for (int k = 0; k < gc; ++k) {
        std::optional<V3> spot;
        std::optional<int> mount;
        if (!ships.empty()) {
            int i = ships[k % static_cast<int>(ships.size())];
            float end = k < static_cast<int>(ships.size()) ? -44.0f : 60.0f;
            if (k < static_cast<int>(ships.size()) * 2) {
                mount = i;
                spot = structures[i].pos + V3{0.0f, end < 0.0f ? 14.0f : 9.6f, end};
            }
        } else {
            for (int attempt = 0; attempt < 80 && !spot.has_value(); ++attempt) {
                float a = r.f(0.0f, 2.0f * kPi);
                float d = r.f(450.0f, 2000.0f);
                float x = std::sin(a) * d, z = std::cos(a) * d;
                float y = terrain.height(x, z);
                if (y <= 6.0f || std::fabs(terrain.height(x + 25.0f, z) - terrain.height(x - 25.0f, z)) >= 16.0f) continue;
                bool ok = true;
                for (const auto& g : guns) {
                    if (flatLength(g->pos - V3{x, 0.0f, z}) <= 500.0f) { ok = false; break; }
                }
                if (ok) spot = V3{x, terrain.surface(x, z), z};
            }
        }
        if (spot.has_value()) {
            guns.push_back(std::make_unique<CIWS>(*spot, mount, r.f(0.5f, 3.0f)));
            gunOffset_.push_back(mount.has_value() ? (*spot - structures[*mount].pos) : V3{});
        }
    }

    jet.setKind(airframe_);
    jet.pos = {0.0f, std::max({900.0f, terrain.surface(0.0f, 13500.0f) + 350.0f, terrain.surface(0.0f, 14500.0f) + 350.0f}), 14500.0f};
    prevJetPos = jet.pos;
    prevJetRot = jet.rot;
    int tl = targetsLeft();
    if (tl == 1) {
        say("DESTROY THE BUNKER", 5.0f);
    } else {
        char msg[128];
        if (stage.moving > 0) {
            std::snprintf(msg, sizeof(msg), "DESTROY %d TARGETS - STOP %d BEFORE %s",
                          tl, stage.moving, stage.moving == 1 ? "IT ARRIVES" : "THEY ARRIVE");
        } else {
            std::snprintf(msg, sizeof(msg), "DESTROY %d TARGETS", tl);
        }
        say(msg, 5.0f);
    }
    moveTargets();
    for (auto& s : structures) { s.prevPos = s.pos; s.prevYaw = s.yaw; }
}

bool Game::throughExit() const {
    V3 d = jet.pos - targetCenter;
    V3 ed = egressDir();
    float side = d.x * ed.z - d.z * ed.x;
    return (dot(V3{d.x, 0.0f, d.z}, ed) > egressRange && std::fabs(side) < 3000.0f)
        || flatLength(jet.pos - exitPoint()) < 1200.0f;
}

int Game::targetsLeft() const {
    int count = 0;
    for (const auto& s : structures) if (s.primary && s.alive()) ++count;
    return count;
}

std::vector<Missile*> Game::inbound() const {
    std::vector<Missile*> res;
    for (const auto& m : missiles) {
        if (m->guiding && !m->fooled()) res.push_back(m.get());
    }
    return res;
}

Missile* Game::closestMissile() const {
    Missile* best = nullptr;
    float bestD = std::numeric_limits<float>::infinity();
    for (const auto& m : missiles) {
        if (!m->guiding || m->fooled()) continue;
        float d = distance(m->pos, jet.pos);
        if (d < bestD) { bestD = d; best = m.get(); }
    }
    return best;
}

void Game::refit(Airframe k) {
    if (time != 0.0f && !attract) return;
    jet.setKind(k);
    bombsLeft = fullLoad();
    chaffLeft = chaffLoad();
}

const Bomb* Game::nukeInFlight() const {
    for (const auto& b : bombs) if (b.nuclear) return &b;
    return nullptr;
}

std::optional<StrikeCue> Game::strikeCue() const {
    if (!strikeOn() || bombsLeft <= 0 || !jet.alive) return std::nullopt;
    const Structure* s = strikeTarget();
    if (!s) return std::nullopt;
    V3 d = s->pos - jet.pos;
    float flat = flatLength(d);
    if (flat > airframeLockRange(jet.kind)) return StrikeCue::TooFar;
    if (flat < kMinRelease) return StrikeCue::TooClose;
    if (std::acos(clampf(dot(normalize(d), jet.fwd()), -1.0f, 1.0f)) > kLockCone) return StrikeCue::TurnIn;
    return seeker >= 1.0f ? StrikeCue::Ready : StrikeCue::Locking;
}

std::optional<float> Game::fuse() const {
    const Bomb* b = nukeInFlight();
    if (!b || !b->aim.has_value()) return std::nullopt;
    return std::max(0.0f, flatLength(*b->aim - b->pos) - 60.0f) / std::max(300.0f, (length(b->vel) + kMissileSpeed) * 0.5f);
}

void Game::skipToStrike() {
    if (!stronghold.has_value()) return;
    int k = *stronghold;
    for (size_t i = 0; i < structures.size(); ++i) {
        if (structures[i].primary || structures[i].route.has_value()) {
            structures[i].hp = 0.0f;
            log.structureLost[static_cast<int>(i)] = 0.0f;
        }
    }
    V3 p = structures[k].pos;
    std::vector<V3> others;
    for (const auto& s : sams) if (!s->ambush) others.push_back(s->pos);
    others.push_back(Airbase::center());
    auto startAt = [&](float a) -> V3 { return p + V3{std::sin(a), 0.0f, std::cos(a)} * 10500.0f; };
    auto roomAt = [&](float a) -> float {
        V3 st = startAt(a);
        float m = 24000.0f - flatLength(st);
        for (const auto& o : others) m = std::min(m, flatLength(o - st));
        return m;
    };
    float bestA = 0.0f, bestR = -1e9f;
    for (float a = 0.0f; a < 6.28f; a += 0.26f) {
        float rm = roomAt(a);
        if (rm > bestR) { bestR = rm; bestA = a; }
    }
    jet.pos = startAt(bestA);
    jet.rot = Quat::fromAngleAxis(bestA, {0.0f, 1.0f, 0.0f});
    jet.pos.y = 900.0f;
    for (float s = 0.0f; s < 4000.0f; s += 200.0f) {
        jet.pos.y = std::max(jet.pos.y, terrain.surface(jet.pos + jet.fwd() * s) + 450.0f);
    }
    jet.vel = jet.fwd() * 270.0f;
    prevJetPos = jet.pos;
    prevJetRot = jet.rot;
}

void Game::shockForTest(const V3& p) {
    shocks.emplace_back(p, time, true);
}

std::optional<StrikeInfo> Game::strike(float t) {
    constexpr float slot = 3.4f;
    int n = static_cast<int>(t / slot);
    if (t <= 1.0f) return std::nullopt;
    RNG r(n * 131 + 7);
    (void)r.next();
    (void)r.next();
    if (r.f() >= 0.85f) return std::nullopt;
    float start = static_cast<float>(n) * slot + r.f(0.1f, slot - 1.6f);
    if (t >= start) return StrikeInfo{start, n};
    return std::nullopt;
}

float Game::lightning(float t) {
    auto s = strike(t);
    if (!s) return 0.0f;
    float a = t - s->start;
    if (a < 0.12f) return 1.0f;
    if (a < 0.24f) return 0.15f;
    return std::max(0.0f, 1.0f - (a - 0.24f) / 0.95f);
}

Game::Placement Game::place(int i, float t) const {
    if (!structures[i].route.has_value()) return {structures[i].pos, 0.0f};
    auto w = structures[i].route->at(t);
    return {{w.x, terrain.surface(w.x, w.z), w.z}, w.yaw};
}

std::vector<MoverInfo> Game::movers() const {
    std::vector<MoverInfo> out;
    for (size_t i = 0; i < structures.size(); ++i) {
        const auto& s = structures[i];
        if (!s.primary || !s.alive() || !s.route.has_value()) continue;
        out.push_back({static_cast<int>(i), std::max(0.0f, s.route->deadline - time)});
    }
    std::sort(out.begin(), out.end(), [](const MoverInfo& a, const MoverInfo& b) { return a.left < b.left; });
    return out;
}

void Game::checkArrivals() {
    auto mv = movers();
    if (mv.empty()) return;
    const auto& m = mv.front();
    const char* name = structures[m.index].kind == Structure::Kind::Ship ? "SHIP" : "CONVOY";
    const float marks[2] = {60.0f, 30.0f};
    for (int k = 0; k < 2; ++k) {
        float s = marks[k];
        if (m.left <= s && m.left > s - 1.0f && warned_.insert(m.index * 2 + k).second) {
            char buf[64];
            std::snprintf(buf, sizeof(buf), "%s ARRIVES IN %d SECONDS", name, static_cast<int>(s));
            say(buf, 3.0f);
        }
    }
    bool bombHeadingThere = false;
    for (const auto& b : bombs) {
        if (b.target.has_value() && *b.target == m.index) { bombHeadingThere = true; break; }
    }
    if (m.left <= 0.0f && !bombHeadingThere) {
        outcome = Outcome::Escaped;
        log.note(time, std::string(name) + " ARRIVED");
        say(std::string(name) + " REACHED ITS DESTINATION", 4.0f);
    }
}

void Game::moveTargets() {
    for (size_t i = 0; i < structures.size(); ++i) {
        if (structures[i].route.has_value() && structures[i].alive()) {
            auto w = place(static_cast<int>(i), time);
            structures[i].pos = w.pos;
            structures[i].yaw = w.yaw;
        }
    }
    for (size_t k = 0; k < guns.size(); ++k) {
        if (guns[k]->mount.has_value()) {
            guns[k]->pos = structures[*guns[k]->mount].world(gunOffset_[k]);
        }
    }
}

void Game::say(const std::string& s, float t) {
    message = s;
    messageTime = t;
}

void Game::update(float dt) {
    dt = std::min(dt, 0.1f);
    if (attract) { updateAttract(dt); return; }
    acc_ += dt;
    constexpr float h = 1.0f / 120.0f;
    while (acc_ >= h) { step(h); acc_ -= h; }
    stepParticles(dt);
    messageTime -= dt;
    shake = std::max(0.0f, shake - dt * 1.6f);
    hitFlash = std::max(0.0f, hitFlash - dt * 2.0f);
    flash = std::max(0.0f, flash - dt * 0.45f);

    std::optional<DropSolution> fall;
    if (jet.alive && !jet.onGround && bombsLeft > 0 && !strikeOn()) fall = solveDrop();
    impactPoint = fall ? std::optional<V3>(fall->point) : std::nullopt;
    std::optional<LockResult> aim = fall ? lock(fall->point, fall->time) : std::nullopt;
    bombLock = aim ? std::optional<V3>(aim->point) : std::nullopt;
    bombBlocked = aim ? blocked(*aim) : false;

    smoulder(dt);
}

void Game::smoulder(float dt) {
    burn_ -= dt;
    if (burn_ <= 0.0f) {
        burn_ = 0.16f;
        for (const auto& s : structures) if (!s.alive()) smokeColumn(s.pos + V3{0.0f, s.half.y * 0.5f, 0.0f}, 14.0f);
        for (const auto& s : sams) if (!s->alive()) smokeColumn(s->pos, 8.0f);
        if (jet.alive && jet.hp < 60.0f) puff(jet.pos - jet.fwd() * 6.0f, {}, 1.6f, 2.0f, 5.0f, {0.2f, 0.2f, 0.2f, 0.7f});
    }
}

void Game::updateAttract(float dt) {
    time += dt;
    float a = time * 0.09f, r = 2300.0f;
    V3 p{std::sin(a) * r, 0.0f, std::cos(a) * r};
    jet.pos = {p.x, stage.map == MapKind::City ? targetCenter.y + 640.0f : std::max(targetCenter.y + 420.0f, terrain.surface(p) + 260.0f), p.z};
    Quat yaw = Quat::fromAngleAxis(a + kPi * 0.5f + kPi, {0.0f, 1.0f, 0.0f});
    jet.rot = yaw * Quat::fromAngleAxis(0.6f, {0.0f, 0.0f, 1.0f});
    prevJetPos = jet.pos;
    prevJetRot = jet.rot;
    jet.vel = jet.fwd() * 200.0f;
    jet.engine = 0.95f;
    stepParticles(dt);
}

void Game::step(float dt) {
    prevJetPos = jet.pos;
    prevJetRot = jet.rot;
    for (auto& s : structures) { s.prevPos = s.pos; s.prevYaw = s.yaw; }
    for (auto& m : missiles) { m->prevPos = m->pos; }
    for (auto& b : bombs) { b.prevPos = b.pos; }

    time += dt;
    log.record(time, jet);
    if (jet.alive && (jetPath.empty() || time - jetPath.back().t > 0.03f)) {
        jetPath.push_back({time, jet, bay});
        if (jetPath.size() > 2400) jetPath.erase(jetPath.begin(), jetPath.begin() + 1200);
    }
    moveTargets();
    if (jet.alive) {
        bool nearBase = !survival && flatLength(jet.pos - Airbase::center()) < 5500.0f;
        if (leaving_ && !jet.onGround && (jet.speed() > 150.0f || !nearBase || (agl() > 90.0f && jet.vel.y < -3.0f))) {
            leaving_ = false;
        }
        float slack = gearCalled_ ? 10.0f : 0.0f;
        bool wantGear = jet.onGround || jet.climbOut > 0.0f
            || (!leaving_ && nearBase && jet.speed() < 150.0f + slack && (agl() < 260.0f + slack * 4.0f || jet.speed() < 118.0f + slack));
        if (wantGear != gearCalled_) {
            gearCalled_ = wantGear;
            say(wantGear ? "GEAR DOWN" : "GEAR UP", 1.5f);
        }
        jet.gear = clampf(jet.gear + (wantGear ? dt : -dt) / 1.2f, 0.0f, 1.0f);
        bool wantFlaps = wantGear || (nearBase && jet.speed() < 135.0f);
        jet.flaps = clampf(jet.flaps + (wantFlaps ? dt : -dt) / 1.5f, 0.0f, 1.0f);
        if (!attract && !servicing && !survival) {
            jet.burn(dt);
            int level = jet.fuel <= 0.0f ? 3 : (jet.fuel < 0.1f ? 2 : (jet.fuel < kLowFuel ? 1 : 0));
            if (level > fuelCalls_) {
                static const char* kFuelMsgs[] = {
                    "", "LOW FUEL - LAND AT BASE", "FUEL CRITICAL - LAND NOW", "OUT OF FUEL - GLIDE TO BASE"
                };
                say(kFuelMsgs[level], 5.0f);
            }
            fuelCalls_ = level;
            if (level == 3) {
                input.throttle = std::min(input.throttle, 0.5f);
                jet.engine = std::min(jet.engine, 0.13f);
            }
        }
        if (jet.onGround) {
            groundRoll(dt);
        } else {
            jet.step(dt, input);
            if (jet.climbOut > 0.0f) {
                jet.climbOut -= dt;
                float t = 5.0f - jet.climbOut;
                float h = jet.pos.y - Airbase::kRestHeight;
                if (h > 40.0f || input.pitch < -0.4f) {
                    jet.climbOut = 0.0f;
                } else {
                    jet.vel.y = std::max(jet.vel.y, std::min(6.0f, 1.0f + t * 6.0f));
                    jet.pos.y = std::max(jet.pos.y, Airbase::kRestHeight + 0.05f);
                }
            }
            float h = jet.pos.y - Airbase::kRestHeight;
            if (jet.gear > 0.5f && h < 45.0f && jet.vel.y > -21.0f && Airbase::contains(jet.pos)) {
                float sink = -(2.5f + std::max(h, 0.0f) * 0.32f);
                if (jet.vel.y < sink) jet.vel.y += (sink - jet.vel.y) * std::min(1.0f, dt * 6.0f);
            }
            shake = std::max(shake, jet.stall * 0.4f);
            if (Airbase::contains(jet.pos) && jet.pos.y <= Airbase::kRestHeight) {
                touchdown();
            } else if (collides(jet.pos) || collides(jet.pos + jet.fwd() * 7.0f)
                       || collides(jet.pos + jet.right() * 4.5f) || collides(jet.pos - jet.right() * 4.5f)) {
                killJet(Outcome::Crashed);
            }
        }
    } else if (outcome != Outcome::Success) {
        endTimer += dt;
    }

    stepBay(dt);

    for (auto& s : sams) {
        bool wants = s->step(dt, jet, terrain);
        if (wants && !outcome.has_value()) {
            bool alreadyGuiding = false;
            for (const auto& m : missiles) {
                if (m->site == s.get() && m->guiding) { alreadyGuiding = true; break; }
            }
            bool survivalOk = !survival || (countdown() == 0.0f && static_cast<int>(inbound().size()) < Survival::inbound(wave, difficulty));
            if (!alreadyGuiding && survivalOk) launch(s.get());
        }
    }

    stepGuns(dt);

    for (auto& s : sams) {
        if (s->alive() && s->state != SAMSite::State::Search) {
            bool guidingNow = false;
            for (const auto& m : missiles) {
                if (m->site == s.get() && m->guiding && !m->homing) { guidingNow = true; break; }
            }
            s->state = guidingNow ? SAMSite::State::Guide : SAMSite::State::Track;
        }
    }

    chaffWait_ -= dt;
    for (auto& d : decoys) d->step(dt);
    decoys.erase(std::remove_if(decoys.begin(), decoys.end(), [](const auto& d) { return d->age > 5.0f; }), decoys.end());

    for (auto& m : missiles) stepMissile(*m, dt);

    for (auto& m : missiles) {
        if (m->track) {
            if (m->done) log.finish(m->track, time, m->pos, m->hit);
            else log.extend(m->track, time, m->pos);
        }
    }
    for (auto& m : missiles) if (m->done) m->trail->head.reset();
    missiles.erase(std::remove_if(missiles.begin(), missiles.end(), [](const auto& m) { return m->done; }), missiles.end());

    for (auto& tr : trails) {
        auto it = tr->points.begin();
        while (it != tr->points.end() && time - it->born > Trail::kLife) ++it;
        if (it != tr->points.begin()) tr->points.erase(tr->points.begin(), it);
    }
    trails.erase(std::remove_if(trails.begin(), trails.end(), [](const auto& tr) { return tr->points.empty(); }), trails.end());

    stepBombs(dt);
    stepShocks();
    stepSeeker(dt);
    checkMission(dt);
    stepSound();
}

void Game::stepBay(float dt) {
    if (!airframeHasBay(jet.kind)) return;
    if (!jet.alive || jet.onGround || outcome.has_value()) {
        bayQueue.clear();
        bayNuke = false;
        bayUntil = 0.0f;
    }
    bool want = !bayQueue.empty() || bayNuke || time < bayUntil;
    if (want && bay == 0.0f) {
        events.push_back({GameEvent::Kind::Serviced});
        say("BAY OPEN - VISIBLE TO RADAR", 1.6f);
    }
    bay = clampf(bay + (want ? dt : -dt) / kBayTravel, 0.0f, 1.0f);
    if (bay >= 1.0f) {
        if (bayNuke) {
            bayNuke = false;
            bayUntil = time + kBayHold;
            if (strikeOn()) fireNuke();
        }
        for (const auto& k : bayQueue) {
            if (bombsLeft > 0) {
                bayUntil = time + kBayHold;
                release(k);
            }
        }
        bayQueue.clear();
    }
    jet.signature = bay > 0.0f ? 1.0f : jet.stealth;
    if (bay <= 0.0f) {
        bayRoll = 0.0f;
        snaps.clear();
        return;
    }
    if (time >= bayRoll) {
        bayRoll = time + 2.0f;
        float chance = snapShot();
        for (const auto& s : sams) {
            if (s->alive() && s->awake && rng.f() < chance) {
                snaps.emplace_back(s, time + rng.f(0.5f, 1.7f));
            }
        }
    }
    for (auto& [s, t] : snaps) {
        if (time >= t && s->inReach && s->rounds > 0 && s->cooldown <= 0.0f) {
            bool guiding = false;
            for (const auto& m : missiles) {
                if (m->site == s.get() && m->guiding) { guiding = true; break; }
            }
            if (!guiding) {
                s->snap();
                launch(s.get());
            }
        }
    }
    snaps.erase(std::remove_if(snaps.begin(), snaps.end(), [&](const auto& x) { return time >= x.second; }), snaps.end());
}

void Game::stepSurvival(float dt) {
    if (!survival || outcome.has_value() || !jet.alive) return;
    int now = 1 + static_cast<int>(survived() / Survival::kWaveTime);
    if (now > wave) {
        wave = now;
        jet.stealth = std::min(1.0f, airframeSignature(jet.kind) + 0.11f * static_cast<float>(now - 1));
        if (now > 1) {
            std::vector<SAMSite*> asleep;
            for (const auto& s : sams) if (!s->awake) asleep.push_back(s.get());
            std::sort(asleep.begin(), asleep.end(), [&](const SAMSite* a, const SAMSite* b) {
                return flatLength(a->pos - jet.pos) < flatLength(b->pos - jet.pos);
            });
            if (asleep.size() > 2) asleep.resize(2);
            for (SAMSite* s : asleep) {
                s->awake = true;
                s->cooldown = rng.f(1.0f, 5.0f);
            }
            char buf[64];
            std::snprintf(buf, sizeof(buf), "WAVE %d", now);
            log.note(time, buf);
            say(std::string(buf) + " - " + (asleep.empty() ? "THEY RELOAD FASTER" : "MORE SAMS"), 2.5f);
        }
    }
    bool wide = flatLength(jet.pos) > Survival::kRadius;
    bool high = jet.pos.y > Survival::kCeiling;
    if (!wide && !high) { outside = 0.0f; return; }
    outside += dt;
    if (outside > Survival::kGrace) {
        outcome = Outcome::LeftArea;
        log.note(time, "LEFT THE AREA");
        return;
    }
    int left = static_cast<int>(std::ceil(Survival::kGrace - outside));
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%s - %d", wide ? "TURN BACK" : "TOO HIGH - DIVE", left);
    say(buf, 0.2f);
}

void Game::stepSeeker(float dt) {
    auto cue = strikeCue();
    if (cue == StrikeCue::Locking) {
        seeker = std::min(1.0f, seeker + dt / kLockTime);
    } else if (cue == StrikeCue::Ready) {
        // hold lock
    } else {
        seeker = std::max(0.0f, seeker - dt * 1.5f);
    }
}

std::optional<std::string> Game::landingFault() const {
    if (jet.speed() > 150.0f) return "TOO FAST";
    if (jet.vel.y < -20.0f) return "SINKING TOO FAST";
    if (std::fabs(jet.bankAngle()) > 0.4f) return "LEVEL THE WINGS";
    float pa = jet.pitchAngle();
    if (pa < -0.22f || pa > 0.42f) return "NOSE LEVEL";
    return std::nullopt;
}

bool Game::needsBase() const {
    if (survival) return false;
    bool hasNukeShock = false;
    for (const auto& s : shocks) if (s.nuclear) { hasNukeShock = true; break; }
    return (bombsLeft == 0 && !egress() && nukeInFlight() == nullptr && !hasNukeShock)
        || jet.hp < 60.0f || jet.fuel < kLowFuel;
}

std::optional<ApproachAdvice> Game::approachAdvice() const {
    V3 d = Airbase::center() - jet.pos;
    float dist = flatLength(d);
    bool inboundBase = dist < 1500.0f || (d.x * jet.vel.x + d.z * jet.vel.z) > 0.7f * dist * flatLength(jet.vel);
    if (survival || !jet.alive || jet.onGround || leaving_ || dist >= 7500.0f || agl() >= 900.0f
        || !inboundBase || !(needsBase() || jet.speed() < 150.0f)) {
        return std::nullopt;
    }
    float slope = std::max(0.0f, std::fabs(jet.pos.z - Airbase::kZ) - Airbase::kHalfLength + 400.0f) * 0.052f;
    float h = jet.pos.y - Airbase::kRestHeight;
    float off = h - slope;
    float room = 15.0f + slope * 0.25f;
    std::string sp = jet.speed() > 130.0f ? "SLOW TO 240 KT" : (jet.speed() < 80.0f ? "ADD POWER" : "SPEED OK");
    std::string ht = dist < 1500.0f
        ? (h > 90.0f ? "TOO HIGH" : "HOLD IT LEVEL")
        : (off > room ? "TOO HIGH" : (off < -room ? "TOO LOW" : "HEIGHT OK"));
    bool good = (sp == "SPEED OK") && (ht.rfind("TOO", 0) != 0);
    return ApproachAdvice{sp, ht, good};
}

std::optional<ILS> Game::ils() const {
    float dir = landingDirection();
    float out = (Airbase::kZ - dir * (Airbase::kHalfLength - 400.0f) - jet.pos.z) * dir;
    if (!showGuides() || out <= 0.0f || jet.vel.z * dir <= 0.0f) return std::nullopt;
    float side = jet.pos.x * dir;
    float below = Airbase::kRestHeight + out * 0.052f - jet.pos.y;
    return ILS{
        clampf(side / std::max(60.0f, (out + 2000.0f) * 0.07f), -1.0f, 1.0f),
        clampf(below / std::max(18.0f, out * 0.025f), -1.0f, 1.0f)
    };
}

bool Game::showGuides() const {
    if (survival || !jet.alive || jet.onGround || leaving_ || outcome.has_value()) return false;
    V3 d = Airbase::center() - jet.pos;
    float dist = flatLength(d);
    if (dist >= 11000.0f) return false;
    bool toward = dist < 1500.0f || (d.x * jet.vel.x + d.z * jet.vel.z) > 0.5f * dist * flatLength(jet.vel);
    return toward && (needsBase() || jet.gear > 0.0f || bombsLeft < fullLoad() || jet.hp < 100.0f || jet.fuel < 0.6f);
}

void Game::touchdown() {
    if (jet.vel.y > 0.0f) return;
    if (auto fault = landingFault()) {
        say("BAD LANDING - " + *fault, 4.0f);
        killJet(Outcome::Crashed);
        return;
    }
    softest = std::min(softest, -jet.vel.y);
    landings += 1;
    log.note(time, "LANDED");
    jet.onGround = true;
    jet.pos.y = Airbase::kRestHeight;
    jet.vel.y = 0.0f;
    shake = std::max(shake, 0.5f);
    events.push_back({GameEvent::Kind::Touchdown});
    say("TOUCHDOWN - POWER TO BRK", 3.0f);
    for (float s : {-1.5f, 1.5f}) {
        puff(jet.pos + jet.right() * s - V3{0.0f, 1.6f, 0.0f}, jet.vel * 0.3f, 1.2f, 1.2f, 4.0f, {0.8f, 0.8f, 0.8f, 0.6f});
    }
}

void Game::groundRoll(float dt) {
    jet.roll(dt, input);
    jet.pos.y = Airbase::kRestHeight;
    float v = flatLength(jet.vel);
    if (v > 78.0f && input.pitch > 0.2f && jet.pitchAngle() > 0.035f) {
        jet.onGround = false;
        servicing = false;
        log.note(time, "TAKEOFF");
        jet.climbOut = 5.0f;
        leaving_ = true;
        jet.vel.y = 1.0f;
        jet.pos.y += 0.05f;
        return;
    }
    if (!Airbase::contains(jet.pos)) {
        jet.pos.x = clampf(jet.pos.x, -Airbase::kHalfWidth + 1.0f, Airbase::kHalfWidth - 1.0f);
        jet.pos.z = clampf(jet.pos.z, Airbase::kZ - Airbase::kHalfLength + 1.0f, Airbase::kZ + Airbase::kHalfLength - 1.0f);
        jet.vel = {};
    }
    int fLoad = fullLoad();
    int cLoad = chaffLoad();
    bool done = bombsLeft >= fLoad && chaffLeft == cLoad && jet.hp >= 100.0f && jet.fuel >= 1.0f;
    if (v < 4.0f && (bombsLeft < fLoad || chaffLeft < cLoad || jet.hp < 100.0f || jet.fuel < 0.9f)) {
        if (!servicing) messageTime = 0.0f;
        servicing = true;
    }
    if (!servicing) return;
    jet.vel = {};
    jet.pos.x += (0.0f - jet.pos.x) * std::min(1.0f, dt * 1.2f);
    float goal = jet.pos.z > Airbase::kZ ? 0.0f : kPi;
    float d = goal - jet.heading();
    d = std::atan2(std::sin(d), std::cos(d));
    jet.rot = (Quat::fromAngleAxis(-clampf(d, -1.2f * dt, 1.2f * dt), {0.0f, 1.0f, 0.0f}) * jet.rot).normalized();
    jet.hp = std::min(100.0f, jet.hp + 22.0f * dt);
    jet.fuel = std::min(1.0f, jet.fuel + dt / 5.0f);
    service_ += dt;
    if (service_ > 0.45f && (bombsLeft < fLoad || chaffLeft < cLoad)) {
        service_ = 0.0f;
        events.push_back({GameEvent::Kind::BombAway});
        if (chaffLeft < cLoad) chaffLeft += 1;
        if (bombsLeft < fLoad) bombsLeft += 1;
    }
    if (done && std::fabs(d) < 0.03f) {
        servicing = false;
        toldEmpty_ = false;
        events.push_back({GameEvent::Kind::Serviced});
        say("READY - FULL POWER, PULL UP AT 160 KT", 5.0f);
    }
}

void Game::launch(SAMSite* s) {
    float range = distance(s->pos, jet.pos);
    V3 aim = Missile::intercept(s->antenna(), jet.pos, jet.vel, clampf(range / 11.0f, 420.0f, 640.0f));
    auto m = std::make_shared<Missile>(s, aim);
    m->track = log.begin(FlightLog::Track::Kind::Missile, time, m->pos);
    m->path.push_back({time, m->pos, m->vel});
    m->fired = {s->radarYaw, s->elevation, s->rounds};
    trails.push_back(m->trail);
    missiles.push_back(std::move(m));
    s->rounds -= 1;
    s->cooldown = stage.cooldown * difficultyCooldown(difficulty) * rng.f(0.75f, 1.3f) * (survival ? Survival::pace(wave) : 1.0f);
    if (s->rounds == 0) s->reload = survival ? 12.0f * Survival::pace(wave) : 30.0f;
    launchSmoke(*s);
    events.push_back({GameEvent::Kind::Launch});
}

void Game::launchSmoke(const SAMSite& s) {
    for (int i = 0; i < 14; ++i) {
        puff(s.pos + V3{0.0f, 3.0f, 0.0f}, {rng.f(-16.0f, 16.0f), rng.f(0.0f, 7.0f), rng.f(-16.0f, 16.0f)},
             2.6f, 5.0f, 9.0f, {0.8f, 0.78f, 0.72f, 0.75f});
    }
}

void Game::stepMissile(Missile& m, float dt) {
    bool wasGuiding = m.guiding;
    V3 old = m.pos;
    float miss = m.step(dt, jet);
    if (m.path.empty() || time - m.path.back().t > 0.03f) {
        m.path.push_back({time, m.pos, m.vel});
    }
    Trail::Point tail{old - normalize(m.vel) * 4.0f, time, m.burning() ? 1.0f : 0.6f};
    m.trail->head = tail;
    if (m.trail->points.empty() || distance(m.trail->points.back().pos, tail.pos) > 22.0f) {
        m.trail->points.push_back(tail);
    }
    bool opening = dot(jet.pos - m.pos, jet.vel - m.vel) > 0.0f;
    if (jet.alive && m.age > 0.8f && (miss < 5.0f || (miss < Missile::kFuzeRadius && opening))) {
        m.done = true;
        m.hit = true;
        m.path.push_back({time, m.pos, m.vel});
        explode(m.pos, 12.0f, 0.8f);
        bool flying = jet.alive;
        if (outcome != Outcome::Success) {
            damageJet(miss < 6.0f ? 48.0f : lerpf(42.0f, 15.0f, (miss - 6.0f) / (Missile::kFuzeRadius - 6.0f)));
            if (flying && !jet.alive) {
                for (const auto& sp : missiles) if (sp.get() == &m) { killer = sp; break; }
            }
        }
        return;
    }
    if (m.fooled() && m.decoy && (distance(m.decoy->pos, m.pos) < 14.0f || m.decoy->age > 5.0f)) {
        m.done = true;
        explode(m.pos, 10.0f, 0.4f);
        return;
    }
    if (m.guiding && !m.fooled() && opening && m.age > 1.5f) {
        m.guiding = false;
    }
    if (wasGuiding && !m.guiding && !m.fooled() && jet.alive && !outcome.has_value()) {
        evaded += 1;
        events.push_back({GameEvent::Kind::Evaded});
        say("MISSILE DEFEATED", 1.4f);
    }
    if (survival && wasGuiding && m.guiding && !m.fooled() && jet.alive && !outcome.has_value() && m.pos.y < terrain.surface(m.pos)) {
        evaded += 1;
        events.push_back({GameEvent::Kind::Evaded});
        say("MISSILE HIT THE MOUNTAIN", 1.4f);
    }
    if (m.pos.y < terrain.surface(m.pos)) {
        m.done = true;
        explode(m.pos, 10.0f, 0.35f);
    } else if (m.age > 28.0f || m.lostFor > 3.5f || (!m.burning() && m.speed() < 190.0f)) {
        m.done = true;
        explode(m.pos, 7.0f, 0.2f);
    }
}

float Game::timeToImpact(const Missile& m, const Aircraft& j) {
    V3 d = j.pos - m.pos;
    float l = std::max(length(d), 1.0f);
    float closing = dot(m.vel - j.vel, d / l);
    return closing > 20.0f ? l / closing : 99.0f;
}

void Game::releaseChaff() {
    if (!jet.alive || attract || jet.onGround || outcome.has_value() || chaffWait_ > 0.0f || chaffLeft <= 0) return;
    chaffLeft -= 1;
    chaffWait_ = 0.6f;
    auto d = std::make_shared<Decoy>(jet.pos - jet.fwd() * 9.0f, jet.vel * 0.45f);
    decoys.push_back(d);
    events.push_back({GameEvent::Kind::Chaff});
    log.note(time, "CHAFF");
    log.blasts.push_back({time, d->pos, 5.0f});
    for (int i = 0; i < 26; ++i) {
        V3 v = jet.vel * rng.f(0.2f, 0.5f) + V3{rng.f(-22.0f, 22.0f), rng.f(-18.0f, 18.0f), rng.f(-22.0f, 22.0f)};
        float l = rng.f(1.2f, 2.6f);
        particles.push_back({d->pos, v, l, l, 0.7f, 0.0f, {0.9f, 0.95f, 1.0f, 1.0f}, Particle::Look::Spark});
    }
    for (int i = 0; i < 4; ++i) {
        puff(d->pos, d->vel + V3{rng.f(-8.0f, 8.0f), rng.f(-6.0f, 6.0f), rng.f(-8.0f, 8.0f)},
             2.4f, 3.0f, 4.0f, {0.85f, 0.88f, 0.92f, 0.5f});
    }
    int fooled = 0;
    bool early = false, late = false;
    for (Missile* m : inbound()) {
        float t = timeToImpact(*m, jet);
        float beam = std::fabs(dot(jet.vel, normalize(jet.pos - m->pos))) < 80.0f ? 1.2f : 0.0f;
        if (t < kChaffMin) {
            late = true;
        } else if (t <= kChaffMax + beam) {
            m->decoy = d;
            m->distracted = 0.0f;
            fooled += 1;
        } else {
            early = true;
            if (t < 9.0f) { m->decoy = d; m->distracted = 0.7f; }
        }
    }
    if (fooled > 0) {
        evaded += fooled;
        events.push_back({GameEvent::Kind::Evaded});
        if (fooled == 1) say("CHAFF - MISSILE DECOYED", 1.8f);
        else say("CHAFF - " + std::to_string(fooled) + " MISSILES DECOYED", 1.8f);
    } else if (late) {
        say("CHAFF TOO LATE", 1.5f);
    } else if (early) {
        say("CHAFF TOO EARLY", 1.5f);
    }
}

void Game::stepGuns(float dt) {
    if (!outcome.has_value() && countdown() == 0.0f) {
        for (auto& g : guns) {
            if (auto r = g->step(dt, jet, terrain, kGunRange, rng)) {
                rounds.push_back(*r);
                log.shots.push_back({time, r->pos, r->vel, r->orange});
            }
        }
    }
    aaTalk_ -= dt;
    for (auto& r : rounds) {
        V3 rel = r.pos - jet.pos;
        V3 v = (r.vel - jet.vel) * dt;
        float u = clampf(-dot(rel, v) / std::max(dot(v, v), 1e-4f), 0.0f, 1.0f);
        if (jet.alive && length(rel + v * u) < 5.5f) {
            r.age = 99.0f;
            graze(CIWS::kDamage);
        }
        r.vel.y -= kGravity * dt;
        r.pos += r.vel * dt;
        r.age += dt;
        if (r.age > 1.0f && r.pos.y < terrain.surface(r.pos)) r.age = 99.0f;
    }
    rounds.erase(std::remove_if(rounds.begin(), rounds.end(), [](const Round& r) { return r.age > CIWS::kRoundLife; }), rounds.end());
}

void Game::graze(float d) {
    if (!jet.alive || outcome == Outcome::Success) return;
    d *= airframeFrailty(jet.kind);
    float taken = std::min(d, jet.hp);
    damageTaken += taken;
    aaDamage += taken;
    jet.hp -= d;
    shake = std::max(shake, 0.3f);
    hitFlash = std::max(hitFlash, 0.09f);
    if (jet.hp <= 0.0f) {
        killJet(Outcome::ShotDown);
    } else if (aaTalk_ <= 0.0f) {
        aaTalk_ = 2.5f;
        events.push_back({GameEvent::Kind::Hit});
        log.note(time, "HIT BY CIWS");
        char buf[64];
        std::snprintf(buf, sizeof(buf), "GUN HITS - DAMAGE %d%%", static_cast<int>(std::ceil(100.0f - jet.hp)));
        say(buf, 2.0f);
    }
}

void Game::dropBomb() {
    if (survival || !jet.alive || attract || jet.onGround || outcome.has_value()) return;
    if (bombsLeft <= 0) { events.push_back({GameEvent::Kind::NoBombs}); return; }
    if (auto cue = strikeCue()) {
        switch (*cue) {
            case StrikeCue::TooFar:   say("NO LOCK - GET CLOSER", 2.0f); break;
            case StrikeCue::TurnIn:   say("NO LOCK - POINT AT THE TARGET", 2.0f); break;
            case StrikeCue::Locking:  say("WAIT FOR LOCK", 1.2f); break;
            case StrikeCue::TooClose: say("TOO CLOSE - TURN AWAY AND COME BACK", 2.0f); break;
            case StrikeCue::Ready:
                if (airframeHasBay(jet.kind)) bayNuke = true;
                else fireNuke();
                break;
        }
        return;
    }
    auto fall = solveDrop();
    std::optional<LockResult> k = fall ? lock(fall->point, fall->time) : std::nullopt;
    if (!airframeHasBay(jet.kind)) {
        release(k);
    } else if (static_cast<int>(bayQueue.size()) < bombsLeft) {
        bayQueue.push_back(k);
    }
}

void Game::fireNuke() {
    bombsLeft -= 1;
    bombsDropped += 1;
    auto trail = std::make_shared<Trail>();
    auto track = log.begin(FlightLog::Track::Kind::Bomb, time, jet.pos);
    seeker = 0.0f;
    track->lit = time + 0.45f;
    V3 bp = jet.pos - jet.up() * 2.0f;
    bombs.push_back({bp, bp, jet.vel - jet.up() * 6.0f, 0.0f, structures[*stronghold].pos, std::nullopt, true, trail, track});
    events.push_back({GameEvent::Kind::BombAway});
    events.push_back({GameEvent::Kind::Explosion, 0.7f, 0.8f, 300.0f});
    log.note(time, "NUCLEAR MISSILE AWAY");
    say("MISSILE AWAY - TURN AND RUN", 3.0f);
}

void Game::release(const std::optional<LockResult>& k) {
    bombsLeft -= 1;
    V3 bp = jet.pos - jet.up() * 2.0f;
    bombs.push_back({
        bp, bp,
        jet.vel - jet.up() * 3.0f,
        0.0f,
        k ? std::optional<V3>(k->point) : std::nullopt,
        k ? k->structure : std::nullopt,
        false,
        nullptr,
        log.begin(FlightLog::Track::Kind::Bomb, time, jet.pos)
    });
    bombsDropped += 1;
    events.push_back({GameEvent::Kind::BombAway});
}

void Game::bombStep(V3& p, V3& v, float dt) {
    v += (V3{0.0f, -kGravity, 0.0f} - v * (length(v) * 1.6e-5f)) * dt;
    p += v * dt;
}

std::optional<V3> Game::predictImpact() const {
    auto s = solveDrop();
    return s ? std::optional<V3>(s->point) : std::nullopt;
}

std::optional<DropSolution> Game::solveDrop() const {
    float bd = bayDelay();
    V3 p = jet.pos - jet.up() * 2.0f + jet.vel * bd;
    V3 v = jet.vel - jet.up() * 3.0f;
    for (int k = 0; k < 700; ++k) {
        bombStep(p, v, 0.05f);
        float s = terrain.surface(p);
        if (p.y <= s) {
            p.y = s;
            return DropSolution{p, static_cast<float>(k + 1) * 0.05f + bd};
        }
    }
    return std::nullopt;
}

float Game::lockRadius(float fall) {
    return clampf(0.5f * kBombSteer * fall * fall * 0.6f, 45.0f, 320.0f);
}

std::optional<LockResult> Game::lock(const V3& impact, float fall) const {
    float r = lockRadius(fall);
    int bestIdx = -1;
    float bestDist = std::numeric_limits<float>::infinity();
    for (size_t i = 0; i < structures.size(); ++i) {
        if (!structures[i].primary || !structures[i].alive()) continue;
        float d = std::min(flatLength(place(static_cast<int>(i), time + fall).pos - impact),
                           flatLength(structures[i].pos - impact));
        if (d < r && d < bestDist) { bestDist = d; bestIdx = static_cast<int>(i); }
    }
    if (bestIdx >= 0) {
        return LockResult{structures[bestIdx].pos + V3{0.0f, structures[bestIdx].half.y, 0.0f}, bestIdx};
    }
    std::optional<V3> nearestSam;
    float bestSamD = std::numeric_limits<float>::infinity();
    for (const auto& s : sams) {
        if (!s->alive() || !s->awake) continue;
        float d = flatLength(s->pos - impact);
        if (d < r && d < bestSamD) { bestSamD = d; nearestSam = s->pos; }
    }
    if (nearestSam) return LockResult{*nearestSam, std::nullopt};
    std::optional<V3> nearestGun;
    float bestGunD = std::numeric_limits<float>::infinity();
    for (const auto& g : guns) {
        if (g->dead) continue;
        float d = flatLength(g->pos - impact);
        if (d < r && d < bestGunD) { bestGunD = d; nearestGun = g->pos; }
    }
    if (nearestGun) return LockResult{*nearestGun, std::nullopt};
    return std::nullopt;
}

std::optional<V3> Game::lockTarget(const V3& impact, float fall) const {
    auto k = lock(impact, fall);
    return k ? std::optional<V3>(k->point) : std::nullopt;
}

bool Game::blocked(const LockResult& k) const {
    if (stage.map == MapKind::Ocean) return false;
    float bd = bayDelay();
    V3 bp = jet.pos - jet.up() * 2.0f + jet.vel * bd;
    Bomb b{bp, bp, jet.vel - jet.up() * 3.0f, 0.0f, k.point, k.structure, false, nullptr, nullptr};
    float t = bd;
    while (t < 40.0f) {
        guide(b, 0.05f, time + t);
        bombStep(b.pos, b.vel, 0.05f);
        b.age += 0.05f;
        t += 0.05f;
        if (b.pos.y <= terrain.surface(b.pos) || (!k.structure.has_value() && b.pos.y < k.point.y - 5.0f)) {
            V3 goal = k.structure.has_value() ? place(*k.structure, time + t).pos : k.point;
            return flatLength(b.pos - goal) > 45.0f;
        }
    }
    return true;
}

void Game::guide(Bomb& b, float dt, float now) const {
    if (!b.aim.has_value() || b.age <= 0.4f) return;
    V3 aim = *b.aim;
    auto fall = [&](float y) -> float {
        return (b.vel.y + std::sqrt(b.vel.y * b.vel.y + 2.0f * kGravity * std::max(b.pos.y - y, 0.0f))) / kGravity;
    };
    float t = fall(aim.y);
    if (b.target.has_value()) {
        int i = *b.target;
        if (structures[i].route.has_value() && structures[i].alive()) {
            V3 top{0.0f, structures[i].half.y, 0.0f};
            for (int iter = 0; iter < 2; ++iter) {
                aim = place(i, now + t).pos + top;
                t = fall(aim.y);
            }
            b.aim = structures[i].pos + top;
        }
    }
    if (b.pos.y - aim.y <= 1.0f) return;
    V3 a{(aim.x - b.pos.x) / std::max(t, 0.15f) - b.vel.x, 0.0f, (aim.z - b.pos.z) / std::max(t, 0.15f) - b.vel.z};
    a *= 2.5f;
    float l = length(a);
    if (l > kBombSteer) a *= (kBombSteer / l);
    b.vel += a * dt;
}

void Game::flyNuke(Bomb& b, float dt) const {
    if (!b.aim.has_value() || b.age <= 0.45f) {
        bombStep(b.pos, b.vel, dt);
        return;
    }
    V3 aim = *b.aim;
    V3 d = aim - b.pos;
    float flat = std::max(flatLength(d), 1.0f);
    V3 way{d.x / flat, 0.0f, d.z / flat};
    float burstY = aim.y + kBurstHeight;
    float speed = std::min(kMissileSpeed, length(b.vel) + 190.0f * dt);
    float height = burstY + std::max(0.0f, flat - 400.0f) * 0.12f;
    if (flat > 1100.0f) {
        for (int k = 0; k <= 8; ++k) {
            height = std::max(height, terrain.surface(b.pos + way * (static_cast<float>(k) * 220.0f)) + 150.0f);
        }
    }
    height = std::max(height, b.pos.y - (b.pos.y - burstY) * speed / 0.9f / std::max(flat - 300.0f, speed));
    if (b.age < 2.2f) height = std::max(height, b.pos.y + 4.0f);
    V3 want = way * speed;
    want.y = clampf((height - b.pos.y) * 0.9f, -240.0f, 220.0f);
    want = normalize(want) * speed;
    b.vel = normalize(b.vel + (want - b.vel) * std::min(1.0f, dt * 3.0f)) * speed;
    b.pos += b.vel * dt;
}

void Game::stepBombs(float dt) {
    std::vector<Bomb> live;
    live.reserve(bombs.size());
    for (auto& b : bombs) {
        if (b.nuclear) {
            flyNuke(b, dt);
            b.age += dt;
            if (b.trail && b.age > 0.45f) {
                Trail::Point tail{b.pos - normalize(b.vel) * 5.0f, time, 1.0f};
                b.trail->head = tail;
                if (b.trail->points.empty()) trails.push_back(b.trail);
                if (b.trail->points.empty() || distance(b.trail->points.back().pos, tail.pos) > 22.0f) {
                    b.trail->points.push_back(tail);
                }
            }
            if (b.track) log.extend(b.track, time, b.pos);
            bool over = b.aim.has_value() && flatLength(*b.aim - b.pos) < 60.0f;
            if (over || collides(b.pos)) {
                if (b.track) log.finish(b.track, time, b.pos);
                if (b.trail) b.trail->head.reset();
                nuke(b.pos);
            } else {
                live.push_back(std::move(b));
            }
            continue;
        }
        guide(b, dt, time);
        bombStep(b.pos, b.vel, dt);
        b.age += dt;
        if (b.track) log.extend(b.track, time, b.pos);
        if (collides(b.pos)) {
            if (b.track) log.finish(b.track, time, b.pos);
            detonate({b.pos.x, std::max(b.pos.y, terrain.surface(b.pos)), b.pos.z});
        } else {
            live.push_back(std::move(b));
        }
    }
    bombs = std::move(live);
}

void Game::nuke(const V3& p) {
    flash = 1.0f;
    shake = 1.0f;
    log.note(time, "NUCLEAR DETONATION");
    log.blasts.push_back({time, p, 900.0f});
    shocks.emplace_back(V3{p.x, terrain.surface(p), p.z}, time, true);
    if (distance(p, jet.pos) < 1600.0f) {
        damageJet(400.0f, false);
    }
}

void Game::stepShocks() {
    for (auto& s : shocks) {
        if (!s.nuclear) continue;
        float r = s.radius(time);
        float reach = std::min(r, kSafeRadius);

        bool anySwept = false;
        for (auto& m : missiles) {
            float d = distance(m->pos, s.pos);
            if (time - s.born < s.life() && !m->done && d <= r && d > r - 60.0f) {
                if (m->guiding && jet.alive && !outcome.has_value()) {
                    say("MISSILE DESTROYED BY THE BLAST", 1.6f);
                }
                m->done = true;
                m->trail->head.reset();
                explode(m->pos, 14.0f, 0.5f);
                if (m->track) log.finish(m->track, time, m->pos);
                anySwept = true;
            }
        }
        if (anySwept) {
            missiles.erase(std::remove_if(missiles.begin(), missiles.end(), [](const auto& m) { return m->done; }), missiles.end());
        }

        for (size_t i = 0; i < structures.size(); ++i) {
            if (structures[i].alive() && flatLength(structures[i].pos - s.pos) < reach
                && flatLength(structures[i].pos - Airbase::center()) > 3000.0f) {
                structures[i].hp = 0.0f;
                log.structureLost[static_cast<int>(i)] = time;
                if (structures[i].primary) {
                    log.note(time, "TARGET DESTROYED");
                    events.push_back({GameEvent::Kind::TargetDown});
                    say("TARGET DESTROYED", 4.0f);
                }
            }
        }
        for (size_t i = 0; i < sams.size(); ++i) {
            auto& x = sams[i];
            if (x->alive() && flatLength(x->pos - s.pos) < reach) {
                x->state = SAMSite::State::Dead;
                samsKilled += 1;
                log.siteLost[static_cast<int>(i)] = time;
                explode(x->pos + V3{0.0f, 4.0f, 0.0f}, 40.0f, 0.7f);
            }
        }
        for (size_t i = 0; i < guns.size(); ++i) {
            auto& g = guns[i];
            if (!g->dead && flatLength(g->pos - s.pos) < reach) {
                g->dead = true;
                gunsKilled += 1;
                log.gunLost[static_cast<int>(i)] = time;
            }
        }
        float d = distance(s.pos, jet.pos);
        if (!s.reachedJet && r >= d) {
            s.reachedJet = true;
            events.push_back({
                GameEvent::Kind::Explosion,
                clampf(3.4f - d / 6000.0f, 1.0f, 2.8f),
                0.34f * Acoustics::doppler(s.pos, V3{}, jet.pos, jet.vel),
                d / 4.0f
            });
            shake = std::max(shake, clampf(1.6f - d / 9000.0f, 0.4f, 1.0f));
            float shove = lerpf(0.5f, 0.17f, clampf((d - 2500.0f) / 7000.0f, 0.0f, 1.0f))
                        * clampf((16000.0f - d) / 5000.0f, 0.0f, 1.0f);
            float side = rng.f() < 0.5f ? -1.0f : 1.0f;
            if (!jet.onGround) {
                jet.jolt = {
                    shove * (agl() < 600.0f ? 0.45f : rng.f(-0.4f, 0.5f)),
                    shove * side * rng.f(0.85f, 1.15f),
                    shove * side * rng.f(1.2f, 1.8f)
                };
            }
            if (d < kSafeRadius) {
                s.hit = true;
                damageJet(d < 2400.0f ? 300.0f : lerpf(95.0f, 8.0f, (d - 2000.0f) / (kSafeRadius - 2000.0f)), false);
            } else if (jet.alive) {
                say("CLEAR OF THE BLAST", 2.0f);
            }
        }
    }
    shocks.erase(std::remove_if(shocks.begin(), shocks.end(), [&](const Shock& s) {
        return !s.nuclear && time - s.born > s.life();
    }), shocks.end());
}

void Game::detonate(const V3& p) {
    explode(p, 52.0f, 1.0f);
    shocks.emplace_back(V3{p.x, terrain.surface(p.x, p.z), p.z}, time, false);
    for (size_t i = 0; i < structures.size(); ++i) {
        if (!structures[i].alive() || structures[i].kind == Structure::Kind::Plant) continue;
        const auto& s = structures[i];
        V3 d = vmax(vabs(s.local(p)) - s.half, V3{});
        float r = flatLength(d);
        if (r < kBombBlast) {
            structures[i].hp -= r < 32.0f ? 100.0f : lerpf(85.0f, 25.0f, (r - 32.0f) / (kBombBlast - 32.0f));
        }
        if (!structures[i].alive()) {
            log.structureLost[static_cast<int>(i)] = time;
            if (s.primary) log.note(time, "TARGET DESTROYED");
            explode(s.pos + V3{0.0f, s.half.y, 0.0f}, 60.0f, 1.0f);
            if (s.primary) {
                events.push_back({GameEvent::Kind::TargetDown});
                say("TARGET DESTROYED", 4.0f);
            }
        } else if (r < kBombBlast && s.primary) {
            say("TARGET DAMAGED", 2.0f);
        }
    }
    for (size_t i = 0; i < sams.size(); ++i) {
        auto& s = sams[i];
        if (s->alive() && flatLength(p - s->pos) < 120.0f) {
            s->state = SAMSite::State::Dead;
            samsKilled += 1;
            log.siteLost[static_cast<int>(i)] = time;
            log.note(time, "SAM SITE DESTROYED");
            explode(s->pos + V3{0.0f, 4.0f, 0.0f}, 40.0f, 1.0f);
            say("SAM SITE DESTROYED", 3.0f);
        }
    }
    for (size_t i = 0; i < guns.size(); ++i) {
        auto& g = guns[i];
        if (g->dead) continue;
        bool mountDead = g->mount.has_value() && !structures[*g->mount].alive();
        if (distance(p, g->pos) >= 110.0f && !mountDead) continue;
        g->dead = true;
        gunsKilled += 1;
        log.gunLost[static_cast<int>(i)] = time;
        if (!g->mount.has_value()) {
            explode(g->pos + V3{0.0f, 2.0f, 0.0f}, 22.0f, 0.8f);
            say("CIWS DESTROYED", 2.0f);
        }
    }
    float d = distance(p, jet.pos);
    if (d < 170.0f) damageJet(lerpf(90.0f, 12.0f, d / 170.0f));
    shake = std::max(shake, clampf(1.0f - d / 1500.0f, 0.0f, 0.7f));
}

bool Game::collides(const V3& p) const {
    if (p.y <= terrain.surface(p)) return true;
    for (const auto& s : structures) {
        if (!s.alive() || p.y >= s.pos.y + s.half.y * 2.0f
            || std::fabs(p.x - s.pos.x) >= 100.0f || std::fabs(p.z - s.pos.z) >= 100.0f) continue;
        V3 d = s.local(p);
        if (std::fabs(d.x) < s.half.x && std::fabs(d.z) < s.half.z) return true;
    }
    return false;
}

void Game::damageJet(float d, bool armour) {
    if (!jet.alive) return;
    d *= difficultyDamage(difficulty) * (armour ? airframeFrailty(jet.kind) : 1.0f);
    damageTaken += std::min(d, jet.hp);
    log.note(time, "HIT");
    jet.hp -= d;
    shake = 1.0f;
    hitFlash = 1.0f;
    events.push_back({GameEvent::Kind::Hit});
    if (jet.hp <= 0.0f) {
        killJet(Outcome::ShotDown);
    } else {
        char buf[96];
        std::snprintf(buf, sizeof(buf), "HIT - DAMAGE %d%%%s",
                      static_cast<int>(100.0f - jet.hp),
                      (jet.hp < 60.0f && !survival) ? " - BASE CAN REPAIR" : "");
        say(buf, 3.0f);
    }
}

void Game::killJet(Outcome why) {
    jet.alive = false;
    jet.hp = 0.0f;
    shake = 1.0f;
    hitFlash = 1.0f;
    explode(jet.pos, 26.0f, 1.0f);
    for (int i = 0; i < 16; ++i) {
        particles.push_back({
            jet.pos,
            jet.vel * 0.3f + V3{rng.f(-50.0f, 50.0f), rng.f(5.0f, 60.0f), rng.f(-50.0f, 50.0f)},
            2.5f, 2.5f, 1.6f, 0.0f, {1.0f, 0.7f, 0.3f, 1.0f}, Particle::Look::Spark
        });
    }
    if (!outcome.has_value()) outcome = why;
    log.note(time, why == Outcome::ShotDown ? "SHOT DOWN" : "CRASHED");
    events.push_back({GameEvent::Kind::Crash});
}

void Game::checkMission(float dt) {
    if (survival) { stepSurvival(dt); return; }
    float away = flatLength(jet.pos - targetCenter);
    float fromBase = flatLength(jet.pos - Airbase::center());
    if (outcome == Outcome::Success || (outcome == Outcome::Escaped && jet.alive)) { endTimer += dt; return; }
    if (outcome.has_value() || !jet.alive) return;
    checkArrivals();
    if (outcome.has_value()) return;

    if (egress() && !revealed && stronghold.has_value()) {
        int k = *stronghold;
        revealed = true;
        updatedAt = time;
        updateBearing = jet.pos - structures[k].pos;
        structures[k].primary = true;
        bombsSpared = bombsLeft;
        bombsLeft = 1;
        toldEmpty_ = false;
        for (auto& s : sams) if (s->shield && s->alive()) s->awake = true;
        log.note(time, "MISSION UPDATE");
        messageTime = 0.0f;
    }
    if (egress() && !exitCalled_) {
        exitCalled_ = true;
        chooseExit();
        for (auto& s : sams) if (s->ambush && s->alive()) s->awake = true;
        log.note(time, "EGRESS");
        char buf[64];
        std::snprintf(buf, sizeof(buf), "TARGETS DOWN - EGRESS HEADING %03d", exitDegrees());
        say(buf, 5.0f);
    }
    bool recentNuke = false;
    for (const auto& s : shocks) if (s.nuclear && time - s.born < 12.0f) { recentNuke = true; break; }
    if (egress() && throughExit()) {
        outcome = Outcome::Success;
        events.push_back({GameEvent::Kind::Won});
        say("MISSION COMPLETE", 4.0f);
        log.note(time, "MISSION COMPLETE");
    } else if (!egress() && bombsLeft == 0 && bombs.empty() && !toldEmpty_ && !recentNuke) {
        toldEmpty_ = true;
        say("OUT OF BOMBS - LAND AT BASE TO REARM", 5.0f);
    } else if (away > 23000.0f && fromBase > 12000.0f) {
        outcome = Outcome::LeftArea;
        endGame();
    } else if (away > 18000.0f && fromBase > 9000.0f && messageTime <= 0.0f) {
        say("LEAVING MISSION AREA - TURN BACK", 1.5f);
    }
}

void Game::chooseExit() {
    if (!stronghold.has_value() || exits.size() <= 1) return;
    V3 p = structures[*stronghold].pos;
    auto angleFn = [](const V3& a, const V3& b) -> float {
        V3 na = normalize(V3{a.x, 0.0f, a.z});
        V3 nb = normalize(V3{b.x, 0.0f, b.z});
        return std::acos(clampf(dot(na, nb), -1.0f, 1.0f));
    };
    auto worth = [&](float h) -> float {
        egressHeading = h;
        V3 ed = egressDir();
        V3 ep = exitPoint();
        float best = std::numeric_limits<float>::infinity();
        std::vector<V3> runs;
        if (updateBearing.has_value() && flatLength(*updateBearing) > 1.0f) runs.push_back(*updateBearing);
        V3 curRun = jet.pos - p;
        if (flatLength(curRun) > 1.0f) runs.push_back(curRun);
        for (const auto& r : runs) {
            best = std::min(best, angleFn(r, ed));
            best = std::min(best, angleFn(r, ep - p));
        }
        best = std::min(best, angleFn(curRun, ep - jet.pos));
        best = std::min(best, flatLength(ep - jet.pos) / 7000.0f);
        return std::isfinite(best) ? best : 0.0f;
    };
    size_t bestIdx = 0;
    float bestW = -1e9f;
    for (size_t i = 0; i < exits.size(); ++i) {
        float w = worth(exits[i].heading);
        if (w > bestW) { bestW = w; bestIdx = i; }
    }
    const auto& best = exits[bestIdx];
    egressHeading = best.heading;

    V2 from{jet.pos.x, jet.pos.z};
    V3 ep = exitPoint();
    V2 to{ep.x, ep.z};
    V2 way = to - from;
    float waySq = std::max(dot(way, way), 1.0f);
    auto offFn = [&](const V2& q) -> float {
        float u = clampf(dot(q - from, way) / waySq, 0.0f, 1.0f);
        return distance(q, from + way * u);
    };
    auto safeFn = [&](const V2& q) -> bool {
        return distance(q, V2{p.x, p.z}) > kSafeRadius + 100.0f;
    };

    std::vector<V2> places;
    for (const auto& q : best.sites) if (safeFn(q)) places.push_back(q);

    std::vector<V2> cands;
    for (const auto& ex : exits) {
        for (const auto& q : ex.sites) {
            if (safeFn(q) && offFn(q) < 6000.0f) cands.push_back(q);
        }
    }
    std::sort(cands.begin(), cands.end(), [&](const V2& a, const V2& b) { return offFn(a) < offFn(b); });
    for (const auto& q : cands) {
        if (places.size() >= best.sites.size()) break;
        bool ok = true;
        for (const auto& o : places) if (distance(o, q) <= 1200.0f) { ok = false; break; }
        if (ok) places.push_back(q);
    }
    for (const auto& q : best.sites) {
        if (places.size() >= best.sites.size()) break;
        if (!safeFn(q)) places.push_back(q);
    }

    std::vector<size_t> waiting;
    for (size_t i = 0; i < sams.size(); ++i) {
        if (sams[i]->ambush && !sams[i]->shield) waiting.push_back(i);
    }
    size_t count = std::min(waiting.size(), places.size());
    for (size_t k = 0; k < count; ++k) {
        size_t i = waiting[k];
        if (!sams[i]->alive()) continue;
        const auto& q = places[k];
        auto site = std::make_shared<SAMSite>(V3{q.x, terrain.surface(q.x, q.y), q.y}, static_cast<float>(i), sams[i]->lockTime, true, false);
        site->cooldown = sams[i]->cooldown;
        sams[i] = std::move(site);
    }
}

int Game::exitDegrees() const {
    return (static_cast<int>(std::lround(egressHeading * 180.0f / kPi)) % 360 + 360) % 360;
}

void Game::endGame() { endTimer = 2.0f; }

bool Game::finished() const {
    if (!outcome.has_value()) return false;
    return *outcome == Outcome::LeftArea || endTimer > (killer == nullptr ? 3.0f : 1.6f);
}

int Game::score() const {
    if (survival) return Survival::score(survived(), evaded, difficulty);
    int killed = 0;
    for (const auto& s : structures) if (s.primary && !s.alive()) ++killed;
    int s = killed * 1000 + evaded * 150 + samsKilled * 400 + gunsKilled * 200;
    if (outcome == Outcome::Success) {
        s += 1000 + std::min(8, bombsLeft + bombsSpared) * 100 + static_cast<int>(jet.hp) * 5
           + std::max(0, static_cast<int>(parTime() - time)) * 5;
    }
    return static_cast<int>(static_cast<float>(s) * difficultyScoreFactor(difficulty));
}

bool Game::groundWarning(float horizon) const {
    if (!jet.alive || jet.onGround) return false;
    if (jet.gear > 0.5f && jet.vel.y > -20.0f && std::fabs(jet.bankAngle()) < 0.3f) {
        for (int s = 0; s <= 5; ++s) {
            if (Airbase::contains(jet.pos + jet.vel * static_cast<float>(s))) return false;
        }
    }
    for (float t = 0.25f; t < horizon; t += 0.25f) {
        V3 p = jet.pos + jet.vel * t;
        if (p.y < terrain.surface(p) + 8.0f) return true;
    }
    return false;
}

int Game::rating() const {
    if (outcome != Outcome::Success) return 0;
    float slow = std::min(35.0f, std::max(0.0f, time - parTime()) / 4.0f);
    float bonus = std::min(12.0f, static_cast<float>(evaded)) + std::min(18.0f, static_cast<float>(samsKilled) * 6.0f);
    return static_cast<int>(clampf(92.0f - damageTaken * 0.3f - slow + bonus + difficultyRatingBonus(difficulty), 0.0f, 100.0f));
}

Medal Game::medal() const {
    if (outcome != Outcome::Success) return Medal::None;
    int r = rating();
    return r >= 90 ? Medal::Gold : (r >= 60 ? Medal::Silver : Medal::Bronze);
}

std::vector<Trophy> Game::trophies() const {
    std::vector<Trophy> t;
    if (softest < 1.5f) t.push_back(Trophy::Butter);
    if (outcome != Outcome::Success) return t;
    if (damageTaken == 0.0f) t.push_back(Trophy::Untouched);
    if (evaded >= 12) t.push_back(Trophy::Dancer);
    bool anyPrimarySamAlive = false;
    for (const auto& s : sams) if (s->alive() && !s->ambush) { anyPrimarySamAlive = true; break; }
    if (!sams.empty() && !anyPrimarySamAlive) t.push_back(Trophy::Weasel);
    if (stage.targets >= 2 && bombsDropped <= targetCount()) t.push_back(Trophy::Bullseye);
    if (time < parTime() * 0.6f) t.push_back(Trophy::Quick);
    if (sortie >= 9 && landings == 0) t.push_back(Trophy::LongHaul);
    return t;
}

void Game::puff(const V3& p, const V3& v, float life, float size, float grow, const V4& c) {
    if (particles.size() >= 1600) return;
    particles.push_back({p, v, life, life, size, grow, c, Particle::Look::Smoke});
}

void Game::smokeColumn(const V3& p, float s) {
    puff(p, {rng.f(1.0f, 7.0f), rng.f(18.0f, 28.0f), rng.f(-3.0f, 3.0f)}, 7.0f, s, s * 0.7f, {0.13f, 0.12f, 0.12f, 0.75f});
    particles.push_back({
        p + V3{rng.f(-s, s), 0.0f, rng.f(-s, s)},
        {0.0f, 14.0f, 0.0f}, 0.7f, 0.7f, s, -s * 0.6f, {1.0f, 0.55f, 0.2f, 1.0f}, Particle::Look::Fire
    });
}

void Game::explode(const V3& p, float s, float sound) {
    log.blasts.push_back({time, p, s});
    burst(p, s);
    waves.push_back({p, time, sound, 8000.0f, false});
}

void Game::burst(const V3& p, float s) {
    for (int i = 0; i < 12; ++i) {
        V3 v = V3{rng.f(-1.0f, 1.0f), rng.f(-0.2f, 1.2f), rng.f(-1.0f, 1.0f)} * s;
        float l = rng.f(0.5f, 1.1f);
        particles.push_back({p + v * 0.15f, v, l, l, s * 0.6f, s * 0.7f, {1.0f, rng.f(0.5f, 0.85f), 0.25f, 1.0f}, Particle::Look::Fire});
    }
    for (int i = 0; i < 8; ++i) {
        puff(p, V3{rng.f(-0.6f, 0.6f), rng.f(0.1f, 0.9f), rng.f(-0.6f, 0.6f)} * s, rng.f(2.0f, 4.0f), s * 0.5f, s * 0.35f, {0.2f, 0.18f, 0.17f, 0.8f});
    }
    for (int i = 0; i < 10; ++i) {
        particles.push_back({
            p, V3{rng.f(-1.0f, 1.0f), rng.f(0.4f, 2.0f), rng.f(-1.0f, 1.0f)} * (s * 1.6f),
            1.6f, 1.6f, std::max(0.8f, s * 0.05f), 0.0f, {1.0f, 0.8f, 0.4f, 1.0f}, Particle::Look::Spark
        });
    }
}

void Game::stepSound() {
    if (stage.sky == Sky::Storm) {
        if (auto s = strike(time); s && (!bolt.has_value() || bolt->id != s->id)) {
            RNG k(s->id * 977 + 3);
            for (int i = 0; i < 4; ++i) (void)k.next();
            float a = jet.heading() + k.f(-1.0f, 1.0f);
            float d = k.f(1500.0f, 6500.0f);
            V3 top{jet.pos.x + std::sin(a) * d, std::max(2600.0f, jet.pos.y + 900.0f), jet.pos.z - std::cos(a) * d};
            bolt = BoltInfo{s->id, top};
            waves.push_back({{top.x, std::min(top.y, jet.pos.y), top.z}, time, 1.0f, 10000.0f, true});
        }
    }
    waves.erase(std::remove_if(waves.begin(), waves.end(), [&](const SoundWave& w) {
        float d = distance(w.pos, jet.pos);
        float front = (time - w.born) * Acoustics::kSpeed;
        if (front >= d) {
            float v = w.loud * Acoustics::loudness(d, w.thunder ? 4000.0f : 2000.0f, w.reach);
            float pitch = Acoustics::doppler(w.pos, V3{}, jet.pos, jet.vel);
            if (v > 0.01f) {
                events.push_back({w.thunder ? GameEvent::Kind::Thunder : GameEvent::Kind::Explosion, v, pitch, d});
            }
            return true;
        }
        return front > w.reach;
    }), waves.end());
}

void Game::stepParticles(float dt) {
    for (auto& p : particles) {
        p.life -= dt;
        p.pos += p.vel * dt;
        p.size = std::max(0.1f, p.size + p.grow * dt);
        if (p.look == Particle::Look::Spark) p.vel.y -= kGravity * 2.0f * dt;
        else p.vel *= 1.0f - std::min(1.0f, dt * 0.9f);
    }
    particles.erase(std::remove_if(particles.begin(), particles.end(), [](const Particle& p) { return p.life <= 0.0f; }), particles.end());
}

} // namespace dws

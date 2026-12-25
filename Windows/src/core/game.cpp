#include "game.hpp"
#include <algorithm>
#include <cstdio>

namespace dws {

bool Game::throughExit() const {
    V3 d = jet.pos - targetCenter;
    V3 dir = egressDir();
    float side = d.x * dir.z - d.z * dir.x;
    return (dot({d.x, 0.0f, d.z}, dir) > egressRange && std::fabs(side) < 3000.0f)
        || flatLength(jet.pos - exitPoint()) < 1200.0f;
}

int Game::targetsLeft() const {
    int c = 0;
    for (const auto& s : structures) if (s.primary && s.alive()) ++c;
    return c;
}

std::vector<Missile*> Game::inbound() const {
    std::vector<Missile*> out;
    for (const auto& m : missiles) {
        if (m->guiding && !m->fooled()) out.push_back(m.get());
    }
    return out;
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

std::vector<V2> Game::placeSites(int n, const SAMZone& zone, int seed, MapKind map,
                                 const std::vector<V2>& avoiding, float gapStart, float clear,
                                 const std::function<bool(const V2&)>& fits, RNG& r) {
    std::vector<V2> out;
    float gap = gapStart;
    while (static_cast<int>(out.size()) < n) {
        bool placed = false;
        for (int attempt = 0; attempt < 60; ++attempt) {
            float a = r.f(0.0f, 2.0f * kPi);
            float d = std::sqrt(r.f(zone.inner * zone.inner, zone.outer * zone.outer));
            V2 p{std::sin(a) * d, std::cos(a) * d};
            if (!zone.allows(p, Terrain::natural(p.x, p.y, seed, map))) continue;
            bool ok = true;
            for (const auto& o : out) {
                if (distance(o, p) <= gap) { ok = false; break; }
            }
            if (!ok) continue;
            float avLim = std::min(clear, gap * 1.5f);
            for (const auto& av : avoiding) {
                if (distance(av, p) <= avLim) { ok = false; break; }
            }
            if (!ok) continue;
            if (fits && !fits(p)) continue;
            out.push_back(p);
            placed = true;
            break;
        }
        if (!placed) gap *= 0.85f;
    }
    return out;
}

Game::ExitPlacement Game::placeExit(int n, float range, int seed, MapKind map,
                                    const std::vector<V2>& avoiding, int layout, int id) {
    RNG r(static_cast<int64_t>(id) * 6151 + 71 + static_cast<int64_t>(layout) * 15485863);
    for (int k = 0; k < 8; ++k) (void)r.next();
    SAMZone zone = SAMZone::of(map);
    V2 base{0.0f, Airbase::kZ};
    float heading = 0.0f;
    for (int round = 0; round < 40; ++round) {
        heading = r.f(-2.0f * kPi / 3.0f, 2.0f * kPi / 3.0f);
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
            for (const auto& o : out) {
                if (distance(o, p) <= 1700.0f * ease) { ok = false; break; }
            }
            if (!ok) continue;
            for (const auto& av : avoiding) {
                float minAv = (map == MapKind::Ocean) ? 1600.0f : (1500.0f * ease);
                if (distance(av, p) <= minAv) { ok = false; break; }
            }
            if (!ok) continue;
            out.push_back(p);
        }
        if (static_cast<int>(out.size()) == n) return {heading, std::move(out)};
    }
    return {heading, {}};
}

Game::Game(int sortie_, int layout, Difficulty difficulty_)
    : difficulty(difficulty_), sortie(sortie_), stage(Stage::number(sortie_)), rng(1) {
    RNG r(static_cast<int64_t>(stage.id) * 7919 + 17 + static_cast<int64_t>(layout) * 104729);
    for (int k = 0; k < 8; ++k) (void)r.next();

    int n = stage.sams + difficultyExtraSites(difficulty, sortie);
    int ground = stage.id * 31 + 5;
    std::vector<V2> spots = placeSites(n, SAMZone::of(stage.map), ground, stage.map, {}, 2000.0f, 0.0f, nullptr, r);

    bool sea = (stage.map == MapKind::Ocean);
    SAMZone outer = SAMZone::of(stage.map);
    outer.inner = 2700.0f;
    outer.outer = 6500.0f;
    bool town = (stage.map == MapKind::City);
    if (town) { outer.inner = 2200.0f; outer.outer = 3300.0f; }
    if (outer.riverBank.has_value()) { outer.riverBank = RangeF{1000.0f, 3400.0f}; }
    if (sea) { outer.ground = {-50.0f, -12.0f}; }
    constexpr float course = 700.0f;

    auto outposts = placeSites(stage.targets - 1, outer, ground, stage.map, spots, 4200.0f, sea ? 1600.0f : 1450.0f, [&](const V2& p) {
        if (town) {
            for (const auto& d : Terrain::districts()) {
                if (distance(d, p) <= 1300.0f) return false;
            }
            return true;
        }
        if (!sea) return true;
        for (int k = 0; k < 16; ++k) {
            float a = static_cast<float>(k) * kPi / 8.0f;
            V2 dir{std::cos(a), std::sin(a)};
            for (float rad : {course * 0.82f, course * 1.0f, course * 1.18f + 130.0f}) {
                V2 q = p + dir * rad;
                if (Terrain::natural(q.x, q.y, ground, stage.map) >= -6.0f) return false;
            }
        }
        return true;
    }, r);

    for (const auto& p : outposts) {
        egressRange = std::max(egressRange, length(p) + 2500.0f);
    }

    std::vector<V2> avoid = spots;
    avoid.insert(avoid.end(), outposts.begin(), outposts.end());
    auto out = placeExit(difficultyEgressSites(difficulty, sortie), egressRange, ground, stage.map, avoid, layout, stage.id);
    egressHeading = out.heading;

    bool river = (stage.map == MapKind::River);
    std::vector<FlatSpot> flats;
    if (stage.map != MapKind::Ocean) {
        flats.push_back({0.0f, 0.0f, river ? 480.0f : 600.0f, river ? 900.0f : 1500.0f, std::nullopt, 0.0f});
    }
    if (!sea) {
        for (size_t idx = 0; idx < outposts.size(); ++idx) {
            const auto& p = outposts[idx];
            if (static_cast<int>(idx) < stage.moving) {
                flats.push_back({p.x, p.y, 640.0f, 1100.0f, std::nullopt, 300.0f});
            } else {
                flats.push_back({p.x, p.y, 290.0f, 750.0f, std::nullopt, 240.0f});
            }
        }
    }
    for (const auto& p : spots) {
        flats.push_back({p.x, p.y, 290.0f, 750.0f, std::nullopt, 340.0f});
    }
    for (const auto& p : out.sites) {
        flats.push_back({p.x, p.y, 290.0f, 750.0f, std::nullopt, 340.0f});
    }
    flats.push_back({0.0f, Airbase::kZ, 1500.0f, 2600.0f, Airbase::kLevel, 340.0f});

    terrain = Terrain(ground, stage.map, flats);
    targetCenter = {0.0f, terrain.surface(0.0f, 0.0f), 0.0f};
    rng = r;

    float lockT = std::max(2.0f, 3.4f - static_cast<float>(sortie) * 0.12f) * difficultyLock(difficulty);
    float wait = stage.cooldown * difficultyCooldown(difficulty);
    for (const auto& p : spots) {
        auto site = std::make_unique<SAMSite>(V3{p.x, terrain.surface(p.x, p.y), p.y}, rng.f(0.0f, 6.0f), lockT * rng.f(0.8f, 1.5f), false);
        site->cooldown = rng.f(0.0f, wait * 0.6f);
        sams.push_back(std::move(site));
    }
    for (size_t k = 0; k < out.sites.size(); ++k) {
        const auto& p = out.sites[k];
        auto site = std::make_unique<SAMSite>(V3{p.x, terrain.surface(p.x, p.y), p.y}, static_cast<float>(k), lockT * 1.2f, true);
        site->cooldown = 1.0f + static_cast<float>(k) * std::min(5.0f, wait / static_cast<float>(out.sites.size()));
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

    for (size_t k = 0; k < outposts.size(); ++k) {
        const auto& p = outposts[k];
        V3 at{p.x, terrain.surface(p.x, p.y), p.y};
        static const Structure::Kind kKinds[3] = {Structure::Kind::Silo, Structure::Kind::Hangar, Structure::Kind::Bunker};
        Structure::Kind kind = (stage.map == MapKind::Ocean) ? Structure::Kind::Ship : kKinds[k % 3];
        V3 half = (kind == Structure::Kind::Ship) ? V3{15.0f, 15.0f, 88.0f}
                : (kind == Structure::Kind::Silo) ? V3{15.0f, 21.0f, 15.0f}
                : (kind == Structure::Kind::Hangar) ? V3{26.0f, 13.0f, 36.0f}
                : V3{34.0f, 15.0f, 24.0f};
        if (static_cast<int>(k) >= stage.moving) {
            structures.push_back({kind, at, at, half, 100.0f, true, std::nullopt, 0.0f, 0.0f});
            continue;
        }
        if (sea) {
            Route route{at, course, rng.f(0.0f, 6.28f), rng.f(12.0f, 17.0f), rng.f(0.0f, 6.28f)};
            structures.push_back({Structure::Kind::Ship, at, at, half, 100.0f, true, route, 0.0f, 0.0f});
        } else {
            Route road{at, town ? 150.0f : 300.0f, rng.f(0.0f, 6.28f), rng.f(13.0f, 19.0f), rng.f(0.0f, 6.28f)};
            bool tank = (k % 2 == 0);
            for (float s : {0.0f, -1.0f, 1.0f}) {
                Route way = road;
                way.phase += s * 48.0f / road.radius;
                bool lead = (s == 0.0f && tank);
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

    std::vector<int> ships;
    for (size_t i = 0; i < structures.size(); ++i) {
        if (structures[i].kind == Structure::Kind::Ship) ships.push_back(static_cast<int>(i));
    }
    int gc = gunCount(sortie);
    for (int k = 0; k < gc; ++k) {
        std::optional<V3> spot;
        std::optional<int> mount;
        if (!ships.empty()) {
            int i = ships[k % ships.size()];
            float end = k < static_cast<int>(ships.size()) ? -44.0f : 60.0f;
            if (k < static_cast<int>(ships.size()) * 2) {
                mount = i;
                spot = structures[i].pos + V3{0.0f, end < 0.0f ? 14.0f : 9.6f, end};
            }
        } else {
            for (int attempt = 0; attempt < 80 && !spot.has_value(); ++attempt) {
                float a = rng.f(0.0f, 2.0f * kPi);
                float d = rng.f(450.0f, 2000.0f);
                float x = std::sin(a) * d, z = std::cos(a) * d;
                float y = terrain.height(x, z);
                if (y > 6.0f && std::fabs(terrain.height(x + 25.0f, z) - terrain.height(x - 25.0f, z)) < 16.0f) {
                    bool farEnough = true;
                    for (const auto& g : guns) {
                        if (flatLength(g->pos - V3{x, 0.0f, z}) <= 500.0f) { farEnough = false; break; }
                    }
                    if (farEnough) spot = V3{x, terrain.surface(x, z), z};
                }
            }
        }
        if (spot.has_value()) {
            guns.push_back(std::make_unique<AAGun>(*spot, mount, rng.f(0.5f, 3.0f)));
            gunOffset_.push_back(mount.has_value() ? (*spot - structures[*mount].pos) : V3{});
        }
    }

    jet.pos = {0.0f, std::max({900.0f, terrain.surface(0.0f, 13500.0f) + 350.0f, terrain.surface(0.0f, 14500.0f) + 350.0f}), 14500.0f};
    prevJetPos = jet.pos;
    prevJetRot = jet.rot;
    int tl = targetsLeft();
    if (tl == 1) {
        say("DESTROY THE BUNKER", 5.0f);
    } else {
        std::string msg = "DESTROY " + std::to_string(tl) + " TARGETS";
        if (stage.moving > 0) msg += " - " + std::to_string(stage.moving) + " ON THE MOVE";
        say(msg, 5.0f);
    }
    moveTargets();
    for (auto& s : structures) { s.prevPos = s.pos; s.prevYaw = s.yaw; }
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
    if (!s.has_value()) return 0.0f;
    float a = t - s->start;
    if (a < 0.12f) return 1.0f;
    if (a < 0.24f) return 0.15f;
    return std::max(0.0f, 1.0f - (a - 0.24f) / 0.95f);
}

Game::Placed Game::place(int i, float t) const {
    if (!structures[i].route.has_value()) return {structures[i].pos, 0.0f};
    auto w = structures[i].route->at(t);
    return {{w.x, terrain.surface(w.x, w.z), w.z}, w.yaw};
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

void Game::update(float dt) {
    dt = std::min(dt, 0.1f);
    if (attract) {
        updateAttract(dt);
        return;
    }
    acc_ += dt;
    constexpr float h = 1.0f / 120.0f;
    while (acc_ >= h) {
        step(h);
        acc_ -= h;
    }
    stepParticles(dt);
    messageTime -= dt;
    shake = std::max(0.0f, shake - dt * 1.6f);
    hitFlash = std::max(0.0f, hitFlash - dt * 2.0f);

    std::optional<DropSolution> fall;
    if (jet.alive && !jet.onGround && bombsLeft > 0) fall = solveDrop();
    impactPoint = fall ? std::optional<V3>(fall->point) : std::nullopt;
    std::optional<LockResult> aim;
    if (fall) aim = lock(fall->point, fall->time);
    bombLock = aim ? std::optional<V3>(aim->point) : std::nullopt;
    bombBlocked = aim ? blocked(*aim) : false;

    burn_ -= dt;
    if (burn_ <= 0.0f) {
        burn_ = 0.16f;
        for (const auto& s : structures) {
            if (!s.alive()) smokeColumn(s.pos + V3{0.0f, s.half.y * 0.5f, 0.0f}, 14.0f);
        }
        for (const auto& s : sams) {
            if (!s->alive()) smokeColumn(s->pos, 8.0f);
        }
        if (jet.alive && jet.hp < 60.0f) {
            puff(jet.pos - jet.fwd() * 6.0f, {}, 1.6f, 2.0f, 5.0f, {0.2f, 0.2f, 0.2f, 0.7f});
        }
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
    for (auto& m : missiles) m->prevPos = m->pos;
    for (auto& b : bombs) b.prevPos = b.pos;
    time += dt;
    log.record(time, jet);
    moveTargets();
    if (jet.alive) {
        bool nearBase = flatLength(jet.pos - Airbase::center()) < 5500.0f;
        if (leaving_ && !jet.onGround && (jet.speed() > 150.0f || !nearBase || (agl() > 90.0f && jet.vel.y < -3.0f))) {
            leaving_ = false;
        }
        bool wantGear = jet.onGround || jet.climbOut > 0.0f || (!leaving_ && nearBase && jet.speed() < 150.0f && (agl() < 260.0f || jet.speed() < 118.0f));
        if (wantGear && jet.gear == 0.0f && jet.alive) say("GEAR DOWN", 1.5f);
        jet.gear = clampf(jet.gear + (wantGear ? dt : -dt) / 1.2f, 0.0f, 1.0f);
        bool wantFlaps = wantGear || (nearBase && jet.speed() < 135.0f);
        jet.flaps = clampf(jet.flaps + (wantFlaps ? dt : -dt) / 1.5f, 0.0f, 1.0f);

        if (!attract && !servicing) {
            jet.burn(dt);
            int level = jet.fuel <= 0.0f ? 3 : (jet.fuel < 0.1f ? 2 : (jet.fuel < kLowFuel ? 1 : 0));
            if (level > fuelCalls_) {
                static const char* kMsgs[] = {"", "LOW FUEL - LAND AT BASE", "FUEL CRITICAL - LAND NOW", "OUT OF FUEL - GLIDE TO BASE"};
                say(kMsgs[level], 5.0f);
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

    for (auto& s : sams) {
        if (s->step(dt, jet, terrain) && !outcome.has_value()) {
            bool guiding = false;
            for (const auto& m : missiles) {
                if (m->site == s.get() && m->guiding) { guiding = true; break; }
            }
            if (!guiding) launch(s.get());
        }
    }

    stepGuns(dt);

    for (auto& s : sams) {
        if (s->alive() && s->state != SAMSite::State::Search) {
            bool guiding = false;
            for (const auto& m : missiles) {
                if (m->site == s.get() && m->guiding) { guiding = true; break; }
            }
            s->state = guiding ? SAMSite::State::Guide : SAMSite::State::Track;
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
    for (auto& m : missiles) {
        if (m->done) m->trail->head.reset();
    }
    missiles.erase(std::remove_if(missiles.begin(), missiles.end(), [](const auto& m) { return m->done; }), missiles.end());

    for (auto& tr : trails) {
        auto it = tr->points.begin();
        while (it != tr->points.end() && time - it->born > Trail::kLife) ++it;
        if (it != tr->points.begin()) tr->points.erase(tr->points.begin(), it);
    }
    trails.erase(std::remove_if(trails.begin(), trails.end(), [](const auto& tr) { return tr->points.empty(); }), trails.end());

    stepBombs(dt);
    checkMission(dt);
    stepSound();
}

std::optional<std::string> Game::landingFault() const {
    if (jet.speed() > 150.0f) return "TOO FAST";
    if (jet.vel.y < -20.0f) return "SINKING TOO FAST";
    if (std::fabs(jet.bankAngle()) > 0.4f) return "LEVEL THE WINGS";
    if (jet.pitchAngle() < -0.22f || jet.pitchAngle() > 0.42f) return "NOSE LEVEL";
    return std::nullopt;
}

std::optional<ApproachAdvice> Game::approachAdvice() const {
    V3 d = Airbase::center() - jet.pos;
    float dist = flatLength(d);
    bool inboundFlag = dist < 1500.0f || (d.x * jet.vel.x + d.z * jet.vel.z) > 0.7f * dist * flatLength(jet.vel);
    if (!jet.alive || jet.onGround || leaving_ || dist >= 7500.0f || agl() >= 900.0f || !inboundFlag || !(needsBase() || jet.speed() < 150.0f)) {
        return std::nullopt;
    }
    float slope = std::max(0.0f, std::fabs(jet.pos.z - Airbase::kZ) - Airbase::kHalfLength + 400.0f) * 0.052f;
    float h = jet.pos.y - Airbase::kRestHeight;
    float off = h - slope;
    float room = 15.0f + slope * 0.25f;
    std::string speed = jet.speed() > 130.0f ? "SLOW TO 240 KT" : (jet.speed() < 80.0f ? "ADD POWER" : "SPEED OK");
    std::string height = dist < 1500.0f
        ? (h > 90.0f ? "TOO HIGH" : "HOLD IT LEVEL")
        : (off > room ? "TOO HIGH" : (off < -room ? "TOO LOW" : "HEIGHT OK"));
    bool good = (speed == "SPEED OK") && (height.rfind("TOO", 0) != 0);
    return ApproachAdvice{speed, height, good};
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
    if (!jet.alive || jet.onGround || leaving_ || outcome.has_value()) return false;
    V3 d = Airbase::center() - jet.pos;
    float dist = flatLength(d);
    if (dist >= 11000.0f) return false;
    bool toward = dist < 1500.0f || d.x * jet.vel.x + d.z * jet.vel.z > 0.5f * dist * flatLength(jet.vel);
    return toward && (needsBase() || jet.gear > 0.0f || bombsLeft < kBombLoad || jet.hp < 100.0f || jet.fuel < 0.6f);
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
    bool done = (bombsLeft == kBombLoad && chaffLeft == kChaffLoad && jet.hp >= 100.0f && jet.fuel >= 1.0f);
    if (v < 4.0f && (bombsLeft < kBombLoad || chaffLeft < kChaffLoad || jet.hp < 100.0f || jet.fuel < 0.9f)) {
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
    if (service_ > 0.45f && (bombsLeft < kBombLoad || chaffLeft < kChaffLoad)) {
        service_ = 0.0f;
        events.push_back({GameEvent::Kind::BombAway});
        if (chaffLeft < kChaffLoad) chaffLeft += 1;
        if (bombsLeft < kBombLoad) bombsLeft += 1;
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
    auto m = std::make_unique<Missile>(s, aim);
    trails.push_back(m->trail);
    m->track = log.begin(FlightLog::Track::Kind::Missile, time, m->pos);
    missiles.push_back(std::move(m));
    s->rounds -= 1;
    s->cooldown = stage.cooldown * difficultyCooldown(difficulty) * rng.f(0.75f, 1.3f);
    if (s->rounds == 0) s->reload = 30.0f;
    for (int k = 0; k < 14; ++k) {
        puff(s->pos + V3{0.0f, 3.0f, 0.0f}, {rng.f(-16.0f, 16.0f), rng.f(0.0f, 7.0f), rng.f(-16.0f, 16.0f)},
             2.6f, 5.0f, 9.0f, {0.8f, 0.78f, 0.72f, 0.75f});
    }
    events.push_back({GameEvent::Kind::Launch});
}

void Game::stepMissile(Missile& m, float dt) {
    bool wasGuiding = m.guiding;
    V3 old = m.pos;
    float miss = m.step(dt, jet);
    Trail::Point tail{old - normalize(m.vel) * 4.0f, time, m.burning() ? 1.0f : 0.6f};
    m.trail->head = tail;
    if (m.trail->points.empty() || distance(m.trail->points.back().pos, tail.pos) > 22.0f) {
        m.trail->points.push_back(tail);
    }
    bool opening = dot(jet.pos - m.pos, jet.vel - m.vel) > 0.0f;
    if (jet.alive && m.age > 0.8f && (miss < 5.0f || (miss < Missile::kFuzeRadius && opening))) {
        m.done = true;
        m.hit = true;
        explode(m.pos, 12.0f, 0.8f);
        if (outcome != Outcome::Success) {
            damageJet(miss < 6.0f ? 48.0f : lerpf(42.0f, 15.0f, (miss - 6.0f) / (Missile::kFuzeRadius - 6.0f)));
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
    for (int k = 0; k < 26; ++k) {
        V3 v = jet.vel * rng.f(0.2f, 0.5f) + V3{rng.f(-22.0f, 22.0f), rng.f(-18.0f, 18.0f), rng.f(-22.0f, 22.0f)};
        float l = rng.f(1.2f, 2.6f);
        particles.push_back({d->pos, v, l, l, 0.7f, 0.0f, {0.9f, 0.95f, 1.0f, 1.0f}, Particle::Look::Spark});
    }
    for (int k = 0; k < 4; ++k) {
        puff(d->pos, d->vel + V3{rng.f(-8.0f, 8.0f), rng.f(-6.0f, 6.0f), rng.f(-8.0f, 8.0f)}, 2.4f, 3.0f, 4.0f, {0.85f, 0.88f, 0.92f, 0.5f});
    }
    int fooledCount = 0;
    bool early = false, late = false;
    for (Missile* m : inbound()) {
        float t = timeToImpact(*m, jet);
        float beam = std::fabs(dot(jet.vel, normalize(jet.pos - m->pos))) < 80.0f ? 1.2f : 0.0f;
        if (t < kChaffMin) {
            late = true;
        } else if (t <= kChaffMax + beam) {
            m->decoy = d;
            m->distracted = 0.0f;
            fooledCount += 1;
        } else {
            early = true;
            if (t < 9.0f) {
                m->decoy = d;
                m->distracted = 0.7f;
            }
        }
    }
    if (fooledCount > 0) {
        evaded += fooledCount;
        events.push_back({GameEvent::Kind::Evaded});
        say(fooledCount == 1 ? "CHAFF - MISSILE DECOYED" : ("CHAFF - " + std::to_string(fooledCount) + " MISSILES DECOYED"), 1.8f);
    } else if (late) {
        say("CHAFF TOO LATE", 1.5f);
    } else if (early) {
        say("CHAFF TOO EARLY", 1.5f);
    }
}

void Game::stepGuns(float dt) {
    if (!outcome.has_value()) {
        float tr = tracerRange();
        for (auto& g : guns) {
            auto shot = g->step(dt, jet, terrain, tr, rng);
            if (shot.round) rounds.push_back(*shot.round);
            if (shot.shell) shells.push_back(*shot.shell);
        }
    }
    aaTalk_ -= dt;
    for (auto& r : rounds) {
        V3 rel = r.pos - jet.pos;
        V3 v = (r.vel - jet.vel) * dt;
        float u = clampf(-dot(rel, v) / std::max(dot(v, v), 1e-4f), 0.0f, 1.0f);
        if (jet.alive && length(rel + v * u) < 5.5f) {
            r.age = 99.0f;
            graze(2.0f);
        }
        r.vel.y -= kGravity * dt;
        r.pos += r.vel * dt;
        r.age += dt;
        if (r.age > 1.0f && r.pos.y < terrain.surface(r.pos)) r.age = 99.0f;
    }
    rounds.erase(std::remove_if(rounds.begin(), rounds.end(), [](const Round& r) { return r.age > 3.2f; }), rounds.end());

    for (auto& s : shells) {
        s.timer -= dt;
        if (s.timer > 0.0f) continue;
        V3 p = s.pos;
        float d = distance(p, jet.pos);
        log.blasts.push_back({time, p, 5.0f});
        particles.push_back({p, {}, 0.18f, 0.18f, 9.0f, 30.0f, {1.0f, 0.7f, 0.3f, 1.0f}, Particle::Look::Fire});
        for (int k = 0; k < 4; ++k) {
            puff(p, {rng.f(-9.0f, 9.0f), rng.f(-7.0f, 9.0f), rng.f(-9.0f, 9.0f)}, rng.f(2.5f, 4.0f), 6.0f, 3.5f, {0.1f, 0.1f, 0.11f, 0.9f});
        }
        waves.push_back({p, time, 0.35f, 900.0f});
        shake = std::max(shake, 0.6f * clampf(1.0f - d / 160.0f, 0.0f, 1.0f));
        if (d < 38.0f) graze(lerpf(12.0f, 4.0f, d / 38.0f));
    }
    shells.erase(std::remove_if(shells.begin(), shells.end(), [](const Shell& s) { return s.timer <= 0.0f; }), shells.end());
}

void Game::graze(float d) {
    if (!jet.alive || outcome == Outcome::Success) return;
    float dmg = std::min(d, jet.hp);
    damageTaken += dmg;
    aaDamage += dmg;
    jet.hp -= d;
    shake = std::max(shake, 0.5f);
    hitFlash = std::max(hitFlash, 0.35f);
    if (jet.hp <= 0.0f) {
        killJet(Outcome::ShotDown);
    } else if (aaTalk_ <= 0.0f) {
        aaTalk_ = 2.5f;
        events.push_back({GameEvent::Kind::Hit});
        log.note(time, "HIT BY AA");
        say("AA HITS - DAMAGE " + std::to_string(static_cast<int>(100.0f - jet.hp)) + "%", 2.0f);
    }
}

void Game::dropBomb() {
    if (!jet.alive || attract || jet.onGround || outcome.has_value()) return;
    if (bombsLeft <= 0) {
        events.push_back({GameEvent::Kind::NoBombs});
        return;
    }
    bombsLeft -= 1;
    std::optional<LockResult> k;
    if (auto fall = solveDrop()) k = lock(fall->point, fall->time);
    V3 dropPos = jet.pos - jet.up() * 2.0f;
    bombs.push_back({
        dropPos, dropPos,
        jet.vel - jet.up() * 3.0f,
        0.0f,
        k ? std::optional<V3>(k->point) : std::nullopt,
        k ? k->structure : std::nullopt,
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
    V3 p = jet.pos - jet.up() * 2.0f;
    V3 v = jet.vel - jet.up() * 3.0f;
    for (int k = 0; k < 700; ++k) {
        bombStep(p, v, 0.05f);
        float s = terrain.surface(p);
        if (p.y <= s) {
            p.y = s;
            return DropSolution{p, static_cast<float>(k + 1) * 0.05f};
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
        if (d < r && d < bestDist) {
            bestDist = d;
            bestIdx = static_cast<int>(i);
        }
    }
    if (bestIdx >= 0) {
        return LockResult{structures[bestIdx].pos + V3{0.0f, structures[bestIdx].half.y, 0.0f}, bestIdx};
    }

    std::optional<V3> bestSam;
    float samD = std::numeric_limits<float>::infinity();
    for (const auto& s : sams) {
        if (!s->alive() || !s->awake) continue;
        float d = flatLength(s->pos - impact);
        if (d < r && d < samD) { samD = d; bestSam = s->pos; }
    }
    if (bestSam) return LockResult{*bestSam, std::nullopt};

    std::optional<V3> bestGun;
    float gunD = std::numeric_limits<float>::infinity();
    for (const auto& g : guns) {
        if (g->dead) continue;
        float d = flatLength(g->pos - impact);
        if (d < r && d < gunD) { gunD = d; bestGun = g->pos; }
    }
    if (bestGun) return LockResult{*bestGun, std::nullopt};
    return std::nullopt;
}

std::optional<V3> Game::lockTarget(const V3& impact, float fall) const {
    auto k = lock(impact, fall);
    return k ? std::optional<V3>(k->point) : std::nullopt;
}

bool Game::blocked(const LockResult& k) const {
    if (stage.map != MapKind::City) return false;
    V3 bStart = jet.pos - jet.up() * 2.0f;
    Bomb b{bStart, bStart, jet.vel - jet.up() * 3.0f, 0.0f, k.point, k.structure, nullptr};
    float t = 0.0f;
    while (t < 40.0f) {
        guide(b, 0.05f, time + t);
        bombStep(b.pos, b.vel, 0.05f);
        b.age += 0.05f;
        t += 0.05f;
        if (b.pos.y <= terrain.surface(b.pos) || b.pos.y < k.point.y - 5.0f) {
            V3 goal = k.structure.has_value() ? place(*k.structure, time + t).pos : k.point;
            return flatLength(b.pos - goal) > 45.0f;
        }
    }
    return true;
}

void Game::guide(Bomb& b, float dt, float now) const {
    if (!b.aim.has_value() || b.age <= 0.4f) return;
    V3 aim = *b.aim;
    float drop = b.pos.y - aim.y;
    if (drop <= 1.0f) return;
    float t = (b.vel.y + std::sqrt(b.vel.y * b.vel.y + 2.0f * kGravity * drop)) / kGravity;
    if (b.target.has_value()) {
        int i = *b.target;
        if (structures[i].route.has_value() && structures[i].alive()) {
            V3 w = place(i, now + t).pos;
            aim = {w.x, aim.y, w.z};
            b.aim = structures[i].pos + V3{0.0f, structures[i].half.y, 0.0f};
        }
    }
    V3 a = V3{(aim.x - b.pos.x) / std::max(t, 0.15f) - b.vel.x, 0.0f,
              (aim.z - b.pos.z) / std::max(t, 0.15f) - b.vel.z} * 2.5f;
    float l = length(a);
    if (l > kBombSteer) a *= kBombSteer / l;
    b.vel += a * dt;
}

void Game::stepBombs(float dt) {
    std::vector<Bomb> live;
    for (auto& b : bombs) {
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

void Game::detonate(const V3& p) {
    explode(p, 34.0f, 1.0f);
    for (size_t i = 0; i < structures.size(); ++i) {
        if (!structures[i].alive()) continue;
        const Structure& s = structures[i];
        V3 d = vmax(vabs(s.local(p)) - s.half, V3{});
        float r = flatLength(d);
        if (r < 45.0f) {
            structures[i].hp -= r < 14.0f ? 100.0f : lerpf(80.0f, 25.0f, (r - 14.0f) / 31.0f);
        }
        if (!structures[i].alive()) {
            log.structureLost[static_cast<int>(i)] = time;
            if (s.primary) log.note(time, "TARGET DESTROYED");
            explode(s.pos + V3{0.0f, s.half.y, 0.0f}, 60.0f, 1.0f);
            if (s.primary) {
                events.push_back({GameEvent::Kind::TargetDown});
                say("TARGET DESTROYED", 4.0f);
            }
        } else if (r < 45.0f && s.primary) {
            say("TARGET DAMAGED", 2.0f);
        }
    }
    for (size_t i = 0; i < sams.size(); ++i) {
        auto& s = sams[i];
        if (s->alive() && flatLength(p - s->pos) < 60.0f) {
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
        bool shipDead = g->mount.has_value() && !structures[*g->mount].alive();
        if (distance(p, g->pos) >= 55.0f && !shipDead) continue;
        g->dead = true;
        gunsKilled += 1;
        log.gunLost[static_cast<int>(i)] = time;
        if (!g->mount.has_value()) {
            explode(g->pos + V3{0.0f, 2.0f, 0.0f}, 22.0f, 0.8f);
            say("AA GUN DESTROYED", 2.0f);
        }
    }
    float d = distance(p, jet.pos);
    if (d < 110.0f) damageJet(lerpf(90.0f, 15.0f, d / 110.0f));
    shake = std::max(shake, clampf(1.0f - d / 1500.0f, 0.0f, 0.7f));
}

bool Game::collides(const V3& p) const {
    if (p.y <= terrain.surface(p)) return true;
    for (const auto& s : structures) {
        if (!s.alive() || p.y >= s.pos.y + s.half.y * 2.0f
            || std::fabs(p.x - s.pos.x) >= 100.0f || std::fabs(p.z - s.pos.z) >= 100.0f) {
            continue;
        }
        V3 d = s.local(p);
        if (std::fabs(d.x) < s.half.x && std::fabs(d.z) < s.half.z) return true;
    }
    return false;
}

void Game::damageJet(float d) {
    if (!jet.alive) return;
    d *= difficultyDamage(difficulty);
    damageTaken += std::min(d, jet.hp);
    log.note(time, "HIT");
    jet.hp -= d;
    shake = 1.0f;
    hitFlash = 1.0f;
    events.push_back({GameEvent::Kind::Hit});
    if (jet.hp <= 0.0f) {
        killJet(Outcome::ShotDown);
    } else {
        std::string msg = "HIT - DAMAGE " + std::to_string(static_cast<int>(100.0f - jet.hp)) + "%";
        if (jet.hp < 60.0f) msg += " - BASE CAN REPAIR";
        say(msg, 3.0f);
    }
}

void Game::killJet(Outcome why) {
    jet.alive = false;
    jet.hp = 0.0f;
    shake = 1.0f;
    hitFlash = 1.0f;
    explode(jet.pos, 26.0f, 1.0f);
    for (int k = 0; k < 16; ++k) {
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
    float away = flatLength(jet.pos - targetCenter);
    float fromBase = flatLength(jet.pos - Airbase::center());
    if (outcome == Outcome::Success) {
        endTimer += dt;
        return;
    }
    if (outcome.has_value() || !jet.alive) return;
    if (egress() && !exitCalled_) {
        exitCalled_ = true;
        for (auto& s : sams) {
            if (s->ambush && s->alive()) s->awake = true;
        }
        log.note(time, "EGRESS");
        char buf[64];
        std::snprintf(buf, sizeof(buf), "TARGETS DOWN - EGRESS HEADING %03d", exitDegrees());
        say(buf, 5.0f);
    }
    if (egress() && throughExit()) {
        outcome = Outcome::Success;
        events.push_back({GameEvent::Kind::Won});
        say("MISSION COMPLETE", 4.0f);
        log.note(time, "MISSION COMPLETE");
    } else if (!egress() && bombsLeft == 0 && bombs.empty() && !toldEmpty_) {
        toldEmpty_ = true;
        say("OUT OF BOMBS - LAND AT BASE TO REARM", 5.0f);
    } else if (away > 23000.0f && fromBase > 12000.0f) {
        outcome = Outcome::LeftArea;
        endTimer = 2.0f;
    } else if (away > 18000.0f && fromBase > 9000.0f && messageTime <= 0.0f) {
        say("LEAVING MISSION AREA - TURN BACK", 1.5f);
    }
}

bool Game::finished() const {
    if (!outcome.has_value()) return false;
    return *outcome == Outcome::LeftArea || endTimer > 3.0f;
}

int Game::score() const {
    int deadTargets = 0;
    for (const auto& s : structures) if (s.primary && !s.alive()) ++deadTargets;
    int s = deadTargets * 1000 + evaded * 150 + samsKilled * 400 + gunsKilled * 200;
    if (outcome == Outcome::Success) {
        s += 1000 + bombsLeft * 100 + static_cast<int>(jet.hp) * 5 + std::max(0, static_cast<int>(parTime() - time)) * 5;
    }
    return static_cast<int>(static_cast<float>(s) * difficultyScoreFactor(difficulty));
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
    for (const auto& s : sams) {
        if (s->alive() && !s->ambush) { anyPrimarySamAlive = true; break; }
    }
    if (!sams.empty() && !anyPrimarySamAlive) t.push_back(Trophy::Weasel);
    if (stage.targets >= 2 && bombsDropped <= stage.targets) t.push_back(Trophy::Bullseye);
    if (time < parTime() * 0.6f) t.push_back(Trophy::Quick);
    if (sortie >= 9 && landings == 0) t.push_back(Trophy::LongHaul);
    return t;
}

bool Game::groundWarning(float horizon) const {
    if (!jet.alive || jet.onGround) return false;
    if (jet.gear > 0.5f && jet.vel.y > -20.0f && std::fabs(jet.bankAngle()) < 0.3f) {
        for (int k = 0; k <= 5; ++k) {
            if (Airbase::contains(jet.pos + jet.vel * static_cast<float>(k))) return false;
        }
    }
    float t = 0.25f;
    while (t < horizon) {
        V3 p = jet.pos + jet.vel * t;
        if (p.y < terrain.surface(p) + 8.0f) return true;
        t += 0.25f;
    }
    return false;
}

void Game::puff(const V3& p, const V3& v, float life, float size, float grow, const V4& c) {
    if (particles.size() >= 1600) return;
    particles.push_back({p, v, life, life, size, grow, c, Particle::Look::Smoke});
}

void Game::smokeColumn(const V3& p, float s) {
    puff(p, {rng.f(1.0f, 7.0f), rng.f(18.0f, 28.0f), rng.f(-3.0f, 3.0f)}, 7.0f, s, s * 0.7f, {0.13f, 0.12f, 0.12f, 0.75f});
    particles.push_back({p + V3{rng.f(-s, s), 0.0f, rng.f(-s, s)}, {0.0f, 14.0f, 0.0f}, 0.7f, 0.7f,
                         s, -s * 0.6f, {1.0f, 0.55f, 0.2f, 1.0f}, Particle::Look::Fire});
}

void Game::explode(const V3& p, float s, float sound) {
    log.blasts.push_back({time, p, s});
    for (int k = 0; k < 12; ++k) {
        V3 v = V3{rng.f(-1.0f, 1.0f), rng.f(-0.2f, 1.2f), rng.f(-1.0f, 1.0f)} * s;
        float l = rng.f(0.5f, 1.1f);
        particles.push_back({p + v * 0.15f, v, l, l, s * 0.6f, s * 0.7f,
                             {1.0f, rng.f(0.5f, 0.85f), 0.25f, 1.0f}, Particle::Look::Fire});
    }
    for (int k = 0; k < 8; ++k) {
        puff(p, V3{rng.f(-0.6f, 0.6f), rng.f(0.1f, 0.9f), rng.f(-0.6f, 0.6f)} * s, rng.f(2.0f, 4.0f), s * 0.5f, s * 0.35f, {0.2f, 0.18f, 0.17f, 0.8f});
    }
    for (int k = 0; k < 10; ++k) {
        particles.push_back({p, V3{rng.f(-1.0f, 1.0f), rng.f(0.4f, 2.0f), rng.f(-1.0f, 1.0f)} * (s * 1.6f),
                             1.6f, 1.6f, std::max(0.8f, s * 0.05f), 0.0f, {1.0f, 0.8f, 0.4f, 1.0f}, Particle::Look::Spark});
    }
    waves.push_back({p, time, sound, 8000.0f});
}

void Game::stepSound() {
    if (stage.sky == Sky::Storm) {
        if (auto s = strike(time); s.has_value() && (!bolt.has_value() || bolt->id != s->id)) {
            RNG k(s->id * 977 + 3);
            for (int i = 0; i < 4; ++i) (void)k.next();
            float a = jet.heading() + k.f(-1.0f, 1.0f);
            float d = k.f(2600.0f, 5500.0f);
            V3 top{jet.pos.x + std::sin(a) * d, std::max(2600.0f, jet.pos.y + 900.0f), jet.pos.z - std::cos(a) * d};
            bolt = BoltInfo{s->id, top};
            waves.push_back({{top.x, std::min(top.y, jet.pos.y), top.z}, time, 1.0f, 9000.0f});
        }
    }
    waves.erase(std::remove_if(waves.begin(), waves.end(), [&](const SoundWave& w) {
        float d = distance(w.pos, jet.pos);
        float front = (time - w.born) * Acoustics::kSpeed;
        if (front >= d) {
            float v = w.loud * clampf(1.0f - d / w.reach, 0.0f, 1.0f);
            if (v > 0.01f) events.push_back({GameEvent::Kind::Explosion, v});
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

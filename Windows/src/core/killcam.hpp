#pragma once

#include <vector>
#include <memory>
#include <optional>
#include <cmath>
#include <algorithm>
#include <limits>
#include "game.hpp"

namespace dws {

// The last shot, played back in the real world after a missile has brought the jet down.
class KillCam {
public:
    static constexpr float kLead = 0.5f;
    static constexpr float kTail = 1.8f;

    struct View {
        V3 pos;
        V3 look;
        float tanY;
    };

    Game& game;
    SAMSite* site = nullptr;
    float launch = 0.0f;
    float hit = 0.0f;
    float time = 0.0f;

    static std::unique_ptr<KillCam> create(Game& g) {
        if (!g.killer || !g.killer->track || g.killer->path.size() <= 2 || g.jetPath.empty()) return nullptr;
        return std::unique_ptr<KillCam>(new KillCam(g));
    }

    ~KillCam() { end(); }

    bool over() const { return time >= hit + kTail; }
    bool launched() const { return time >= launch; }
    bool struck() const { return time >= hit; }

    static FlightFrame at(const std::vector<FlightFrame>& p, float t) {
        size_t k = findIndex(p.size(), t, [&](size_t i) { return p[i].t; });
        return k + 1 < p.size() ? between(p[k], p[k + 1], t) : p[k];
    }

    static FlightFrame at(const std::vector<JetFrame>& p, float t) {
        size_t k = findIndex(p.size(), t, [&](size_t i) { return p[i].t; });
        const auto& a = p[k];
        FlightFrame f{a.t, a.jet.pos, a.jet.vel};
        if (k + 1 >= p.size()) return f;
        const auto& b = p[k + 1];
        return between(f, FlightFrame{b.t, b.jet.pos, b.jet.vel}, t);
    }

    FlightFrame jet() const { return at(game.jetPath, std::min(time, hit)); }
    FlightFrame shot() const { return at(missile_->path, std::min(time, hit)); }

    std::vector<FlightLog::Bang> advance(float dt) {
        if (!saved_.has_value()) return {};
        float was = time;
        time += dt;
        stage();
        if (was < launch && time >= launch) game.launchSmoke(*site);
        for (const auto& b : game.log.blasts) {
            if (b.t > was && b.t <= time && b.size > 5.0f) game.burst(b.pos, b.size);
        }
        game.smoulder(dt);
        game.stepParticles(dt);
        return game.log.bangs(was, time, view().pos);
    }

    void end() {
        if (!saved_.has_value()) return;
        Saved s = std::move(*saved_);
        saved_.reset();
        game.stagedReplay = false;
        game.time = s.time;
        game.jet = s.jet;
        game.prevJetPos = s.jet.pos;
        game.prevJetRot = s.jet.rot;
        game.bay = s.bay;
        game.missiles = std::move(s.missiles);
        game.trails = std::move(s.trails);
        game.particles = std::move(s.particles);
        game.rounds = std::move(s.rounds);
        game.bombs = std::move(s.bombs);
        game.decoys = std::move(s.decoys);
        game.shocks = std::move(s.shocks);
        game.flash = s.flash;
        game.hitFlash = s.hitFlash;
        game.shake = s.shake;
        for (size_t i = 0; i < game.structures.size(); ++i) game.structures[i].hp = s.hp[i];
        for (size_t i = 0; i < game.sams.size(); ++i) game.sams[i]->state = s.states[i];
        for (size_t i = 0; i < game.guns.size(); ++i) game.guns[i]->dead = s.dead[i];
        site->radarYaw = s.yaw;
        site->elevation = s.elevation;
        site->rounds = s.loaded;
        game.moveTargets();
        for (auto& st : game.structures) { st.prevPos = st.pos; st.prevYaw = st.yaw; }
    }

    View view() const {
        const V3 up{0.0f, 1.0f, 0.0f};
        V3 far = at(game.jetPath, launch).pos - site->pos;
        V3 flat = normalize(V3{far.x, 0.0f, far.z} + V3{1e-3f, 0.0f, 0.0f});
        float rise = std::atan2(far.y, std::max(flatLength(far), 1.0f));
        V3 a = site->pos - flat * 40.0f + cross(flat, up) * 13.0f + V3{0.0f, 5.0f, 0.0f};
        a.y = std::max(a.y, game.terrain.surface(a) + 3.0f);
        float tilt = std::max(0.0f, rise * 0.5f);
        float half = clampf(tilt + 0.16f, 0.42f, 0.78f);
        V3 lookA = flat * std::cos(tilt) + up * std::sin(tilt);

        V3 p = shot().pos;
        V3 target = struck() ? p : mix(jet().pos, p, sstep(hit - 0.3f, hit, time));
        float line = std::min(time, close_);
        V3 from = at(missile_->path, line).pos;
        V3 u = normalize(at(game.jetPath, line).pos - from);
        V3 b = p - u * (20.0f + (struck() ? 85.0f * (1.0f - std::exp(-(time - hit) * 2.2f)) : 0.0f)) + V3{0.0f, 4.5f, 0.0f};
        b.y = std::max(b.y, game.terrain.surface(b) + 3.0f);
        V3 lookB = normalize(target - b);

        float k = sstep(launch + 0.35f, std::min(launch + 1.7f, hit - 0.2f), time);
        return {a + (b - a) * k, normalize(lookA + (lookB - lookA) * k), lerpf(std::tan(half), 0.44f, k)};
    }

private:
    struct Saved {
        float time = 0.0f;
        Aircraft jet;
        float bay = 0.0f;
        std::vector<std::shared_ptr<Missile>> missiles;
        std::vector<std::shared_ptr<Trail>> trails;
        std::vector<Particle> particles;
        std::vector<Round> rounds;
        std::vector<Bomb> bombs;
        std::vector<std::shared_ptr<Decoy>> decoys;
        std::vector<Shock> shocks;
        float flash = 0.0f, hitFlash = 0.0f, shake = 0.0f;
        std::vector<float> hp;
        std::vector<SAMSite::State> states;
        std::vector<bool> dead;
        float yaw = 0.0f, elevation = 0.0f;
        int loaded = 0;
    };

    std::shared_ptr<Missile> missile_;
    float close_ = 0.0f;
    float start_ = 0.0f;
    std::optional<Saved> saved_;

    explicit KillCam(Game& g) : game(g), missile_(g.killer) {
        site = missile_->site;
        launch = missile_->track->born;
        hit = missile_->path.back().t;
        start_ = std::max(launch - kLead, g.jetPath.front().t);
        time = start_;

        float c = launch;
        for (const auto& p : missile_->path) {
            if (distance(p.pos, at(g.jetPath, p.t).pos) > 220.0f) c = p.t;
        }
        close_ = c;

        Saved s;
        s.time = g.time;
        s.jet = g.jet;
        s.bay = g.bay;
        s.missiles = g.missiles;
        s.trails = g.trails;
        s.particles = g.particles;
        s.rounds = g.rounds;
        s.bombs = g.bombs;
        s.decoys = g.decoys;
        s.shocks = g.shocks;
        s.flash = g.flash;
        s.hitFlash = g.hitFlash;
        s.shake = g.shake;
        for (const auto& st : g.structures) s.hp.push_back(st.hp);
        for (const auto& x : g.sams) s.states.push_back(x->state);
        for (const auto& x : g.guns) s.dead.push_back(x->dead);
        s.yaw = site->radarYaw;
        s.elevation = site->elevation;
        s.loaded = site->rounds;
        saved_ = std::move(s);

        g.stagedReplay = true;
        g.particles.clear();
        g.bombs.clear();
        g.decoys.clear();
        g.flash = 0.0f;
        g.hitFlash = 0.0f;
        g.shake = 0.0f;
        stage();
        for (int i = 0; i < 40; ++i) {
            g.smoulder(0.17f);
            g.stepParticles(0.17f);
        }
    }

    template <typename Fn>
    static size_t findIndex(size_t n, float t, Fn timeFn) {
        if (n <= 1) return 0;
        size_t a = 0, b = n - 1;
        while (a < b) {
            size_t m = (a + b + 1) / 2;
            if (timeFn(m) <= t) a = m;
            else b = m - 1;
        }
        return a;
    }

    static FlightFrame between(const FlightFrame& a, const FlightFrame& b, float t) {
        float h = std::max(b.t - a.t, 1e-4f);
        float u = clampf((t - a.t) / h, 0.0f, 1.0f);
        float u2 = u * u, u3 = u2 * u;
        V3 p = a.pos * (2.0f * u3 - 3.0f * u2 + 1.0f)
             + a.vel * (h * (u3 - 2.0f * u2 + u))
             + b.pos * (3.0f * u2 - 2.0f * u3)
             + b.vel * (h * (u3 - u2));
        return {t, p, a.vel + (b.vel - a.vel) * u};
    }

    void stage() {
        auto& g = game;
        float t = time;
        const auto& log = g.log;
        g.time = t;

        size_t k = findIndex(g.jetPath.size(), t, [&](size_t i) { return g.jetPath[i].t; });
        const auto& a = g.jetPath[k];
        const auto& b = g.jetPath[std::min(k + 1, g.jetPath.size() - 1)];
        auto f = at(g.jetPath, t);
        Aircraft j = a.jet;
        j.pos = f.pos;
        j.vel = f.vel;
        j.rot = slerp(a.jet.rot, b.jet.rot, clampf((t - a.t) / std::max(b.t - a.t, 1e-4f), 0.0f, 1.0f));
        j.alive = t < hit;
        g.jet = j;
        g.prevJetPos = j.pos;
        g.prevJetRot = j.rot;
        g.bay = a.bay;

        for (size_t i = 0; i < g.structures.size(); ++i) {
            auto it = log.structureLost.find(static_cast<int>(i));
            float lost = it != log.structureLost.end() ? it->second : std::numeric_limits<float>::infinity();
            g.structures[i].hp = t >= lost ? 0.0f : std::max(1.0f, saved_->hp[i]);
        }
        for (size_t i = 0; i < g.sams.size(); ++i) {
            auto it = log.siteLost.find(static_cast<int>(i));
            float lost = it != log.siteLost.end() ? it->second : std::numeric_limits<float>::infinity();
            g.sams[i]->state = t >= lost ? SAMSite::State::Dead
                : (saved_->states[i] == SAMSite::State::Dead ? SAMSite::State::Search : saved_->states[i]);
        }
        for (size_t i = 0; i < g.guns.size(); ++i) {
            auto it = log.gunLost.find(static_cast<int>(i));
            float lost = it != log.gunLost.end() ? it->second : std::numeric_limits<float>::infinity();
            g.guns[i]->dead = t >= lost;
        }
        g.moveTargets();
        for (auto& st : g.structures) { st.prevPos = st.pos; st.prevYaw = st.yaw; }

        site->radarYaw = missile_->fired.yaw;
        site->elevation = missile_->fired.elevation;
        site->rounds = missile_->fired.rounds - (t < launch ? 0 : 1);

        g.shocks.clear();
        for (const auto& sh : saved_->shocks) if (sh.born <= t) g.shocks.push_back(sh);

        g.rounds.clear();
        for (const auto& lr : log.gunfire(t)) {
            if (lr.pos.y > g.terrain.surface(lr.pos)) {
                g.rounds.push_back({lr.pos, lr.vel, lr.age, lr.orange});
            }
        }

        g.missiles.clear();
        g.trails.clear();
        auto addTrack = [&](std::shared_ptr<Missile> m, const V3& nowPos, const std::vector<std::pair<V3, float>>& from, float born, bool flying) {
            auto r = std::make_shared<Trail>();
            for (const auto& pt : from) {
                if (t - pt.second < Trail::kLife) {
                    r->points.push_back({pt.first, pt.second, pt.second - born < Missile::kBoostTime ? 1.0f : 0.6f});
                }
            }
            if (flying) {
                r->head = Trail::Point{nowPos, t, t - born < Missile::kBoostTime ? 1.0f : 0.6f};
            }
            if (!r->points.empty()) g.trails.push_back(r);
            if (m && flying) g.missiles.push_back(std::move(m));
        };

        for (const auto& x : log.tracks) {
            if (x->kind != FlightLog::Track::Kind::Missile || x.get() == missile_->track.get()) continue;
            float endT = x->end.has_value() ? *x->end : t;
            if (x->born > t || t - endT >= Trail::kLife) continue;
            bool flying = t < (x->end.has_value() ? *x->end : std::numeric_limits<float>::infinity());
            V3 nowPos = x->pos(t).value_or(x->points.back());
            V3 beforePos = x->pos(std::max(x->born, t - 0.1f)).value_or(nowPos);
            size_t count = std::min(x->points.size(), static_cast<size_t>((t - x->born) / FlightLog::kTrackStep) + 1);
            auto m = std::make_shared<Missile>(site, site->pos + V3{0.0f, 100.0f, 0.0f});
            m->pos = nowPos;
            m->prevPos = nowPos;
            m->vel = distance(nowPos, beforePos) > 0.5f ? (nowPos - beforePos) * 10.0f : V3{0.0f, 45.0f, 0.0f};
            m->age = t - x->born;
            std::vector<std::pair<V3, float>> pts;
            pts.reserve(count);
            for (size_t i = 0; i < count; ++i) {
                pts.emplace_back(x->points[i], x->born + static_cast<float>(i) * FlightLog::kTrackStep);
            }
            addTrack(std::move(m), nowPos, pts, x->born, flying);
        }

        if (launched()) {
            auto s = shot();
            auto m = std::make_shared<Missile>(site, site->pos + V3{0.0f, 100.0f, 0.0f});
            m->pos = s.pos;
            m->prevPos = s.pos;
            m->vel = s.vel;
            m->age = t - launch;
            std::vector<std::pair<V3, float>> pts;
            for (const auto& fp : missile_->path) {
                if (fp.t < t) pts.emplace_back(fp.pos - normalize(fp.vel) * 4.0f, fp.t);
            }
            addTrack(std::move(m), s.pos - normalize(s.vel) * 4.0f, pts, launch, !struck());
        }
    }
};

} // namespace dws

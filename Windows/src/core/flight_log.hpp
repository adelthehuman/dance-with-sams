#pragma once

#include <vector>
#include <unordered_map>
#include <string>
#include <memory>
#include <optional>
#include <algorithm>
#include <utility>
#include <limits>
#include "math.hpp"
#include "aircraft.hpp"
#include "strike.hpp"

namespace dws {

class FlightLog {
public:
    static constexpr float kJetStep = 0.1f;
    static constexpr float kTrackStep = 0.2f;
    static constexpr float kCiwsRoundLife = 4.2f;

    struct Sample {
        V3 pos;
        Quat rot;
        float speed = 0.0f;
    };

    class Track {
    public:
        enum class Kind { Missile, Bomb };
        Kind kind;
        float born;
        std::vector<V3> points;
        std::optional<float> end;
        bool hit = false;
        std::optional<float> lit;

        Track(Kind k, float t, const V3& p)
            : kind(k), born(t), points{p}, lit(k == Kind::Missile ? std::optional<float>(t) : std::nullopt) {}

        std::optional<V3> pos(float t) const {
            float limit = end.has_value() ? *end : std::numeric_limits<float>::infinity();
            if (t < born || t > limit) return std::nullopt;
            float f = (t - born) / kTrackStep;
            int i = static_cast<int>(f);
            if (i + 1 >= static_cast<int>(points.size())) {
                if (points.empty()) return std::nullopt;
                return points.back();
            }
            return points[i] + (points[i + 1] - points[i]) * (f - static_cast<float>(i));
        }
    };

    struct Blast { float t; V3 pos; float size; };
    struct Fireball { V3 pos; float radius; float fade; };
    struct Bang { float level; float pitch; float far; };
    struct Shot { float t; V3 pos; V3 vel; bool orange; };
    struct LiveRound { V3 pos; V3 vel; float age; bool orange; };
    struct Note { float t; std::string text; };

    std::vector<Sample> jet;
    std::vector<std::shared_ptr<Track>> tracks;
    std::vector<Blast> blasts;
    std::vector<Shot> shots;
    std::vector<Note> notes;
    std::unordered_map<int, float> structureLost;
    std::unordered_map<int, float> siteLost;
    std::unordered_map<int, float> gunLost;
    float length = 0.0f;

    std::optional<Fireball> fireball(float t, float linger) const {
        const Blast* b = nullptr;
        for (auto it = blasts.rbegin(); it != blasts.rend(); ++it) {
            if (it->size >= 900.0f && it->t <= t) { b = &(*it); break; }
        }
        if (!b) return std::nullopt;
        Shock wave(b->pos, b->t, true);
        float full = Shock::reachTime();
        float fade = (t - b->t - full) / linger;
        if (fade >= 1.0f) return std::nullopt;
        return Fireball{b->pos, std::min(wave.radius(t), Shock::kSafeRadius), std::max(0.0f, fade)};
    }

    std::vector<Bang> bangs(float a, float b, const V3& ear, int most = 3) const {
        std::vector<Bang> out;
        if (b <= a) return out;
        for (const auto& x : blasts) {
            if (x.t <= a || x.t > b || x.size <= 5.0f) continue;
            float d = distance(x.pos, ear);
            if (x.size >= 900.0f) {
                out.push_back({2.4f, 0.34f, 800.0f});
            } else {
                float loud = x.size >= 40.0f ? 1.0f : (x.size >= 20.0f ? 0.8f : 0.55f);
                out.push_back({loud / (1.0f + d / 7000.0f), 1.0f, d / 4.0f});
            }
        }
        std::sort(out.begin(), out.end(), [](const Bang& x, const Bang& y) { return x.level > y.level; });
        if (static_cast<int>(out.size()) > most) out.resize(static_cast<size_t>(most));
        return out;
    }

    std::vector<LiveRound> gunfire(float t) const {
        auto firstAfter = [&](float x) -> size_t {
            size_t a = 0, b = shots.size();
            while (a < b) {
                size_t m = (a + b) / 2;
                if (shots[m].t > x) b = m;
                else a = m + 1;
            }
            return a;
        };
        size_t lo = firstAfter(t - kCiwsRoundLife);
        size_t hi = firstAfter(t);
        std::vector<LiveRound> out;
        out.reserve(hi > lo ? hi - lo : 0);
        for (size_t i = lo; i < hi; ++i) {
            const auto& s = shots[i];
            float a = t - s.t;
            out.push_back({
                s.pos + s.vel * a - V3{0.0f, 0.5f * kGravity * a * a, 0.0f},
                s.vel - V3{0.0f, kGravity * a, 0.0f},
                a,
                s.orange
            });
        }
        return out;
    }

    void record(float t, const Aircraft& j) {
        length = t;
        while (j.alive && static_cast<float>(jet.size()) * kJetStep <= t) {
            jet.push_back({j.pos, j.rot, j.speed()});
        }
    }

    std::shared_ptr<Track> begin(Track::Kind k, float t, const V3& p) {
        auto n = std::make_shared<Track>(k, t, p);
        tracks.push_back(n);
        return n;
    }

    void extend(const std::shared_ptr<Track>& k, float t, const V3& p) {
        if (static_cast<float>(k->points.size()) * kTrackStep <= t - k->born) {
            k->points.push_back(p);
        }
    }

    void finish(const std::shared_ptr<Track>& k, float t, const V3& p, bool hit = false) {
        k->points.push_back(p);
        k->end = t;
        k->hit = hit;
    }

    void note(float t, const std::string& s) {
        notes.push_back({t, s});
    }

    std::optional<Sample> sample(float t) const {
        if (jet.empty()) return std::nullopt;
        float f = std::max(0.0f, t / kJetStep);
        int lastIdx = static_cast<int>(jet.size()) - 1;
        int i = std::min(static_cast<int>(f), lastIdx);
        int k = std::min(i + 1, lastIdx);
        float u = std::min(1.0f, f - static_cast<float>(i));
        return Sample{
            jet[i].pos + (jet[k].pos - jet[i].pos) * u,
            slerp(jet[i].rot, jet[k].rot, u),
            jet[i].speed
        };
    }

    float jetEnd() const {
        return static_cast<float>(std::max(0, static_cast<int>(jet.size()) - 1)) * kJetStep;
    }

    std::pair<V3, float> extent() const {
        if (jet.empty()) return {V3{}, 5000.0f};
        V3 lo = jet.front().pos;
        V3 hi = lo;
        for (const auto& s : jet) {
            lo = vmin(lo, s.pos);
            hi = vmax(hi, s.pos);
        }
        return {(lo + hi) * 0.5f, std::max(2500.0f, flatLength(hi - lo) * 0.5f)};
    }
};

} // namespace dws

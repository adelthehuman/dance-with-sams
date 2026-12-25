#pragma once

#include <vector>
#include <unordered_map>
#include <string>
#include <memory>
#include <optional>
#include <algorithm>
#include <utility>
#include "math.hpp"
#include "aircraft.hpp"

namespace dws {

class FlightLog {
public:
    static constexpr float kJetStep = 0.1f;
    static constexpr float kTrackStep = 0.2f;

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

        Track(Kind k, float t, const V3& p) : kind(k), born(t), points{p} {}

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
    struct Note { float t; std::string text; };

    std::vector<Sample> jet;
    std::vector<std::shared_ptr<Track>> tracks;
    std::vector<Blast> blasts;
    std::vector<Note> notes;
    std::unordered_map<int, float> structureLost;
    std::unordered_map<int, float> siteLost;
    std::unordered_map<int, float> gunLost;
    float length = 0.0f;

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

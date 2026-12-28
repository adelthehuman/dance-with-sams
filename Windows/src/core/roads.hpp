#pragma once

#include <vector>
#include <memory>
#include <cmath>
#include <limits>
#include <algorithm>
#include <utility>
#include "math.hpp"
#include "terrain.hpp"

namespace dws {

// A road or sea lane across the map, as a smooth line that can be looked up by distance travelled.
class Lane {
public:
    std::vector<V2> points;
    float length = 0.0f;

    explicit Lane(std::vector<V2> p) : points(std::move(p)) {
        run_.push_back(0.0f);
        for (size_t i = 1; i < points.size(); ++i) {
            run_.push_back(run_[i - 1] + distance(points[i], points[i - 1]));
        }
        length = run_.empty() ? 0.0f : run_.back();
    }

    V2 at(float s) const {
        if (points.size() <= 1) return points.empty() ? V2{} : points.front();
        s = clampf(s, 0.0f, length);
        size_t a = 0, b = points.size() - 1;
        while (b - a > 1) {
            size_t m = (a + b) / 2;
            if (run_[m] <= s) a = m;
            else b = m;
        }
        float denom = std::max(run_[b] - run_[a], 1e-3f);
        return points[a] + (points[b] - points[a]) * ((s - run_[a]) / denom);
    }

private:
    std::vector<float> run_;
};

// A journey along a lane at steady speed, so that position depends only on time.
struct Route {
    static constexpr float kLead = 60.0f;

    std::shared_ptr<Lane> lane;
    float speed = 0.0f;
    float deadline = 1.0f;
    float stop = 0.0f;
    float lag = 0.0f;
    V3 end{};

    Route() = default;
    Route(std::shared_ptr<Lane> lane_, const V3& end_, float stop_, float deadline_)
        : lane(std::move(lane_)), deadline(deadline_), stop(stop_), end(end_) {
        float len = lane ? lane->length : 0.0f;
        speed = (len - stop - kLead) / std::max(deadline, 1e-3f);
    }

    float travelled(float t) const {
        float len = lane ? lane->length : 0.0f;
        return len - stop - speed * std::max(deadline - t, 0.0f) - lag;
    }

    float toGo(float t) const {
        return speed * std::max(deadline - t, 0.0f);
    }

    struct Pose { float x, z, yaw; };
    Pose at(float t) const {
        if (!lane) return {end.x, end.z, 0.0f};
        float s = travelled(t);
        V2 p = lane->at(s);
        V2 d = lane->at(s + 9.0f) - lane->at(s - 9.0f);
        return {p.x, p.y, std::atan2(d.x, -d.y)};
    }
};

// Finds ways across a finished map: gentle dry ground for vehicles, streets in the city, deep water for ships.
class Pathfinder {
public:
    static constexpr int kReach = 48;
    static constexpr int kSide = kReach * 2 + 1;

    struct KeepOut {
        V2 at;
        float r;
    };

    Pathfinder(const Terrain& t, std::vector<KeepOut> keepOut)
        : t_(t), sea_(t.map == MapKind::Ocean), town_(t.map == MapKind::City), keepOut_(std::move(keepOut)) {
        open_.assign(kSide * kSide, false);
        for (int k = 0; k < kSide * kSide; ++k) {
            V2 p = point(k);
            bool ok = fits(t_, p, sea_);
            if (ok) {
                for (const auto& ko : keepOut_) {
                    if (distance(ko.at, p) < ko.r) { ok = false; break; }
                }
            }
            open_[k] = ok;
        }
    }

    void flood(const V2& end) {
        const int n = kSide;
        const float c = Terrain::kCell;
        const float inf = std::numeric_limits<float>::infinity();
        cost_.assign(n * n, inf);
        run_.assign(n * n, inf);
        parent_.assign(n * n, -1);

        int i = static_cast<int>(std::lround(end.x / c)) + kReach;
        int j = static_cast<int>(std::lround(end.y / c)) + kReach;
        if (i < 0 || j < 0 || i >= n || j >= n) return;

        Heap heap;
        int first = j * n + i;
        cost_[first] = 0.0f;
        run_[first] = distance(point(first), end);
        heap.push(0.0f, first);

        while (!heap.empty()) {
            auto [d, k] = heap.pop();
            if (d > cost_[k]) continue;
            V2 p = point(k);
            int x = k % n, y = k / n;
            float h = t_.height(p.x, p.y);
            bool streets = inTown(p);
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    if (dx == 0 && dy == 0) continue;
                    int u = x + dx, v = y + dy;
                    if (u < 0 || v < 0 || u >= n || v >= n) continue;
                    int m = v * n + u;
                    if (!open_[m]) continue;
                    V2 q = point(m);
                    float len = distance(p, q);
                    if (dx != 0 && dy != 0 && (streets || inTown(q))) continue;
                    float w = len;
                    if (!sea_) {
                        float hq = t_.height(q.x, q.y);
                        float mid = t_.height((p.x + q.x) * 0.5f, (p.y + q.y) * 0.5f);
                        float slope = std::max(std::fabs(mid - h), std::fabs(hq - mid)) / (len * 0.5f);
                        if (slope > 0.45f || mid < 4.0f) continue;
                        float sr = slope / 0.12f;
                        w *= 1.0f + sr * sr;
                        if (streets) {
                            if (((dx == 0 ? x : y) % 3) != 0) w *= 1.5f;
                        } else {
                            w *= 0.8f + Terrain::noise(q.x / 900.0f + 40.0f, q.y / 900.0f + 9.0f);
                        }
                    }
                    if (d + w < cost_[m]) {
                        cost_[m] = d + w;
                        parent_[m] = static_cast<int32_t>(k);
                        run_[m] = run_[k] + len;
                        heap.push(d + w, m);
                    }
                }
            }
        }
    }

    std::vector<V2> starts(float minLen, float maxLen, float radius) const {
        std::vector<int> near;
        for (int k = 0; k < static_cast<int>(run_.size()); ++k) {
            if (std::isfinite(run_[k]) && length(point(k)) < radius) near.push_back(k);
        }
        std::vector<V2> fit;
        for (int k : near) {
            if (run_[k] >= minLen && run_[k] <= maxLen) fit.push_back(point(k));
        }
        if (!fit.empty()) return fit;
        std::vector<int> below;
        for (int k : near) if (run_[k] < minLen) below.push_back(k);
        std::sort(below.begin(), below.end(), [&](int a, int b) { return run_[a] > run_[b]; });
        if (below.size() > 30) below.resize(30);
        for (int k : below) fit.push_back(point(k));
        return fit;
    }

    std::shared_ptr<Lane> lane(const V2& start, const V2& end) const {
        const int n = kSide;
        int sx = static_cast<int>(std::lround(start.x / Terrain::kCell)) + kReach;
        int sy = static_cast<int>(std::lround(start.y / Terrain::kCell)) + kReach;
        int k = clampi(sy, 0, n - 1) * n + clampi(sx, 0, n - 1);
        std::vector<V2> raw;
        raw.push_back(point(k));
        while (parent_[k] >= 0) {
            k = parent_[k];
            raw.push_back(point(k));
        }
        if (raw.size() > 1) raw.pop_back();
        if (inTown(end) && !raw.empty() && !lit(raw.back(), end)) {
            raw.push_back(point(k));
        }
        raw.push_back(end);

        // Straighten: skip corners wherever the direct line is just as good.
        std::vector<V2> legs;
        legs.push_back(raw[0]);
        int i = 0;
        int rawLast = static_cast<int>(raw.size()) - 1;
        while (i < rawLast) {
            int j = i + 1;
            int maxM = std::min(rawLast, i + (sea_ ? 40 : 9));
            for (int m = maxM; m > i + 1; --m) {
                if (clear(raw[i], raw[m])) { j = m; break; }
            }
            legs.push_back(raw[j]);
            i = j;
        }

        std::vector<V2> out;
        out.push_back(legs[0]);
        if (legs.size() > 2) {
            for (size_t idx = 1; idx + 1 < legs.size(); ++idx) {
                V2 a = legs[idx - 1], b = legs[idx], c = legs[idx + 1];
                V2 u = b - a, v = c - b;
                float lu = length(u), lv = length(v);
                if (lu <= 1.0f || lv <= 1.0f) continue;
                float r = std::min({inTown(b) ? 26.0f : (sea_ ? 700.0f : 90.0f), lu * 0.48f, lv * 0.48f});
                V2 p = b - (u / lu) * r;
                V2 q = b + (v / lv) * r;
                if (dot(u / lu, v / lv) > 0.999f) continue;
                for (int s = 0; s <= 8; ++s) {
                    float f = static_cast<float>(s) / 8.0f;
                    float omf = 1.0f - f;
                    out.push_back(p * (omf * omf) + b * (2.0f * f * omf) + q * (f * f));
                }
            }
        }
        out.push_back(legs.back());
        return std::make_shared<Lane>(std::move(out));
    }

private:
    const Terrain& t_;
    bool sea_ = false;
    bool town_ = false;
    std::vector<bool> open_;
    std::vector<KeepOut> keepOut_;
    std::vector<float> cost_;
    std::vector<int32_t> parent_;
    std::vector<float> run_;

    static int clampi(int v, int a, int b) { return v < a ? a : (v > b ? b : v); }

    static V2 point(int k) {
        return {static_cast<float>(k % kSide - kReach) * Terrain::kCell,
                static_cast<float>(k / kSide - kReach) * Terrain::kCell};
    }

    static bool fits(const Terrain& t, const V2& p, bool sea) {
        if (p.y > 9000.0f) return false;
        if (!sea) return t.height(p.x, p.y) > 5.0f;
        for (int k = 0; k < 8; ++k) {
            float a = static_cast<float>(k) * kPi * 0.25f;
            if (t.height(p.x + std::cos(a) * 170.0f, p.y + std::sin(a) * 170.0f) > -5.0f) return false;
        }
        return t.height(p.x, p.y) < -6.0f;
    }

    bool inTown(const V2& p) const {
        return town_ && length(p) < Terrain::kCityRadius + 250.0f;
    }

    bool clear(const V2& a, const V2& b) const {
        float d = distance(a, b);
        int n = std::max(2, static_cast<int>(d / 40.0f));
        float step = d / static_cast<float>(n);
        if (inTown(a) || inTown(b)) {
            return (std::fabs(a.x - b.x) < 1.0f || std::fabs(a.y - b.y) < 1.0f) ? straight(a, b) : false;
        }
        float last = t_.height(a.x, a.y);
        for (int k = 1; k <= n; ++k) {
            V2 p = a + (b - a) * (static_cast<float>(k) / static_cast<float>(n));
            float h = t_.height(p.x, p.y);
            if (inTown(p) || !fits(t_, p, sea_)) return false;
            for (const auto& ko : keepOut_) {
                if (distance(ko.at, p) < ko.r) return false;
            }
            if (!sea_ && std::fabs(h - last) / step > 0.2f) return false;
            last = h;
        }
        return true;
    }

    bool lit(const V2& a, const V2& b) const {
        V2 d = b - a;
        float l = std::max(length(d), 1.0f);
        V2 side{-d.y / l * 14.0f, d.x / l * 14.0f};
        int n = std::max(1, static_cast<int>(l / 10.0f));
        for (int k = 0; k <= n; ++k) {
            V2 p = a + d * (static_cast<float>(k) / static_cast<float>(n));
            V2 pts[3] = {p, p + side, p - side};
            for (const auto& q : pts) {
                if (t_.surface(q.x, q.y) > t_.height(q.x, q.y) + 0.1f) return false;
            }
        }
        return true;
    }

    bool straight(const V2& a, const V2& b) const {
        float d = distance(a, b);
        int n = std::max(1, static_cast<int>(std::lround(d / 25.0f)));
        for (int k = 0; k <= n; ++k) {
            V2 p = a + (b - a) * (static_cast<float>(k) / static_cast<float>(n));
            if (t_.surface(p.x, p.y) > t_.height(p.x, p.y) + 0.1f) return false;
            for (const auto& ko : keepOut_) {
                if (distance(ko.at, p) < ko.r) return false;
            }
        }
        return true;
    }

    struct Heap {
        std::vector<std::pair<float, int>> a;
        bool empty() const { return a.empty(); }
        void push(float d, int k) {
            a.emplace_back(d, k);
            size_t i = a.size() - 1;
            while (i > 0 && a[(i - 1) / 2].first > a[i].first) {
                std::swap(a[i], a[(i - 1) / 2]);
                i = (i - 1) / 2;
            }
        }
        std::pair<float, int> pop() {
            auto top = a.front();
            auto e = a.back();
            a.pop_back();
            if (a.empty()) return top;
            a[0] = e;
            size_t i = 0;
            while (true) {
                size_t m = i;
                size_t l = 2 * i + 1, r = 2 * i + 2;
                if (l < a.size() && a[l].first < a[m].first) m = l;
                if (r < a.size() && a[r].first < a[m].first) m = r;
                if (m == i) return top;
                std::swap(a[i], a[m]);
                i = m;
            }
        }
    };
};

} // namespace dws

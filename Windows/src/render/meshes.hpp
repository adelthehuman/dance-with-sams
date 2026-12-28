#pragma once

#include <vector>
#include <array>
#include <optional>
#include <unordered_set>
#include <cmath>
#include <algorithm>
#include "../core/math.hpp"
#include "../core/game.hpp"
#include "textures.hpp"

namespace dws {

struct Vertex {
    float px, py, pz, nx, ny, nz, u, v, r, g, b, a, layer;
    Vertex() = default;
    Vertex(const V3& p, const V3& n, const V2& uv, const V4& c, Tex t)
        : px(p.x), py(p.y), pz(p.z), nx(n.x), ny(n.y), nz(n.z),
          u(uv.x), v(uv.y), r(c.x), g(c.y), b(c.z), a(c.w),
          layer(static_cast<float>(static_cast<int>(t))) {}
};

struct Builder {
    std::vector<Vertex> v;

    void tri(const V3& a, const V3& b, const V3& c, const V3& col, Tex t,
             std::array<V2, 3> uv = {V2{0, 0}, V2{1, 0}, V2{1, 1}},
             std::optional<V3> out = std::nullopt) {
        V3 n = cross(b - a, c - a);
        float l = length(n);
        if (l <= 1e-7f) return;
        n /= l;
        if (out.has_value() && dot(n, *out) < 0.0f) n = -n;
        V4 k{col.x, col.y, col.z, 1.0f};
        v.emplace_back(a, n, uv[0], k, t);
        v.emplace_back(b, n, uv[1], k, t);
        v.emplace_back(c, n, uv[2], k, t);
    }

    void quad(const V3& a, const V3& b, const V3& c, const V3& d, const V3& col, Tex t,
              V2 rep = {1.0f, 1.0f}, std::optional<V3> out = std::nullopt) {
        tri(a, b, c, col, t, {V2{0, 0}, V2{rep.x, 0}, rep}, out);
        tri(a, c, d, col, t, {V2{0, 0}, rep, V2{0, rep.y}}, out);
    }

    void box(const V3& c, const V3& h, const V3& col, Tex t,
             std::optional<Tex> top = std::nullopt, std::optional<V3> lid = std::nullopt,
             float tile = 8.0f, std::optional<Quat> rot = std::nullopt) {
        auto p = [&](float x, float y, float z) -> V3 {
            V3 o = V3{x, y, z} * h;
            return c + (rot ? rot->act(o) : o);
        };
        auto d = [&](const V3& o) -> V3 { return rot ? rot->act(o) : o; };
        V3 s = h * (2.0f / tile);
        quad(p(-1, 1, 1),  p(1, 1, 1),  p(1, -1, 1),  p(-1, -1, 1),  col, t, {s.x, s.y}, d({0, 0, 1}));
        quad(p(-1, 1, -1), p(1, 1, -1), p(1, -1, -1), p(-1, -1, -1), col, t, {s.x, s.y}, d({0, 0, -1}));
        quad(p(-1, 1, -1), p(-1, 1, 1), p(-1, -1, 1), p(-1, -1, -1), col, t, {s.z, s.y}, d({-1, 0, 0}));
        quad(p(1, 1, -1),  p(1, 1, 1),  p(1, -1, 1),  p(1, -1, -1),  col, t, {s.z, s.y}, d({1, 0, 0}));
        quad(p(-1, 1, -1), p(1, 1, -1), p(1, 1, 1),   p(-1, 1, 1),   lid ? *lid : col, top ? *top : t, {s.x, s.z}, d({0, 1, 0}));
        quad(p(-1, -1, -1),p(1, -1, -1),p(1, -1, 1),  p(-1, -1, 1),  col, t, {s.x, s.z}, d({0, -1, 0}));
    }

    void loft(const std::vector<V4>& rings, int n, const V3& col, Tex t, float x = 0.0f, std::optional<V3> cap = std::nullopt) {
        auto p = [&](const V4& r, int k) -> V3 {
            float a = (static_cast<float>(k) + 0.5f) / static_cast<float>(n) * 2.0f * kPi;
            return {x + std::sin(a) * r.y, r.w + std::cos(a) * r.z, r.x};
        };
        for (size_t i = 0; i + 1 < rings.size(); ++i) {
            for (int k = 0; k < n; ++k) {
                V3 a = p(rings[i], k), b = p(rings[i], k + 1), c = p(rings[i + 1], k + 1), d = p(rings[i + 1], k);
                V3 mid = (a + b + c + d) * 0.25f;
                quad(a, b, c, d, col, t, {0.5f, std::fabs(rings[i + 1].x - rings[i].x) / 5.0f},
                     mid - V3{x, (rings[i].w + rings[i + 1].w) * 0.5f, mid.z});
            }
        }
        if (cap.has_value() && !rings.empty()) {
            const V4& r = rings.back();
            for (int k = 0; k < n; ++k) {
                tri({x, r.w, r.x}, p(r, k), p(r, k + 1), *cap, Tex::Plain, {V2{0, 0}, V2{1, 0}, V2{1, 1}}, V3{0, 0, 1});
            }
        }
    }

    void plate(const V3& a, const V3& b, const V3& c, const V3& d, float th, const V3& col, Tex t) {
        V3 n = normalize(cross(c - a, d - b)) * th;
        quad(a + n, b + n, c + n, d + n, col, t, {1, 1}, n);
        quad(a - n, b - n, c - n, d - n, col * 0.9f, t, {1, 1}, -n);
    }
};

namespace Models {
    constexpr V3 kWingPivot{2.1f, 0.16f, 0.7f};

    inline Builder jet() {
        Builder b;
        V3 grey{0.62f, 0.66f, 0.72f}, dark{0.42f, 0.46f, 0.53f}, black{0.05f, 0.05f, 0.06f};
        b.loft({{-9.6f, 0.03f, 0.03f, -0.12f}, {-7.6f, 0.4f, 0.42f, -0.02f}, {-5.6f, 0.62f, 0.74f, 0.06f},
                {-3.0f, 0.74f, 0.92f, 0.12f}, {0.0f, 0.78f, 0.8f, 0.14f}, {4.0f, 0.6f, 0.46f, 0.16f}, {7.4f, 0.42f, 0.16f, 0.16f}},
               8, grey, Tex::Camo, 0.0f, V3{0.2f, 0.2f, 0.22f});
        b.loft({{-7.2f, 0.05f, 0.05f, 0.42f}, {-6.0f, 0.4f, 0.5f, 0.62f}, {-4.3f, 0.48f, 0.66f, 0.74f},
                {-2.4f, 0.42f, 0.52f, 0.74f}, {-0.8f, 0.14f, 0.14f, 0.8f}},
               6, {0.16f, 0.24f, 0.34f}, Tex::Plain);
        b.box({0, 0.12f, 2.6f}, {1.5f, 0.24f, 4.4f}, grey, Tex::Camo, std::nullopt, std::nullopt, 5.0f);
        for (float s : {-1.0f, 1.0f}) {
            b.box({s * 1.45f, -0.32f, -0.6f}, {0.56f, 0.6f, 2.7f}, dark, Tex::Panel, std::nullopt, std::nullopt, 3.0f);
            b.quad({s * 1.45f - 0.48f, 0.2f, -3.32f}, {s * 1.45f + 0.48f, 0.2f, -3.32f},
                   {s * 1.45f + 0.48f, -0.86f, -3.32f}, {s * 1.45f - 0.48f, -0.86f, -3.32f}, black, Tex::Plain, {1, 1}, V3{0, 0, -1});
            b.loft({{1.8f, 0.6f, 0.64f, -0.3f}, {5.0f, 0.66f, 0.66f, -0.22f}, {7.0f, 0.58f, 0.58f, -0.18f}, {8.0f, 0.46f, 0.46f, -0.16f}},
                   8, dark, Tex::Panel, s * 1.45f, V3{0.12f, 0.1f, 0.1f});
            b.plate({s * 0.7f, 0.22f, -4.9f}, {s * 2.6f, 0.16f, -0.9f}, {s * 2.6f, 0.16f, 2.5f}, {s * 0.7f, 0.22f, 2.9f}, 0.13f, grey, Tex::Camo);
            b.plate({s * 1.9f, -0.05f, 5.1f}, {s * 4.4f, -0.12f, 7.5f}, {s * 4.4f, -0.12f, 8.6f}, {s * 1.9f, -0.05f, 8.1f}, 0.06f, dark, Tex::Camo);
            b.plate({s * 1.45f, 0.3f, 3.7f}, {s * 1.78f, 3.2f, 6.6f}, {s * 1.78f, 3.2f, 7.7f}, {s * 1.45f, 0.3f, 7.5f}, 0.07f, dark, Tex::Camo);
            b.plate({s * 1.5f, -0.8f, 4.9f}, {s * 1.75f, -1.5f, 5.7f}, {s * 1.75f, -1.5f, 6.5f}, {s * 1.5f, -0.8f, 6.7f}, 0.04f, dark, Tex::Camo);
        }
        return b;
    }

    inline Builder ghost() {
        Builder b;
        V3 grey{0.47f, 0.51f, 0.57f}, dark{0.34f, 0.37f, 0.43f}, black{0.05f, 0.05f, 0.06f};
        b.loft({{-9.4f, 0.03f, 0.03f, 0.0f}, {-7.4f, 0.55f, 0.36f, 0.02f}, {-5.4f, 0.92f, 0.6f, 0.1f},
                {-3.0f, 1.3f, 0.72f, 0.12f}, {1.5f, 1.9f, 0.62f, 0.08f}, {5.6f, 1.75f, 0.42f, 0.06f}, {7.6f, 1.5f, 0.3f, 0.04f}},
               6, grey, Tex::Panel, 0.0f, V3{0.14f, 0.13f, 0.13f});
        b.loft({{-7.1f, 0.05f, 0.05f, 0.4f}, {-6.0f, 0.42f, 0.46f, 0.56f}, {-4.4f, 0.5f, 0.6f, 0.68f}, {-2.3f, 0.2f, 0.2f, 0.78f}},
               6, {0.4f, 0.33f, 0.16f}, Tex::Plain);
        for (float s : {-1.0f, 1.0f}) {
            b.box({s * 1.5f, -0.18f, -1.4f}, {0.5f, 0.5f, 2.2f}, dark, Tex::Panel, std::nullopt, std::nullopt, 4.0f);
            b.quad({s * 1.02f, 0.3f, -3.62f}, {s * 1.98f, 0.3f, -3.62f},
                   {s * 1.98f, -0.66f, -3.62f}, {s * 1.02f, -0.66f, -3.62f}, black, Tex::Plain, {1, 1}, V3{0, 0, -1});
            b.plate({s * 1.4f, 0.05f, -2.6f}, {s * 6.6f, -0.02f, 2.3f}, {s * 6.6f, -0.02f, 3.5f}, {s * 1.4f, 0.05f, 4.9f}, 0.1f, grey, Tex::Panel);
            b.plate({s * 1.5f, 0.02f, 4.9f}, {s * 4.3f, -0.05f, 6.9f}, {s * 4.1f, -0.05f, 8.1f}, {s * 1.5f, 0.02f, 8.4f}, 0.07f, dark, Tex::Panel);
            b.plate({s * 1.5f, 0.35f, 3.3f}, {s * 3.0f, 2.7f, 5.3f}, {s * 3.0f, 2.7f, 6.9f}, {s * 1.5f, 0.35f, 6.6f}, 0.08f, dark, Tex::Panel);
            b.box({s * 0.75f, 0.04f, 7.7f}, {0.55f, 0.26f, 0.7f}, {0.2f, 0.19f, 0.19f}, Tex::Plain);
        }
        return b;
    }

    inline Builder bayDoor(float s) {
        Builder b;
        b.plate({0, 0, -2.2f}, {-s * 0.62f, 0, -2.0f}, {-s * 0.62f, 0, 2.0f}, {0, 0, 2.2f}, 0.03f, {0.8f, 0.8f, 0.78f}, Tex::Panel);
        return b;
    }

    inline Builder wing(float s) {
        Builder b;
        b.plate({0, 0, -1.25f}, {s * 6.2f, -0.06f, 0.95f}, {s * 6.2f, -0.06f, 1.95f}, {0, 0, 1.75f}, 0.08f, {0.6f, 0.64f, 0.7f}, Tex::Camo);
        return b;
    }

    inline Builder brakePanel() {
        Builder b;
        b.plate({-0.55f, 0, 0}, {0.55f, 0, 0}, {0.45f, 0, 2.0f}, {-0.45f, 0, 2.0f}, 0.05f, {0.75f, 0.3f, 0.24f}, Tex::Panel);
        return b;
    }

    inline Builder bomb() {
        Builder b;
        b.loft({{-1.3f, 0.03f, 0.03f, 0}, {-0.8f, 0.22f, 0.22f, 0}, {0.4f, 0.22f, 0.22f, 0}, {1.2f, 0.08f, 0.08f, 0}}, 6, {0.32f, 0.38f, 0.24f}, Tex::Plain);
        b.plate({-0.35f, 0, 0.8f}, {0.35f, 0, 0.8f}, {0.35f, 0, 1.3f}, {-0.35f, 0, 1.3f}, 0.02f, {0.28f, 0.33f, 0.2f}, Tex::Plain);
        b.plate({0, -0.35f, 0.8f}, {0, 0.35f, 0.8f}, {0, 0.35f, 1.3f}, {0, -0.35f, 1.3f}, 0.02f, {0.28f, 0.33f, 0.2f}, Tex::Plain);
        return b;
    }

    inline Builder missile() {
        Builder b;
        b.loft({{-3.2f, 0.02f, 0.02f, 0}, {-2.2f, 0.2f, 0.2f, 0}, {2.8f, 0.2f, 0.2f, 0}}, 6, {0.92f, 0.92f, 0.9f}, Tex::Plain, 0.0f, V3{0.2f, 0.1f, 0.05f});
        for (float z : {-0.4f, 2.1f}) {
            b.plate({-0.8f, 0, z + 0.5f}, {0, 0, z - 0.3f}, {0.8f, 0, z + 0.5f}, {0, 0, z + 0.6f}, 0.02f, {0.75f, 0.2f, 0.15f}, Tex::Plain);
            b.plate({0, -0.8f, z + 0.5f}, {0, 0, z - 0.3f}, {0, 0.8f, z + 0.5f}, {0, 0, z + 0.6f}, 0.02f, {0.75f, 0.2f, 0.15f}, Tex::Plain);
        }
        return b;
    }

    inline Builder samBase(bool dead) {
        Builder b;
        V3 c = dead ? V3{0.16f, 0.14f, 0.13f} : V3{0.42f, 0.47f, 0.28f};
        b.box({0, 1.6f, 0}, {2.2f, 1.0f, 5.0f}, c, Tex::Camo, std::nullopt, std::nullopt, 6.0f);
        b.box({-2.1f, 0.8f, 0}, {0.5f, 0.8f, 5.0f}, c * 0.5f, Tex::Panel, std::nullopt, std::nullopt, 3.0f);
        b.box({2.1f, 0.8f, 0}, {0.5f, 0.8f, 5.0f}, c * 0.5f, Tex::Panel, std::nullopt, std::nullopt, 3.0f);
        b.box({13, 2, 0}, {2, 2, 4}, c * 1.05f, Tex::Camo, std::nullopt, std::nullopt, 6.0f);
        if (!dead) b.box({13, 5.5f, 0}, {0.35f, 2.0f, 0.35f}, c * 0.8f, Tex::Plain);
        const std::pair<float, float> berms[4] = {{-9, -9}, {22, -9}, {22, 9}, {-9, 9}};
        for (auto [x, z] : berms) b.box({x, 0.9f, z}, {5, 0.9f, 1.3f}, {0.6f, 0.52f, 0.36f}, Tex::Sand, std::nullopt, std::nullopt, 4.0f);
        return b;
    }

    inline Builder gunBase() {
        Builder b;
        b.box({0, 0.8f, 0}, {1.9f, 0.8f, 1.9f}, {0.5f, 0.52f, 0.54f}, Tex::Panel, std::nullopt, std::nullopt, 4.0f);
        for (float x : {-1.25f, 1.25f}) b.box({x, 2.5f, 0.2f}, {0.22f, 1.1f, 0.7f}, {0.6f, 0.62f, 0.64f}, Tex::Plain);
        const float walls[4][4] = {{0, -5, 5, 0.9f}, {0, 5, 5, 0.9f}, {-5, 0, 0.9f, 5}, {5, 0, 0.9f, 5}};
        for (auto& w : walls) b.box({w[0], 0.7f, w[1]}, {w[2], 0.7f, w[3]}, {0.6f, 0.52f, 0.36f}, Tex::Sand, std::nullopt, std::nullopt, 4.0f);
        return b;
    }

    inline Builder gunBarrels() {
        Builder b;
        b.box({0, 0, 0.3f}, {0.85f, 0.6f, 1.2f}, {0.55f, 0.57f, 0.6f}, Tex::Panel, std::nullopt, std::nullopt, 3.0f);
        b.box({0, -0.9f, 0.2f}, {0.6f, 0.35f, 0.6f}, {0.4f, 0.42f, 0.45f}, Tex::Plain);
        b.loft({{-3.6f, 0.2f, 0.2f, 0}, {-3.3f, 0.26f, 0.26f, 0}, {-0.8f, 0.26f, 0.26f, 0}}, 6, {0.13f, 0.14f, 0.15f}, Tex::Plain, 0.0f, V3{0.05f, 0.05f, 0.05f});
        b.box({0, 1.7f, 0.3f}, {0.8f, 1.1f, 0.8f}, {0.93f, 0.94f, 0.95f}, Tex::Plain);
        b.box({0, 3.0f, 0.3f}, {0.55f, 0.25f, 0.55f}, {0.93f, 0.94f, 0.95f}, Tex::Plain);
        return b;
    }

    inline Builder samLauncher() {
        Builder b;
        b.box({0, -0.2f, 0}, {1.7f, 0.2f, 3.0f}, {0.3f, 0.33f, 0.22f}, Tex::Panel, std::nullopt, std::nullopt, 3.0f);
        return b;
    }

    inline Builder samDish() {
        Builder b;
        V3 c{0.72f, 0.74f, 0.66f};
        for (int k = 0; k < 8; ++k) {
            float a = static_cast<float>(k) / 8.0f * 2.0f * kPi;
            float e = static_cast<float>(k + 1) / 8.0f * 2.0f * kPi;
            b.tri({0, 0, 0.6f}, {std::sin(a) * 2.6f, std::cos(a) * 2.0f, -0.5f},
                  {std::sin(e) * 2.6f, std::cos(e) * 2.0f, -0.5f}, c, Tex::Plain);
        }
        b.box({0, 0, -1.2f}, {0.15f, 0.15f, 0.8f}, c * 0.5f, Tex::Plain);
        return b;
    }

    inline Builder structure(const Structure& s) {
        Builder b;
        V3 h = s.half;
        switch (s.kind) {
            case Structure::Kind::Bunker:
                b.box({0, h.y * 0.75f, 0}, {h.x, h.y * 0.75f, h.z}, {0.68f, 0.66f, 0.6f}, Tex::Windows, Tex::Concrete, std::nullopt, 24.0f);
                b.box({0, h.y * 1.75f, 0}, {h.x * 0.55f, h.y * 0.25f, h.z * 0.55f}, {0.6f, 0.58f, 0.52f}, Tex::Concrete, std::nullopt, std::nullopt, 14.0f);
                b.box({h.x * 0.75f, h.y * 1.6f, 0}, {3.0f, h.y * 0.1f + 1.0f, h.z * 0.7f}, {1, 1, 1}, Tex::Stripes, std::nullopt, std::nullopt, 16.0f);
                b.box({0, 4.5f, h.z + 0.6f}, {7, 4.5f, 0.6f}, {0.3f, 0.32f, 0.34f}, Tex::Panel, std::nullopt, std::nullopt, 7.0f);
                break;
            case Structure::Kind::Silo:
                b.loft({{0, h.x, h.x, 0}, {h.y * 1.6f, h.x, h.x, 0}, {h.y * 2.0f, h.x * 0.45f, h.x * 0.45f, 0}},
                       10, {0.8f, 0.79f, 0.74f}, Tex::Panel, 0.0f, V3{0.6f, 0.3f, 0.2f});
                for (auto& q : b.v) {
                    float py = q.py, pz = q.pz, ny = q.ny, nz = q.nz;
                    q.py = pz; q.pz = -py; q.ny = nz; q.nz = -ny;
                }
                break;
            case Structure::Kind::Ship: {
                V3 hull{0.42f, 0.46f, 0.52f}, deck{0.36f, 0.38f, 0.4f};
                float z = h.z, x = h.x;
                V3 bow{0, 11, -z}, bowLow{0, 0, -z + 14.0f};
                for (float side : {-1.0f, 1.0f}) {
                    b.quad({side * x, 9, -z * 0.5f}, {side * x, 9, z}, {side * x * 0.8f, -2, z}, {side * x * 0.8f, -2, -z * 0.45f}, hull, Tex::Panel, {6, 1}, V3{side, 0, 0});
                    b.quad(bow, {side * x, 9, -z * 0.5f}, {side * x * 0.8f, -2, -z * 0.45f}, bowLow, hull, Tex::Panel, {2, 1}, V3{side, 0, -0.3f});
                }
                b.quad({-x, 9, z}, {x, 9, z}, {x * 0.8f, -2, z}, {-x * 0.8f, -2, z}, hull, Tex::Panel, {1, 1}, V3{0, 0, 1});
                b.quad({-x, 9, -z * 0.5f}, {x, 9, -z * 0.5f}, {x, 9, z}, {-x, 9, z}, deck, Tex::Concrete, {1, 5}, V3{0, 1, 0});
                b.tri(bow, {-x, 9, -z * 0.5f}, {x, 9, -z * 0.5f}, deck, Tex::Concrete, {V2{0, 0}, V2{1, 0}, V2{1, 1}}, V3{0, 1, 0});
                b.box({0, 15, 8}, {10, 6, 22}, {0.58f, 0.61f, 0.66f}, Tex::Windows, std::nullopt, std::nullopt, 14.0f);
                b.box({0, 24, 0}, {7, 3.5f, 9}, {0.62f, 0.65f, 0.7f}, Tex::Windows, std::nullopt, std::nullopt, 14.0f);
                b.box({0, 31, 6}, {0.8f, 7, 0.8f}, {0.4f, 0.42f, 0.46f}, Tex::Plain);
                b.box({0, 23, 22}, {4, 5, 4}, {0.3f, 0.3f, 0.32f}, Tex::Panel, std::nullopt, std::nullopt, 8.0f);
                b.box({0, 11.5f, -44}, {5, 2.5f, 6}, {0.5f, 0.53f, 0.58f}, Tex::Panel, std::nullopt, std::nullopt, 5.0f);
                b.box({0, 12, -54}, {0.6f, 0.6f, 7}, {0.3f, 0.32f, 0.35f}, Tex::Plain);
                b.box({0, 9.3f, 66}, {11, 0.3f, 14}, {0.9f, 0.9f, 0.9f}, Tex::Stripes, std::nullopt, std::nullopt, 14.0f);
                break;
            }
            case Structure::Kind::Plant: {
                auto up = [&](float x, float z, const std::vector<std::pair<float, float>>& rings, const V3& c, Tex t) {
                    auto pt = [&](std::pair<float, float> q, int k) -> V3 {
                        float a = static_cast<float>(k) / 12.0f * 2.0f * kPi;
                        return {x + std::cos(a) * q.second, q.first, z + std::sin(a) * q.second};
                    };
                    for (size_t i = 0; i + 1 < rings.size(); ++i) {
                        for (int k = 0; k < 12; ++k) {
                            V3 a = pt(rings[i], k), e = pt(rings[i], k + 1), d = pt(rings[i + 1], k + 1), f = pt(rings[i + 1], k);
                            V3 m = (a + d) * 0.5f;
                            b.quad(a, e, d, f, c, t, {1, 2}, V3{m.x - x, 2.0f, m.z - z});
                        }
                    }
                };
                up(0.0f, 6.0f, {{0, 27}, {22, 27}, {36, 23}, {46, 14}, {50, 0.5f}}, {0.82f, 0.82f, 0.78f}, Tex::Concrete);
                for (float side : {-1.0f, 1.0f}) {
                    up(side * 48.0f, -18.0f, {{0, 21}, {26, 15}, {48, 12}, {68, 14}}, {0.74f, 0.72f, 0.68f}, Tex::Concrete);
                    b.box({side * 46.0f, 8.0f, 34.0f}, {20, 8, 15}, {0.55f, 0.57f, 0.6f}, Tex::Windows, Tex::Concrete, std::nullopt, 16.0f);
                    b.box({side * 46.0f, 61.0f, -18.0f}, {14.6f, 2, 14.6f}, {1, 1, 1}, Tex::Stripes, std::nullopt, std::nullopt, 12.0f);
                }
                b.box({0, 6, 44}, {22, 6, 9}, {0.6f, 0.58f, 0.52f}, Tex::Windows, Tex::Concrete, std::nullopt, 12.0f);
                break;
            }
            case Structure::Kind::Hangar: {
                constexpr int n = 6;
                for (int k = 0; k < n; ++k) {
                    float a = static_cast<float>(k) / static_cast<float>(n) * kPi;
                    float e = static_cast<float>(k + 1) / static_cast<float>(n) * kPi;
                    V3 p{-std::cos(a) * h.x, std::sin(a) * h.y * 2.0f, 0.0f};
                    V3 q{-std::cos(e) * h.x, std::sin(e) * h.y * 2.0f, 0.0f};
                    V3 z{0, 0, h.z};
                    b.quad(p - z, q - z, q + z, p + z, {0.5f, 0.56f, 0.48f}, Tex::Panel, {1, 4}, (p + q) * 0.5f);
                    for (float side : {-1.0f, 1.0f}) {
                        b.tri(z * side, p + z * side, q + z * side, {0.32f, 0.34f, 0.34f}, Tex::Panel, {V2{0, 0}, V2{1, 0}, V2{1, 1}}, V3{0, 0, side});
                    }
                }
                break;
            }
            case Structure::Kind::Tank: {
                V3 body{0.36f, 0.38f, 0.24f}, dark{0.16f, 0.16f, 0.15f};
                for (float k : {-1.0f, 1.0f}) b.box({k * h.x * 0.78f, 1.1f, 0}, {h.x * 0.24f, 1.1f, h.z}, dark, Tex::Panel, std::nullopt, std::nullopt, 3.0f);
                b.box({0, 2.3f, 0.4f}, {h.x * 0.7f, 1.0f, h.z * 0.92f}, body, Tex::Panel, std::nullopt, std::nullopt, 6.0f);
                b.box({0, 4.1f, 1.0f}, {h.x * 0.48f, 1.0f, h.z * 0.4f}, body * 1.15f, Tex::Panel, std::nullopt, std::nullopt, 5.0f);
                b.box({0, 4.2f, -h.z * 0.75f}, {0.32f, 0.32f, h.z * 0.6f}, dark * 1.6f, Tex::Plain);
                break;
            }
            case Structure::Kind::Truck: {
                V3 body{0.42f, 0.42f, 0.3f}, dark{0.14f, 0.14f, 0.14f};
                for (float z : {-0.62f, 0.25f, 0.65f}) {
                    for (float k : {-1.0f, 1.0f}) b.box({k * h.x * 0.75f, 1.0f, z * h.z}, {0.7f, 1.0f, 1.2f}, dark, Tex::Plain);
                }
                b.box({0, 2, 0}, {h.x * 0.75f, 0.5f, h.z}, dark * 1.6f, Tex::Plain);
                b.box({0, 3.8f, -h.z * 0.7f}, {h.x * 0.72f, 1.6f, h.z * 0.24f}, body, Tex::Windows, std::nullopt, std::nullopt, 5.0f);
                b.box({0, 4.6f, h.z * 0.28f}, {h.x * 0.85f, 2.3f, h.z * 0.62f}, body * 1.1f, Tex::Panel, std::nullopt, std::nullopt, 5.0f);
                break;
            }
            case Structure::Kind::Tower:
                b.box({0, h.y * 0.8f, 0}, {h.x * 0.5f, h.y * 0.8f, h.x * 0.5f}, {0.72f, 0.7f, 0.66f}, Tex::Concrete, std::nullopt, std::nullopt, 10.0f);
                b.box({0, h.y * 1.75f, 0}, {h.x, h.y * 0.2f, h.x}, {0.35f, 0.42f, 0.45f}, Tex::Windows, std::nullopt, std::nullopt, 14.0f);
                b.box({0, h.y * 1.97f, 0}, {h.x * 1.1f, h.y * 0.03f, h.x * 1.1f}, {0.75f, 0.25f, 0.2f}, Tex::Plain);
                break;
        }
        return b;
    }

    inline Builder rubble(const Structure& s) {
        Builder b;
        RNG r(static_cast<int>(s.pos.x) + 991);
        for (int k = 0; k < 12; ++k) {
            Quat q = Quat::fromAngleAxis(r.f(0.0f, 3.0f), normalize({r.f(-1.0f, 1.0f), 1.0f, r.f(-1.0f, 1.0f)}));
            b.box({r.f(-0.8f, 0.8f) * s.half.x, r.f(0.0f, 0.2f) * s.half.y, r.f(-0.8f, 0.8f) * s.half.z},
                  {s.half.x * r.f(0.12f, 0.35f), s.half.y * r.f(0.1f, 0.3f), s.half.z * r.f(0.1f, 0.3f)},
                  V3{0.2f, 0.18f, 0.17f} * r.f(0.7f, 1.4f), Tex::Concrete, std::nullopt, std::nullopt, 12.0f, q);
        }
        return b;
    }

    inline Builder gear() {
        Builder b;
        const std::pair<float, float> legs[3] = {{0.0f, -5.0f}, {1.6f, 1.6f}, {-1.6f, 1.6f}};
        for (auto [x, z] : legs) {
            b.box({x, -1.3f, z}, {0.09f, 0.75f, 0.09f}, {0.85f, 0.87f, 0.9f}, Tex::Plain);
            b.box({x, -2.0f, z}, {0.17f, 0.4f, 0.4f}, {0.08f, 0.08f, 0.09f}, Tex::Plain);
        }
        return b;
    }

    inline Builder runway() {
        Builder b;
        constexpr float L = Airbase::kHalfLength, W = Airbase::kRunwayHalfWidth;
        V3 white{0.92f, 0.92f, 0.88f}, up{0, 1, 0};
        auto slab = [&](float x0, float x1, float z0, float z1, float y, const V3& c, Tex t, V2 rep = {1, 1}) {
            b.quad({x0, y, z0}, {x1, y, z0}, {x1, y, z1}, {x0, y, z1}, c, t, rep, up);
        };
        slab(120, 182, -220, 120, 0.4f, {0.46f, 0.46f, 0.46f}, Tex::Concrete, {2, 8});
        slab(W, 180, -20, 20, 0.45f, {0.36f, 0.37f, 0.39f}, Tex::Concrete, {4, 1});
        for (int k = 0; k < 28; ++k) {
            float z = -L + static_cast<float>(k) * 100.0f;
            slab(-W, W, z, z + 100.0f, 0.45f, {0.3f, 0.31f, 0.34f}, Tex::Concrete, {2, 3});
        }
        for (int k = 0; k < 28; ++k) {
            float z = -L + static_cast<float>(k) * 100.0f;
            for (float s : {-1.0f, 1.0f}) slab(s * (W - 2.0f) - 0.6f, s * (W - 2.0f) + 0.6f, z, z + 100.0f, 0.45f, white, Tex::Plain);
            if (k > 1 && k < 26) slab(-0.8f, 0.8f, z + 20.0f, z + 70.0f, 0.45f, white, Tex::Plain);
        }
        for (float e : {-1.0f, 1.0f}) {
            for (int k = 1; k <= 4; ++k) {
                for (float s : {-1.0f, 1.0f}) {
                    float x = s * (static_cast<float>(k) * 5.2f);
                    slab(x - 1.3f, x + 1.3f, e * (L - 35.0f) - 25.0f, e * (L - 35.0f) + 25.0f, 0.45f, white, Tex::Plain);
                }
            }
            for (float s : {-1.0f, 1.0f}) {
                slab(s * 11.0f - 3.5f, s * 11.0f + 3.5f, e * (L - 400.0f) - 30.0f, e * (L - 400.0f) + 30.0f, 0.45f, white, Tex::Plain);
            }
        }
        return b;
    }

    inline Builder plane(Tex t) {
        Builder s;
        constexpr float q = 400.0f;
        constexpr int n = 30;
        V2 rep = (t == Tex::Water) ? V2{2, 2} : V2{6, 6};
        for (int j = -n; j < n; ++j) {
            for (int i = -n; i < n; ++i) {
                V3 a{static_cast<float>(i) * q, 0.0f, static_cast<float>(j) * q};
                s.quad(a, a + V3{q, 0, 0}, a + V3{q, 0, q}, a + V3{0, 0, q}, {1, 1, 1}, t, rep, V3{0, 1, 0});
            }
        }
        return s;
    }
}

struct Theme {
    V3 fog{0.66f, 0.77f, 0.86f};
    V3 zenith{0.16f, 0.36f, 0.7f};
    V3 low{0.34f, 0.5f, 0.2f};
    V3 high{0.42f, 0.45f, 0.24f};
    V3 rock{0.5f, 0.45f, 0.4f};
    V3 snow{0.93f, 0.95f, 1.0f};
    V3 sand{0.78f, 0.7f, 0.48f};
    V3 water{0.12f, 0.33f, 0.5f};
    Tex ground = Tex::Grass;
    float snowLine = 640.0f;
    bool trees = true;
    Tex plane = Tex::Water;
    V3 sun = normalize({0.55f, 0.6f, 0.45f});
    float light = 1.0f;
    float cover = 0.0f;
    float stars = 0.0f, glow = 1.0f;
    float fogStart = 3500.0f, fogEnd = 10500.0f;
    bool rain = false, night = false, storm = false;
    float streets = 1.0f;

    void tint(const V3& k) {
        low *= k; high *= k; rock *= k; snow *= k; sand *= k; water *= k;
    }

    static Theme make(const Stage& s) {
        Theme t;
        switch (s.map) {
            case MapKind::Island: break;
            case MapKind::River:
                t.low = {0.27f, 0.46f, 0.18f}; t.water = {0.16f, 0.34f, 0.36f};
                t.sand = {0.6f, 0.54f, 0.38f}; t.snowLine = 9000.0f;
                break;
            case MapKind::Desert:
                t.fog = {0.9f, 0.82f, 0.66f}; t.zenith = {0.3f, 0.5f, 0.76f};
                t.low = {0.86f, 0.68f, 0.42f}; t.high = {0.8f, 0.56f, 0.34f}; t.rock = {0.68f, 0.38f, 0.24f};
                t.sand = t.low; t.ground = Tex::Sand; t.plane = Tex::Sand; t.water = t.low; t.trees = false; t.snowLine = 9000.0f;
                break;
            case MapKind::Snow:
                t.fog = {0.78f, 0.85f, 0.92f}; t.zenith = {0.3f, 0.48f, 0.74f};
                t.low = {0.84f, 0.88f, 0.94f}; t.high = {0.92f, 0.95f, 1.0f}; t.rock = {0.36f, 0.38f, 0.44f};
                t.sand = t.low; t.ground = Tex::Snow; t.plane = Tex::Snow; t.water = t.low; t.snowLine = 260.0f;
                break;
            case MapKind::Ocean:
                t.water = {0.07f, 0.3f, 0.52f}; t.low = {0.34f, 0.46f, 0.22f};
                break;
            case MapKind::Mountains:
                t.low = {0.3f, 0.4f, 0.22f}; t.high = {0.44f, 0.43f, 0.36f}; t.rock = {0.44f, 0.4f, 0.38f};
                t.sand = t.low; t.plane = Tex::Grass; t.water = t.low; t.snowLine = 1050.0f;
                break;
            case MapKind::City:
                t.low = {0.38f, 0.44f, 0.26f}; t.sand = t.low; t.plane = Tex::Grass; t.water = t.low; t.snowLine = 9000.0f;
                break;
        }
        switch (s.sky) {
            case Sky::Day: break;
            case Sky::Dusk:
                t.fog = {0.96f, 0.58f, 0.36f}; t.zenith = {0.24f, 0.18f, 0.46f};
                t.sun = normalize({-0.75f, 0.24f, -0.6f}); t.light = 0.82f; t.glow = 1.6f;
                t.tint({1.08f, 0.82f, 0.74f});
                break;
            case Sky::Night:
                t.fog = {0.07f, 0.1f, 0.18f}; t.zenith = {0.01f, 0.015f, 0.06f};
                t.sun = normalize({-0.4f, 0.62f, -0.66f}); t.light = 0.66f; t.stars = 1.0f; t.glow = 0.3f;
                t.cover = 0.12f; t.fogStart = 2400.0f; t.fogEnd = 9500.0f; t.night = true;
                t.tint({0.72f, 0.86f, 1.25f});
                break;
            case Sky::Rain:
                t.fog = {0.42f, 0.47f, 0.52f}; t.zenith = {0.2f, 0.24f, 0.3f};
                t.light = 0.66f; t.cover = -0.3f; t.glow = 0.0f; t.fogStart = 900.0f; t.fogEnd = 6200.0f; t.rain = true;
                t.tint({0.86f, 0.94f, 1.05f});
                break;
            case Sky::Storm:
                t.fog = {0.008f, 0.01f, 0.018f}; t.zenith = {0.004f, 0.005f, 0.012f};
                t.light = 0.035f; t.cover = -0.12f; t.glow = -1.0f; t.fogStart = 3000.0f; t.fogEnd = 11000.0f;
                t.rain = true; t.night = true; t.storm = true;
                t.tint({0.8f, 0.9f, 1.15f});
                break;
            case Sky::Fog:
                t.fog = {0.76f, 0.79f, 0.82f}; t.zenith = {0.62f, 0.68f, 0.75f};
                t.light = 0.86f; t.cover = -0.1f; t.glow = 0.2f; t.fogStart = 250.0f; t.fogEnd = 3400.0f;
                break;
        }
        if (s.map == MapKind::City && s.sky == Sky::Night) {
            t.fog = {0.03f, 0.04f, 0.08f}; t.zenith = {0.008f, 0.012f, 0.045f};
            t.light = 0.45f; t.streets = 0.5f;
        }
        return t;
    }
};

struct ChunkBuild {
    Builder ground;
    Builder trees;
    Builder city;
    V3 center;
    float radius = 0.0f;
};

inline Builder buildRoadsGeometry(const Terrain& t, const Theme& th, const std::vector<std::shared_ptr<Lane>>& lanes) {
    Builder b;
    bool town = (t.map == MapKind::City);
    constexpr float step = 16.0f, half = 7.0f;
    V3 dirt = mix(th.sand, th.rock, 0.5f) * 0.72f;
    V3 asphalt = V3{0.27f, 0.27f, 0.29f} * (th.night ? 0.6f : 1.0f);
    for (const auto& l : lanes) {
        if (!l || l->length <= 0.0f) continue;
        bool hasLast = false;
        V3 last0{}, last1{};
        for (float s = 0.0f; s <= l->length + 1e-3f; s += step) {
            V2 p = l->at(s);
            V2 d = normalize(l->at(s + 6.0f) - l->at(s - 6.0f));
            V2 r{-d.y * half, d.x * half};
            V2 q0 = p - r, q1 = p + r;
            V3 e0{q0.x, t.surface(q0.x, q0.y) + 0.4f, q0.y};
            V3 e1{q1.x, t.surface(q1.x, q1.y) + 0.4f, q1.y};
            if (hasLast) {
                b.quad(last0, last1, e1, e0, town ? asphalt : dirt, town ? Tex::Concrete : Tex::Sand, {2, 2}, V3{0, 1, 0});
            }
            last0 = e0; last1 = e1; hasLast = true;
        }
    }
    return b;
}

inline std::vector<ChunkBuild> buildTerrainGeometry(const Terrain& t, const Theme& th, const V3& base,
                                                    const std::vector<V3>& sams, const std::vector<V3>& depots,
                                                    const std::vector<std::shared_ptr<Lane>>& lanes) {
    auto packCell = [](int32_t x, int32_t y) -> uint64_t {
        return (static_cast<uint64_t>(static_cast<uint32_t>(x)) << 32) | static_cast<uint32_t>(y);
    };
    std::unordered_set<uint64_t> paved;
    for (const auto& l : lanes) {
        if (!l) continue;
        for (float s = 0.0f; s < l->length; s += 20.0f) {
            V2 p = l->at(s) / 40.0f;
            int32_t px = static_cast<int32_t>(std::floor(p.x));
            int32_t py = static_cast<int32_t>(std::floor(p.y));
            for (int32_t x = -1; x <= 1; ++x) {
                for (int32_t y = -1; y <= 1; ++y) {
                    paved.insert(packCell(px + x, py + y));
                }
            }
        }
    }
    constexpr int size = 20;
    constexpr float c = Terrain::kCell;
    std::vector<ChunkBuild> out;
    RNG rng(t.seed + 77);

    auto pt = [&](int i, int j) -> V3 {
        return {static_cast<float>(i) * c - Terrain::kHalf, t.vertex(i, j), static_cast<float>(j) * c - Terrain::kHalf};
    };

    const int chunksPerAxis = Terrain::kCells / size;
    const V3 shades[4] = {{0.6f, 0.58f, 0.54f}, {0.5f, 0.55f, 0.62f}, {0.62f, 0.5f, 0.44f}, {0.44f, 0.47f, 0.5f}};

    for (int cj = 0; cj < chunksPerAxis; ++cj) {
        for (int ci = 0; ci < chunksPerAxis; ++ci) {
            ChunkBuild cb;
            bool plains = th.plane != Tex::Water;
            float hi = -1000.0f;
            for (int j = cj * size; j < (cj + 1) * size; ++j) {
                for (int i = ci * size; i < (ci + 1) * size; ++i) {
                    V3 q[4] = {pt(i, j), pt(i + 1, j), pt(i, j + 1), pt(i + 1, j + 1)};
                    float top = std::max({q[0].y, q[1].y, q[2].y, q[3].y});
                    if (top < -2.0f) continue;
                    hi = std::max(hi, top);
                    static const int tris[2][3] = {{0, 1, 2}, {3, 2, 1}};
                    for (int n = 0; n < 2; ++n) {
                        V3 a = q[tris[n][0]], d = q[tris[n][1]], e = q[tris[n][2]];
                        V3 m = (a + d + e) / 3.0f;
                        V3 nrm = normalize(cross(d - a, e - a));
                        float up = std::fabs(nrm.y);
                        V3 col = mix(th.low, th.high, sstep(80.0f, 480.0f, m.y));
                        Tex tx = th.ground;
                        if (m.y < 14.0f && !plains) { col = th.sand; tx = Tex::Sand; }
                        if (up < 0.86f) { col = th.rock; tx = Tex::Rock; }
                        if (t.map == MapKind::City && flatLength(m) < Terrain::kCityRadius && tx != Tex::Rock) {
                            col = {0.5f, 0.5f, 0.52f}; tx = Tex::Road;
                        }
                        if (m.y > th.snowLine && up > 0.72f) { col = th.snow; tx = Tex::Snow; }
                        if (flatLength(m - base) < 520.0f) {
                            col = {0.56f, 0.55f, 0.5f}; tx = Tex::Concrete;
                        } else {
                            for (const auto& sp : sams) {
                                if (flatLength(m - sp) < 130.0f) { col = {0.56f, 0.47f, 0.33f}; tx = Tex::Sand; break; }
                            }
                        }
                        col *= rng.f(0.9f, 1.08f);
                        std::array<V2, 3> uv = (n == 0)
                            ? std::array<V2, 3>{V2{0, 0}, V2{3, 0}, V2{0, 3}}
                            : std::array<V2, 3>{V2{3, 3}, V2{0, 3}, V2{3, 0}};
                        if (tx == Tex::Road) {
                            for (auto& u : uv) u /= 3.0f;
                        }
                        cb.ground.tri(a, d, e, col, tx, uv, V3{0, 1, 0});

                        if (th.trees && tx == th.ground && m.y < 420.0f && t.noiseTrees(m)) {
                            for (int tk = 0; tk < 3; ++tk) {
                                float u = rng.f(), v = rng.f();
                                if (u + v > 1.0f) { u = 1.0f - u; v = 1.0f - v; }
                                V3 p = a + (d - a) * u + (e - a) * v;
                                bool nearDepot = false;
                                for (const auto& rp : depots) if (flatLength(p - rp) < 300.0f) { nearDepot = true; break; }
                                uint64_t cell = packCell(static_cast<int32_t>(std::floor(p.x / 40.0f)),
                                                         static_cast<int32_t>(std::floor(p.z / 40.0f)));
                                if (Airbase::keepClear(p.x, p.z) || paved.count(cell) > 0 || nearDepot) continue;
                                float h = rng.f(13.0f, 24.0f), w = h * 0.3f;
                                V3 g = mix({0.14f, 0.3f, 0.13f}, th.low * 0.55f, 0.35f) * rng.f(0.8f, 1.2f);
                                V3 r[4] = {{-w, 0, -w}, {w, 0, -w}, {w, 0, w}, {-w, 0, w}};
                                for (int k = 0; k < 4; ++k) {
                                    cb.trees.tri(p + V3{0, h, 0}, p + r[k], p + r[(k + 1) % 4], g, Tex::Tree,
                                                 {V2{0, 0}, V2{1, 0}, V2{1, 1}}, r[k] + r[(k + 1) % 4] + V3{0, w, 0});
                                }
                            }
                        }
                    }
                }
            }
            if (cb.ground.v.empty()) continue;
            float x0 = static_cast<float>(ci * size) * c - Terrain::kHalf;
            float z0 = static_cast<float>(cj * size) * c - Terrain::kHalf;
            float span = static_cast<float>(size) * c;
            for (const auto& k : t.buildings) {
                if (k.x < x0 || k.x >= x0 + span || k.z < z0 || k.z >= z0 + span) continue;
                V3 shade = shades[rng.nextInt(4)] * rng.f(0.85f, 1.1f);
                cb.city.box({k.x, (k.base + k.top) * 0.5f, k.z}, {k.hx, (k.top - k.base) * 0.5f, k.hz},
                            th.night ? V3{0.4f, 0.35f, 0.31f} : shade,
                            th.night ? Tex::Lit : Tex::Windows,
                            Tex::Concrete,
                            th.night ? std::optional<V3>(V3{0.1f, 0.115f, 0.155f}) : std::nullopt,
                            th.night ? 90.0f : 46.0f);
                if (k.top - k.base > 110.0f) {
                    cb.city.box({k.x, k.top + 12.0f, k.z}, {1.2f, 12.0f, 1.2f}, {0.7f, 0.2f, 0.18f}, Tex::Plain);
                }
                hi = std::max(hi, k.top);
            }
            cb.center = {(static_cast<float>(ci) + 0.5f) * span - Terrain::kHalf, std::max(0.0f, hi * 0.5f),
                         (static_cast<float>(cj) + 0.5f) * span - Terrain::kHalf};
            cb.radius = span * 0.72f + hi * 0.5f;
            out.push_back(std::move(cb));
        }
    }
    return out;
}

} // namespace dws

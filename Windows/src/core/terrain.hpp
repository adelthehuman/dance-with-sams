#pragma once

#include <vector>
#include <unordered_map>
#include <optional>
#include <algorithm>
#include <cmath>
#include "math.hpp"
#include "stage.hpp"

namespace dws {

struct FlatSpot {
    float x = 0.0f, z = 0.0f, inner = 0.0f, outer = 0.0f;
    std::optional<float> level;
    float open = 340.0f;
};

namespace Airbase {
    constexpr float kZ = 14000.0f;
    constexpr float kLevel = 25.0f;
    constexpr float kHalfLength = 1400.0f;
    constexpr float kHalfWidth = 110.0f;
    constexpr float kRunwayHalfWidth = 28.0f;
    constexpr float kRestHeight = kLevel + 2.9f;

    inline V3 center() { return {0.0f, kLevel, kZ}; }

    inline bool keepClear(float x, float z) {
        float past = std::fabs(z - kZ) - kHalfLength;
        return past < 1500.0f && std::fabs(x) < (past < 150.0f ? 330.0f : 150.0f);
    }

    inline bool contains(const V3& p) {
        return std::fabs(p.x) < kHalfWidth && std::fabs(p.z - kZ) < kHalfLength;
    }
}

class Terrain {
public:
    static constexpr int kCells = 200;
    static constexpr float kCell = 200.0f;
    static constexpr float kHalf = static_cast<float>(kCells) * kCell * 0.5f;
    static constexpr float kCityRadius = 3900.0f;

    static const std::array<V2, 2>& districts() {
        static const std::array<V2, 2> kD = {V2{-1100.0f, -1300.0f}, V2{1300.0f, 1200.0f}};
        return kD;
    }

    std::vector<float> h;
    int seed = 0;
    MapKind map = MapKind::Island;
    std::vector<Building> buildings;

    Terrain() = default;

    Terrain(int seed_, MapKind map_, const std::vector<FlatSpot>& flats)
        : seed(seed_), map(map_) {
        const int n = kCells + 1;
        h.assign(static_cast<size_t>(n * n), 0.0f);
        float off = offset(seed);
        for (int j = 0; j < n; ++j) {
            for (int i = 0; i < n; ++i) {
                float x = static_cast<float>(i) * kCell - kHalf;
                float z = static_cast<float>(j) * kCell - kHalf;
                h[j * n + i] = raw(x, z, off, map);
            }
        }
        // Clear approach lanes along the runway
        for (int j = 0; j < n; ++j) {
            for (int i = 0; i < n; ++i) {
                float x = static_cast<float>(i) * kCell - kHalf;
                float z = static_cast<float>(j) * kCell - kHalf;
                float dz = std::fabs(z - Airbase::kZ);
                if (dz >= 6500.0f || map == MapKind::Mountains) continue;
                float ceiling = Airbase::kLevel + std::max(0.0f, dz - Airbase::kHalfLength) * 0.05f
                                + std::max(0.0f, std::fabs(x) - 500.0f) * 0.45f;
                h[j * n + i] = std::min(h[j * n + i], ceiling);
            }
        }
        for (const auto& f : flats) {
            float base = f.level.has_value() ? *f.level : std::max(18.0f, height(f.x, f.z));
            for (int j = 0; j < n; ++j) {
                for (int i = 0; i < n; ++i) {
                    float x = static_cast<float>(i) * kCell - kHalf;
                    float z = static_cast<float>(j) * kCell - kHalf;
                    float d = std::hypot(x - f.x, z - f.z);
                    if (d < f.outer) {
                        h[j * n + i] = lerpf(base, h[j * n + i], sstep(f.inner, f.outer, d));
                    }
                }
            }
        }
        if (map == MapKind::City) {
            buildCity(flats);
        }
    }

    static float riverX(float z) { return riverCenterX(z); }

    static float natural(float x, float z, int seed, MapKind map) {
        return raw(x, z, offset(seed), map);
    }

    static float noise(float x, float y) {
        float xi = std::floor(x), yi = std::floor(y);
        int32_t a = static_cast<int32_t>(xi), b = static_cast<int32_t>(yi);
        float u = x - xi, v = y - yi;
        u = u * u * (3.0f - 2.0f * u);
        v = v * v * (3.0f - 2.0f * v);
        return lerpf(lerpf(hash(a, b), hash(a + 1, b), u),
                     lerpf(hash(a, b + 1), hash(a + 1, b + 1), u), v);
    }

    float vertex(int i, int j) const {
        const int n = kCells + 1;
        int ci = std::min(std::max(i, 0), n - 1);
        int cj = std::min(std::max(j, 0), n - 1);
        return h[cj * n + ci];
    }

    float height(float x, float z) const {
        float fx = (x + kHalf) / kCell;
        float fz = (z + kHalf) / kCell;
        if (fx < 0.0f || fz < 0.0f || fx >= static_cast<float>(kCells) || fz >= static_cast<float>(kCells)) {
            return -45.0f;
        }
        int i = static_cast<int>(fx), j = static_cast<int>(fz);
        float u = fx - static_cast<float>(i), v = fz - static_cast<float>(j);
        float b = vertex(i + 1, j), c = vertex(i, j + 1);
        if (u + v <= 1.0f) {
            float a = vertex(i, j);
            return a + u * (b - a) + v * (c - a);
        }
        float d = vertex(i + 1, j + 1);
        return d + (1.0f - u) * (c - d) + (1.0f - v) * (b - d);
    }

    float surface(float x, float z) const {
        float g = std::max(0.0f, height(x, z));
        if (blocks_.empty() || std::fabs(x) >= kCityRadius || std::fabs(z) >= kCityRadius) return g;
        auto it = blocks_.find(cellKey(x, z));
        if (it == blocks_.end()) return g;
        for (const auto& b : it->second) {
            if (std::fabs(x - b.x) < b.hx && std::fabs(z - b.z) < b.hz) {
                return std::max(g, b.top);
            }
        }
        return g;
    }

    float surface(const V3& p) const { return surface(p.x, p.z); }

    V3 normal(float x, float z) const {
        constexpr float e = 30.0f;
        return normalize(V3{surface(x - e, z) - surface(x + e, z), 2.0f * e, surface(x, z - e) - surface(x, z + e)});
    }

    bool lineOfSight(const V3& a, const V3& b) const {
        V3 d = b - a;
        int steps = std::max(8, static_cast<int>(length(d) / 90.0f));
        for (int k = 1; k < steps; ++k) {
            V3 p = a + d * (static_cast<float>(k) / static_cast<float>(steps));
            if (surface(p) > p.y) return false;
        }
        return true;
    }

    bool noiseTrees(const V3& p) const {
        return noise(p.x / 700.0f + 50.0f, p.z / 700.0f) > 0.56f;
    }

private:
    std::unordered_map<int, std::vector<Building>> blocks_;

    static int cellKey(float x, float z) {
        return static_cast<int>((z + kHalf) / kCell) * kCells + static_cast<int>((x + kHalf) / kCell);
    }

    static float offset(int seed) { return static_cast<float>(seed % 97) * 13.7f; }

    static float hash(int32_t x, int32_t y) {
        uint32_t n = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u;
        n = (n ^ (n >> 13)) * 1274126177u;
        return static_cast<float>((n ^ (n >> 16)) & 0xffffu) / 65535.0f;
    }

    static float raw(float x, float z, float off, MapKind map) {
        float ridge = 0.0f, amp = 0.55f, f = 1.0f / 3600.0f;
        for (int o = 0; o < 4; ++o) {
            float k = static_cast<float>(o) * 31.4f;
            float r = 1.0f - std::fabs(noise(x * f + off + k, z * f - off + k) * 2.0f - 1.0f);
            ridge += r * r * amp;
            amp *= 0.45f;
            f *= 2.1f;
        }
        float d = std::hypot(x, z);
        float coast = 11500.0f + (noise(x / 2600.0f + off, z / 2600.0f + 7.0f) - 0.5f) * 5000.0f;
        float mask = 1.0f - sstep(coast - 2600.0f, coast + 600.0f, d);
        float basin = lerpf(0.18f, 1.0f, sstep(900.0f, 4200.0f, d));
        float land = 1.0f - sstep(15500.0f, 18500.0f, d);
        switch (map) {
            case MapKind::Island:
                return mask * (25.0f + 1050.0f * ridge * ridge * basin) - 45.0f * (1.0f - mask);
            case MapKind::Desert: {
                float n = noise(x / 2300.0f + off, z / 2300.0f - off);
                float mesa = sstep(0.6f, 0.67f, n) * (230.0f + 260.0f * noise(x / 5000.0f, z / 5000.0f + off)) * sstep(1300.0f, 2600.0f, d);
                float dune = 45.0f * (1.0f - std::fabs(noise(x / 900.0f + off, z / 420.0f) * 2.0f - 1.0f)) + 22.0f * noise(x / 300.0f, z / 300.0f);
                return land * (12.0f + dune + mesa) - 45.0f * (1.0f - land);
            }
            case MapKind::Snow:
                return land * (40.0f + 1250.0f * ridge * ridge * basin) - 45.0f * (1.0f - land);
            case MapKind::River: {
                float hills = 70.0f + 900.0f * ridge * ridge * lerpf(0.45f, 1.0f, basin);
                return mask * lerpf(-14.0f, hills, sstep(130.0f, 620.0f, std::fabs(x - riverX(z)))) - 45.0f * (1.0f - mask);
            }
            case MapKind::Ocean: {
                float n = noise(x / 1700.0f + off, z / 1700.0f + 3.0f);
                return -45.0f + 420.0f * sstep(0.74f, 1.0f, n) * sstep(1500.0f, 3500.0f, d) * (0.6f + ridge);
            }
            case MapKind::Mountains:
                return land * (60.0f + 2300.0f * ridge * ridge * lerpf(0.75f, 1.25f, sstep(1500.0f, 10500.0f, d))) - 45.0f * (1.0f - land);
            case MapKind::City:
                return land * (22.0f + 14.0f * noise(x / 1500.0f, z / 1500.0f) + 700.0f * ridge * ridge * sstep(5000.0f, 9500.0f, d)) - 45.0f * (1.0f - land);
        }
        return 0.0f;
    }

    void buildCity(const std::vector<FlatSpot>& flats) {
        RNG r(seed + 4242);
        const float c = kCell;
        const int m = static_cast<int>(kCityRadius / c);
        for (int cj = -m; cj < m; ++cj) {
            for (int ci = -m; ci < m; ++ci) {
                float x = (static_cast<float>(ci) + 0.5f) * c;
                float z = (static_cast<float>(cj) + 0.5f) * c;
                float out = std::hypot(x, z);
                if (out > kCityRadius || std::max(std::fabs(x), std::fabs(z)) < 250.0f) continue;
                bool skip = false;
                for (size_t fi = 1; fi < flats.size(); ++fi) {
                    if (std::hypot(x - flats[fi].x, z - flats[fi].z) < flats[fi].open) {
                        skip = true;
                        break;
                    }
                }
                if (skip || r.f() < 0.12f) continue;

                float nearDist = 1e9f;
                for (const auto& f : flats) {
                    if (f.open < 340.0f) {
                        nearDist = std::min(nearDist, std::hypot(x - f.x, z - f.z));
                    }
                }
                float tallMax = 0.0f;
                for (const auto& d : districts()) {
                    tallMax = std::max(tallMax, 1.0f - sstep(250.0f, 1050.0f, std::hypot(x - d.x, z - d.y)));
                }
                float tall = tallMax * sstep(450.0f, 900.0f, nearDist);
                float edge = lerpf(1.0f, 0.3f, sstep(2600.0f, 3900.0f, out));
                bool split = r.f() < 0.55f;
                std::vector<Building> list;
                int count = split ? 2 : 1;
                for (int k = 0; k < count; ++k) {
                    float hx = split ? r.f(24.0f, 34.0f) : r.f(38.0f, 66.0f);
                    float hz = r.f(38.0f, 66.0f);
                    float bx = split ? x + (k == 0 ? -40.0f : 40.0f) : x;
                    float b0 = height(bx - hx, z - hz);
                    float b1 = height(bx + hx, z + hz);
                    float b2 = height(bx - hx, z + hz);
                    float b3 = height(bx + hx, z - hz);
                    float base = std::min(std::min(b0, b1), std::min(b2, b3)) - 2.0f;
                    float bh = lerpf(r.f(90.0f, 170.0f), r.f(35.0f, 100.0f), sstep(350.0f, 900.0f, nearDist))
                               + tall * r.f(110.0f, 260.0f);
                    list.push_back({bx, z, hx, hz, base, base + bh * edge});
                }
                for (const auto& b : list) buildings.push_back(b);
                blocks_[cellKey(x, z)] = std::move(list);
            }
        }
    }
};

} // namespace dws

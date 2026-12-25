#pragma once

#include <vector>
#include <cstdint>
#include <cmath>
#include <algorithm>
#include "../core/math.hpp"

namespace dws {

enum class Tex : int {
    Plain = 0, Grass, Rock, Sand, Snow, Water, Panel, Cloud, Concrete,
    Windows, Camo, Smoke, Fire, Tree, Stripes, Road, Lit,
    Count
};

inline std::vector<std::vector<uint8_t>> generateProceduralTextures() {
    constexpr int n = 64;
    constexpr int count = static_cast<int>(Tex::Count);
    std::vector<std::vector<uint8_t>> layers(count);

    auto noise = [&](int x, int y, int cell, int seed) -> float {
        int p = n / cell;
        auto h = [&](int a, int b) -> float {
            RNG r((a % p) * 131 + (b % p) * 7177 + seed * 99991 + 3);
            (void)r.next();
            return r.f();
        };
        int i = x / cell, j = y / cell;
        float u = static_cast<float>(x % cell) / static_cast<float>(cell);
        float v = static_cast<float>(y % cell) / static_cast<float>(cell);
        return lerpf(lerpf(h(i, j), h(i + 1, j), u), lerpf(h(i, j + 1), h(i + 1, j + 1), u), v);
    };

    for (int ti = 0; ti < count; ++ti) {
        Tex t = static_cast<Tex>(ti);
        auto& px = layers[ti];
        px.assign(n * n * 4, 255);
        RNG r(ti + 5);
        for (int y = 0; y < n; ++y) {
            for (int x = 0; x < n; ++x) {
                float v = 0.5f, a = 1.0f;
                V3 c{1.0f, 1.0f, 1.0f};
                float big = noise(x, y, 16, 1);
                float mid = noise(x, y, 8, 2);
                float small = noise(x, y, 4, 3);
                float g = r.f();
                float fx = (static_cast<float>(x) + 0.5f) / static_cast<float>(n) * 2.0f - 1.0f;
                float fy = (static_cast<float>(y) + 0.5f) / static_cast<float>(n) * 2.0f - 1.0f;
                float rad = std::sqrt(fx * fx + fy * fy);

                switch (t) {
                    case Tex::Plain: break;
                    case Tex::Grass: v = 0.32f + 0.2f * big + 0.12f * small + 0.1f * g; break;
                    case Tex::Rock: v = 0.28f + 0.3f * std::fabs(mid * 2.0f - 1.0f) + 0.14f * g + ((y % 16) < 2 ? -0.08f : 0.0f); break;
                    case Tex::Sand: v = 0.42f + 0.1f * mid + 0.08f * g; break;
                    case Tex::Snow: v = 0.46f + 0.08f * big + 0.04f * g; break;
                    case Tex::Water: v = 0.4f + 0.2f * std::fabs(std::sin((static_cast<float>(y) / 8.0f + big * 3.0f) * kPi)) * mid + (small > 0.86f ? 0.2f : 0.0f); break;
                    case Tex::Panel:
                        v = 0.5f + 0.05f * (g - 0.5f);
                        if (x % 32 == 0 || y % 16 == 0) v = 0.34f;
                        else if (x % 32 == 3 && y % 4 == 0) v = 0.4f;
                        break;
                    case Tex::Cloud: v = 0.5f * big + 0.32f * mid + 0.18f * small; break;
                    case Tex::Concrete:
                        v = 0.44f + 0.08f * mid + 0.08f * g;
                        if (x % 32 == 0 || y % 32 == 0) v = 0.32f;
                        break;
                    case Tex::Windows:
                        v = 0.48f + 0.06f * g;
                        if ((x % 16) >= 8 && (x % 16) < 14 && (y % 16) >= 6 && (y % 16) < 11) v = 0.12f;
                        break;
                    case Tex::Camo:
                        v = (big + 0.35f * mid > 0.68f) ? 0.38f : 0.54f;
                        if (x % 32 == 0 || y % 32 == 0) v -= 0.08f;
                        break;
                    case Tex::Smoke:
                        a = rad < 0.62f + 0.36f * mid ? 1.0f : 0.0f;
                        v = 0.38f + 0.26f * small - fy * 0.1f;
                        break;
                    case Tex::Fire:
                        a = rad < 0.6f + 0.4f * small ? 1.0f : 0.0f;
                        v = 0.7f - rad * 0.45f;
                        c = {1.0f, 1.0f - rad * 0.4f, 1.0f - rad * 0.7f};
                        break;
                    case Tex::Road: {
                        int edge = std::min(std::min(x, 63 - x), std::min(y, 63 - y));
                        v = edge < 5 ? 0.3f + 0.04f * g : (edge == 5 ? 0.62f : 0.46f + 0.08f * mid + 0.05f * g);
                        if (edge == 0 && (x + y) % 8 < 4) v = 0.75f;
                        break;
                    }
                    case Tex::Lit: {
                        bool on = (x % 8 > 1) && (y % 8 > 2) && (((x / 8) * 7 + (y / 8) * 13 + (x / 8) * (y / 8)) % 5 < 2);
                        v = on ? 1.0f : 0.16f;
                        if (on) c = {1.0f, 0.82f, 0.42f};
                        break;
                    }
                    case Tex::Tree: v = 0.26f + 0.34f * g; break;
                    case Tex::Stripes:
                        v = 0.5f;
                        c = (((x + y) / 8) % 2 == 0) ? V3{1.7f, 1.35f, 0.2f} : V3{0.2f, 0.2f, 0.2f};
                        break;
                    case Tex::Count: break;
                }
                int k = (y * n + x) * 4;
                float q = std::round(v * 24.0f) / 24.0f;
                for (int b = 0; b < 3; ++b) {
                    px[k + b] = static_cast<uint8_t>(clampf(q * c[b], 0.0f, 1.0f) * 255.0f);
                }
                px[k + 3] = a > 0.5f ? 255 : 0;
            }
        }
    }
    return layers;
}

} // namespace dws

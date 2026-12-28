#pragma once

#include <string>
#include <vector>
#include <optional>
#include "math.hpp"

namespace dws {

enum class MapKind { Island, Desert, River, Snow, Ocean, City, Mountains };
enum class Sky { Day, Dusk, Night, Rain, Fog, Storm };

inline const char* mapKindName(MapKind m) {
    switch (m) {
        case MapKind::Island:    return "ISLAND";
        case MapKind::Desert:    return "DESERT";
        case MapKind::River:     return "RIVER";
        case MapKind::Snow:      return "SNOW";
        case MapKind::Ocean:     return "OCEAN";
        case MapKind::City:      return "CITY";
        case MapKind::Mountains: return "MOUNTAINS";
    }
    return "ISLAND";
}

inline const char* skyName(Sky s) {
    switch (s) {
        case Sky::Day:   return "DAY";
        case Sky::Dusk:  return "DUSK";
        case Sky::Night: return "NIGHT";
        case Sky::Rain:  return "RAIN";
        case Sky::Fog:   return "FOG";
        case Sky::Storm: return "STORM";
    }
    return "DAY";
}

struct RangeF {
    float lo = 0.0f, hi = 0.0f;
    bool contains(float v) const { return v >= lo && v <= hi; }
};

inline float riverCenterX(float z) {
    return 1150.0f * std::cos(z / 3000.0f) + 280.0f * std::sin(z / 1300.0f);
}

struct SAMZone {
    float inner = 1500.0f, outer = 5400.0f;
    RangeF ground{5.0f, 380.0f};
    std::optional<RangeF> riverBank;

    static SAMZone of(MapKind m) {
        switch (m) {
            case MapKind::Island: return {1500.0f, 5400.0f, {5.0f, 380.0f}, std::nullopt};
            case MapKind::Desert: return {1600.0f, 6000.0f, {0.0f, 160.0f}, std::nullopt};
            case MapKind::River:  return {1400.0f, 5800.0f, {40.0f, 420.0f}, RangeF{950.0f, 3200.0f}};
            case MapKind::Snow:   return {1500.0f, 5400.0f, {0.0f, 420.0f}, std::nullopt};
            case MapKind::Ocean:     return {1500.0f, 5600.0f, {-50.0f, 150.0f}, std::nullopt};
            case MapKind::Mountains: return {1100.0f, 8200.0f, {40.0f, 1300.0f}, std::nullopt};
            case MapKind::City:      return {3500.0f, 5600.0f, {0.0f, 200.0f}, std::nullopt};
        }
        return {};
    }

    bool allows(const V2& p, float height) const {
        float d = std::sqrt(p.x * p.x + p.y * p.y);
        if (d < inner || d > outer || !ground.contains(height)) return false;
        if (riverBank.has_value()) {
            return riverBank->contains(std::fabs(p.x - riverCenterX(p.y)));
        }
        return true;
    }
};

struct Stage {
    int id;
    const char* name;
    MapKind map;
    Sky sky;
    int sams;
    float cooldown;
    int targets;
    int moving = 0;

    static const std::vector<Stage>& all() {
        static const std::vector<Stage> kStages = {
            {1,  "FIRST LIGHT", MapKind::Island, Sky::Day,   3, 22.0f, 1, 0},
            {2,  "DUNE SEA",    MapKind::Desert, Sky::Day,   3, 22.0f, 1, 0},
            {3,  "RIVER RUN",   MapKind::River,  Sky::Day,   4, 26.0f, 1, 0},
            {4,  "WHITE PEAK",  MapKind::Snow,   Sky::Day,   4, 24.0f, 2, 0},
            {5,  "BLUE WATER",  MapKind::Ocean,  Sky::Dusk,  4, 29.0f, 2, 1},
            {7,  "MONSOON",     MapKind::River,  Sky::Rain,  5, 26.0f, 3, 1},
            {8,  "WHITEOUT",    MapKind::Snow,   Sky::Fog,   5, 28.0f, 3, 1},
            {6,  "DOWNTOWN",    MapKind::City,   Sky::Dusk,  5, 26.0f, 3, 1},
            {10, "STORM FRONT", MapKind::Ocean,  Sky::Rain,  6, 35.0f, 5, 4},
            {9,  "NIGHT SANDS", MapKind::Desert, Sky::Night, 5, 25.0f, 4, 2},
            {12, "BLACKOUT",    MapKind::Island, Sky::Night, 7, 35.0f, 6, 3},
            {13, "THUNDERHEAD", MapKind::Snow,   Sky::Storm, 7, 31.0f, 5, 3},
            {11, "LAST DANCE",  MapKind::City,   Sky::Night, 6, 30.0f, 5, 3},
        };
        return kStages;
    }

    static const Stage& survival() {
        static const Stage kSurvival = {14, "SURVIVAL", MapKind::Mountains, Sky::Dusk, 24, 17.0f, 0, 0};
        return kSurvival;
    }

    static const Stage& number(int n) {
        const auto& list = all();
        int idx = std::min(std::max(n, 1), static_cast<int>(list.size())) - 1;
        return list[idx];
    }
};

struct Building {
    float x, z, hx, hz, base, top;
};

} // namespace dws

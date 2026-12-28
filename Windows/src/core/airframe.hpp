#pragma once

#include <array>
#include "difficulty.hpp"

namespace dws {

// The jets to choose from. The numbers are what saved settings hold; 1 was a retired jet.
enum class Airframe : int {
    Striker = 0,
    Ghost = 2
};

inline constexpr std::array<Airframe, 2> kAllAirframes = {
    Airframe::Striker, Airframe::Ghost
};

inline Airframe airframeFromRaw(int raw) {
    return raw == 2 ? Airframe::Ghost : Airframe::Striker;
}

inline const char* airframeName(Airframe a) {
    return a == Airframe::Striker ? "STRIKER" : "GHOST";
}

inline const char* airframeBlurb(Airframe a) {
    return a == Airframe::Striker ? "Swing-wing all-rounder" : "Agile, stealthy, fragile";
}

inline float airframeFrailty(Airframe a) {
    return a == Airframe::Striker ? 1.0f : 1.4f;
}

inline int airframeBombs(Airframe a, Difficulty d) {
    static const int kStriker[4] = {10, 8, 7, 6};
    static const int kGhost[4]   = {8, 6, 5, 4};
    int i = difficultyIndex(d);
    return a == Airframe::Striker ? kStriker[i] : kGhost[i];
}

inline int airframeChaff(Airframe a, Difficulty d) {
    return a == Airframe::Striker ? difficultyChaff(d) : (difficultyChaff(d) - 1);
}

inline float airframeMaxG(Airframe a) {
    return a == Airframe::Striker ? 22.0f : 28.0f;
}

inline float airframeRoll(Airframe a) {
    return a == Airframe::Striker ? 1.0f : 1.25f;
}

inline float airframeDrag(Airframe a) {
    return a == Airframe::Striker ? 1.0f : 0.8573f;
}

inline float airframeTurnDrag(Airframe a) {
    return a == Airframe::Striker ? 1.0f : 0.77f;
}

inline bool airframeSwings(Airframe a) {
    return a == Airframe::Striker;
}

inline float airframeSignature(Airframe a) {
    return a == Airframe::Ghost ? 0.33f : 1.0f;
}

inline bool airframeHasBay(Airframe a) {
    return a == Airframe::Ghost;
}

inline float airframeLockRange(Airframe a) {
    return a == Airframe::Striker ? 5600.0f : 5270.0f;
}

} // namespace dws

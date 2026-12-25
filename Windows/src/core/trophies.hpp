#pragma once

#include <array>

namespace dws {

enum class Medal : int {
    None = 0,
    Bronze = 1,
    Silver = 2,
    Gold = 3
};

inline const char* medalName(Medal m) {
    static const char* kNames[] = {"NO MEDAL", "BRONZE", "SILVER", "GOLD"};
    return kNames[static_cast<int>(m)];
}

enum class Trophy : int {
    Untouched = 0,
    Dancer,
    Weasel,
    Bullseye,
    Quick,
    LongHaul,
    Butter,
    Ace
};

inline constexpr std::array<Trophy, 8> kAllTrophies = {
    Trophy::Untouched, Trophy::Dancer, Trophy::Weasel, Trophy::Bullseye,
    Trophy::Quick, Trophy::LongHaul, Trophy::Butter, Trophy::Ace
};

inline const char* trophyRawValue(Trophy t) {
    static const char* kRaw[] = {
        "untouched", "dancer", "weasel", "bullseye", "quick", "longHaul", "butter", "ace"
    };
    return kRaw[static_cast<int>(t)];
}

inline const char* trophyTitle(Trophy t) {
    static const char* kTitles[] = {
        "UNTOUCHED", "SAM DANCER", "WILD WEASEL", "BULLSEYE",
        "QUICKSTEP", "ONE TANK", "BUTTER", "ACE"
    };
    return kTitles[static_cast<int>(t)];
}

inline const char* trophyDetail(Trophy t) {
    static const char* kDetails[] = {
        "Win without taking damage",
        "Win after defeating 12 missiles",
        "Win with every site at the targets destroyed",
        "Hit 2+ targets, one bomb each",
        "Win in 60% of par time",
        "Win stage 9 or later without landing",
        "Touch down under 300 ft/min",
        "Earn gold on every stage"
    };
    return kDetails[static_cast<int>(t)];
}

} // namespace dws

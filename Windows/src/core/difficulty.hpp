#pragma once

namespace dws {

enum class Difficulty : int {
    Easy = 0,
    Medium = 1,
    Hard = 2,
    TopGun = 3
};

inline int difficultyIndex(Difficulty d) { return static_cast<int>(d); }

inline const char* difficultyName(Difficulty d) {
    static const char* kNames[] = {"EASY", "MEDIUM", "HARD", "TOP GUN"};
    return kNames[difficultyIndex(d)];
}

inline float difficultyCooldown(Difficulty d) {
    static const float kVals[] = {1.15f, 0.85f, 0.75f, 0.62f};
    return kVals[difficultyIndex(d)];
}

inline float difficultyLock(Difficulty d) {
    static const float kVals[] = {1.25f, 1.0f, 0.9f, 0.75f};
    return kVals[difficultyIndex(d)];
}

inline float difficultyDamage(Difficulty d) {
    static const float kVals[] = {0.7f, 1.0f, 1.0f, 1.0f};
    return kVals[difficultyIndex(d)];
}

inline int difficultyExtraSites(Difficulty d, int sortie) {
    int i = difficultyIndex(d);
    if (i == 0 || i == 1) return 0;
    if (i == 2) return 1;
    return sortie < 5 ? 1 : 2;
}

inline int difficultyEgressSites(Difficulty d, int sortie) {
    int base = sortie < 4 ? 2 : (sortie < 9 ? 3 : 4);
    int i = difficultyIndex(d);
    if (i == 0) return base - 1;
    if (i == 1) return base;
    if (i == 2) return base + 1;
    return base + (sortie < 4 ? 1 : 2);
}

inline float difficultyDeadline(Difficulty d) {
    static const float kVals[] = {1.3f, 1.0f, 0.93f, 0.87f};
    return kVals[difficultyIndex(d)];
}

inline int difficultyChaff(Difficulty d) {
    static const int kVals[] = {6, 5, 4, 3};
    return kVals[difficultyIndex(d)];
}

inline float difficultyRatingBonus(Difficulty d) {
    static const float kVals[] = {0.0f, 0.0f, 5.0f, 10.0f};
    return kVals[difficultyIndex(d)];
}

inline float difficultyScoreFactor(Difficulty d) {
    static const float kVals[] = {0.75f, 1.0f, 1.5f, 2.0f};
    return kVals[difficultyIndex(d)];
}

} // namespace dws

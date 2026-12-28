#pragma once

#include <vector>
#include <string>
#include <optional>
#include <sstream>
#include <cmath>
#include <algorithm>
#include "difficulty.hpp"

namespace dws {

namespace Survival {
    constexpr int kSites = 24;
    constexpr int kAwakeAtStart = 7;
    constexpr int kGuns = 22;
    constexpr float kWaveTime = 20.0f;
    constexpr float kCountdown = 8.0f;
    constexpr float kRadius = 9500.0f;
    constexpr float kCeiling = 3300.0f;
    constexpr float kGrace = 8.0f;

    inline int score(float time, int dodged, Difficulty d) {
        return static_cast<int>((time * 10.0f + static_cast<float>(dodged) * 100.0f) * difficultyScoreFactor(d));
    }

    inline float pace(int wave) {
        return std::max(0.12f, std::pow(0.88f, static_cast<float>(wave - 1)));
    }

    inline int inbound(int wave, Difficulty d) {
        return std::min(14, 1 + difficultyIndex(d) + (wave + 1) / 2);
    }
}

struct ScoreBoard {
    struct Entry {
        std::string name;
        int score = 0;
        int seconds = 0;
        int dodged = 0;
        int jet = 0;
        int level = 1;

        bool operator==(const Entry& o) const {
            return name == o.name && score == o.score && seconds == o.seconds &&
                   dodged == o.dodged && jet == o.jet && level == o.level;
        }
    };

    static constexpr int kSize = 10;
    std::vector<Entry> entries;

    bool accepts(int score) const {
        return score > 0 && (static_cast<int>(entries.size()) < kSize || score > entries.back().score);
    }

    // Adds a run and returns its place, 0 being the best. An equal score ranks below the older one.
    std::optional<int> add(const Entry& e) {
        if (!accepts(e.score)) return std::nullopt;
        size_t k = entries.size();
        for (size_t i = 0; i < entries.size(); ++i) {
            if (entries[i].score < e.score) { k = i; break; }
        }
        entries.insert(entries.begin() + static_cast<ptrdiff_t>(k), e);
        if (static_cast<int>(entries.size()) > kSize) entries.pop_back();
        return static_cast<int>(k);
    }

    // Compact semicolon-delimited serialization for save.ini / SharedPreferences
    std::string serialize() const {
        std::ostringstream oss;
        for (size_t i = 0; i < entries.size(); ++i) {
            if (i > 0) oss << ";";
            const auto& e = entries[i];
            oss << e.name << "|" << e.score << "|" << e.seconds << "|" << e.dodged << "|" << e.jet << "|" << e.level;
        }
        return oss.str();
    }

    static ScoreBoard deserialize(const std::string& s) {
        ScoreBoard b;
        if (s.empty()) return b;
        std::stringstream ss(s);
        std::string item;
        while (std::getline(ss, item, ';')) {
            if (item.empty()) continue;
            std::stringstream is(item);
            std::string tok;
            std::vector<std::string> parts;
            while (std::getline(is, tok, '|')) parts.push_back(tok);
            if (parts.size() == 6) {
                Entry e;
                e.name = parts[0].substr(0, 3);
                e.score = std::atoi(parts[1].c_str());
                e.seconds = std::atoi(parts[2].c_str());
                e.dodged = std::atoi(parts[3].c_str());
                e.jet = std::atoi(parts[4].c_str());
                e.level = std::atoi(parts[5].c_str());
                if (static_cast<int>(b.entries.size()) < kSize) b.entries.push_back(e);
            }
        }
        return b;
    }
};

struct Initials {
    int picks[3] = {0, 0, 0};
    int slot = 0;

    explicit Initials(const std::string& s = "AAA") {
        if (s.size() == 3) {
            bool ok = true;
            int tmp[3]{};
            for (int i = 0; i < 3; ++i) {
                char c = s[i];
                if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
                if (c < 'A' || c > 'Z') { ok = false; break; }
                tmp[i] = c - 'A';
            }
            if (ok) {
                picks[0] = tmp[0]; picks[1] = tmp[1]; picks[2] = tmp[2];
            }
        }
    }

    std::string text() const {
        char buf[4] = {
            static_cast<char>('A' + picks[0]),
            static_cast<char>('A' + picks[1]),
            static_cast<char>('A' + picks[2]),
            '\0'
        };
        return buf;
    }

    void turn(int d) { turn(slot, d); }
    void turn(int i, int d) {
        if (i < 0 || i > 2) return;
        slot = i;
        picks[i] = ((picks[i] + d) % 26 + 26) % 26;
    }

    void move(int d) {
        slot = std::min(std::max(slot + d, 0), 2);
    }

    void type(char c) {
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
        if (c < 'A' || c > 'Z') return;
        picks[slot] = c - 'A';
        move(1);
    }
};

} // namespace dws

#include "model.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shlobj.h>
#include <fstream>
#include <filesystem>
#include <sstream>
#include <random>
#include <algorithm>
#include <cmath>

namespace dws {

ReplayControl::ReplayControl(const Game* g) : game(g) {
    auto [c, r] = g->log.extent();
    center_ = {c.x, g->terrain.surface(c.x, c.z), c.z};
    radius_ = r;
    auto s0 = g->log.sample(0.0f);
    focus_ = s0 ? s0->pos : center_;
}

void ReplayControl::advance(float dt) {
    if (playing) {
        time = std::min(length(), time + dt * speed);
        if (time >= length()) playing = false;
    }
    if (!touched) yaw += dt * 0.05f;
    V3 want = center_;
    if (follow) {
        if (auto s = game->log.sample(time)) want = s->pos;
    }
    focus_ += (want - focus_) * std::min(1.0f, dt * 6.0f);
}

void ReplayControl::toggle() {
    if (!playing && time >= length()) time = 0.0f;
    playing = !playing;
}

void ReplayControl::cycleSpeed() {
    int idx = 0;
    for (int i = 0; i < 5; ++i) {
        if (std::fabs(kSpeeds[i] - speed) < 0.01f) { idx = i; break; }
    }
    speed = kSpeeds[(idx + 1) % 5];
}

Camera ReplayControl::camera(float aspect) const {
    Camera c;
    c.aspect = aspect;
    c.tanY = 0.42f;
    float dist = (follow ? 3200.0f : radius_ * 2.3f) / zoom;
    V3 off{std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch)};
    c.pos = focus_ + off * dist;
    c.pos.y = std::max(c.pos.y, game->terrain.surface(c.pos) + 60.0f);
    c.rot = Camera::look(focus_ - c.pos);
    return c;
}

std::wstring GameModel::saveFilePath() {
    wchar_t path[MAX_PATH]{};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, path))) {
        std::wstring dir = std::wstring(path) + L"\\DanceWithSams";
        CreateDirectoryW(dir.c_str(), nullptr);
        return dir + L"\\save.ini";
    }
    return L"dance_with_sams_save.ini";
}

GameModel::GameModel() {
    medals.assign(Game::finalSortie(), 0);
    loadSettings();
    sortie = unlocked;
    game = std::make_unique<Game>(sortie, 0, difficulty);
    game->attract = true;
    audio.muted.store(!sound, std::memory_order_relaxed);
}

void GameModel::loadSettings() {
    std::wstring path = saveFilePath();
    std::ifstream in{std::filesystem::path(path)};
    if (!in.is_open()) return;
    std::string line;
    while (std::getline(in, line)) {
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = line.substr(0, eq);
        std::string v = line.substr(eq + 1);
        if (k == "invert") invert = (v == "1");
        else if (k == "firstPerson") firstPerson = (v == "1");
        else if (k == "wobble") wobble = (v == "1");
        else if (k == "sharp") sharp = (v == "1");
        else if (k == "dither") dither = (v == "1");
        else if (k == "sound") sound = (v == "1");
        else if (k == "unlocked") unlocked = std::min(std::max(1, std::atoi(v.c_str())), Game::finalSortie());
        else if (k == "difficulty") difficulty = static_cast<Difficulty>(std::min(std::max(0, std::atoi(v.c_str())), 3));
        else if (k == "best") best = std::max(0, std::atoi(v.c_str()));
        else if (k == "medals") {
            std::stringstream ss(v);
            std::string item;
            int idx = 0;
            while (std::getline(ss, item, ',') && idx < static_cast<int>(medals.size())) {
                medals[idx++] = std::atoi(item.c_str());
            }
        } else if (k == "trophies") {
            std::stringstream ss(v);
            std::string item;
            while (std::getline(ss, item, ',')) {
                if (!item.empty()) trophies.insert(item);
            }
        }
    }
}

void GameModel::saveSettings() {
    std::wstring path = saveFilePath();
    std::ofstream out{std::filesystem::path(path), std::ios::trunc};
    if (!out.is_open()) return;
    out << "invert=" << (invert ? 1 : 0) << "\n";
    out << "firstPerson=" << (firstPerson ? 1 : 0) << "\n";
    out << "wobble=" << (wobble ? 1 : 0) << "\n";
    out << "sharp=" << (sharp ? 1 : 0) << "\n";
    out << "dither=" << (dither ? 1 : 0) << "\n";
    out << "sound=" << (sound ? 1 : 0) << "\n";
    out << "unlocked=" << unlocked << "\n";
    out << "difficulty=" << difficultyIndex(difficulty) << "\n";
    out << "best=" << best << "\n";
    out << "medals=";
    for (size_t i = 0; i < medals.size(); ++i) {
        if (i > 0) out << ",";
        out << medals[i];
    }
    out << "\n";
    out << "trophies=";
    bool first = true;
    for (const auto& t : trophies) {
        if (!first) out << ",";
        out << t;
        first = false;
    }
    out << "\n";
}

void GameModel::loadGame(bool attract) {
    static std::mt19937 rng{std::random_device{}()};
    std::uniform_int_distribution<int> dist(1, 1000000);
    auto g = std::make_unique<Game>(sortie, dist(rng), difficulty);
    g->attract = attract;
    game = std::move(g);
    if (onNewGame) onNewGame(*game);
}

void GameModel::select(int n) {
    if (n < 1 || n > unlocked || n == sortie) return;
    sortie = n;
    loadGame(true);
}

void GameModel::setDifficulty(Difficulty d) {
    if (difficulty == d) return;
    difficulty = d;
    saveSettings();
    if (screen == Screen::Menu) loadGame(true);
}

void GameModel::setSound(bool on) {
    sound = on;
    audio.muted.store(!sound, std::memory_order_relaxed);
    saveSettings();
}

void GameModel::start() {
    stick = {};
    stickHeld = false;
    throttle = 0.7f;
    rudder = 0.0f;
    external.reset();
    loadGame(false);
    audio.silence();
    audio.boom(0.35f);
    titleTime = 0.0f;
    screen = Screen::Title;
}

void GameModel::skipTitle() {
    if (screen == Screen::Title) screen = Screen::Playing;
}

void GameModel::pause() {
    if (screen == Screen::Playing) {
        screen = Screen::Paused;
        audio.silence();
    }
}

void GameModel::resume() {
    screen = Screen::Playing;
}

void GameModel::toMenu() {
    loadGame(true);
    screen = Screen::Menu;
    audio.silence();
}

void GameModel::finish() {
    audio.silence();
    newTrophies.clear();
    game->hitFlash = 0.0f;
    best = std::max(best, game->score());
    int idx = game->stage.id - 1;
    if (idx >= 0 && idx < static_cast<int>(medals.size())) {
        medals[idx] = std::max(medals[idx], static_cast<int>(game->medal()));
    }
    auto won = game->trophies();
    bool allGold = true;
    for (int m : medals) if (m != static_cast<int>(Medal::Gold)) allGold = false;
    if (allGold) won.push_back(Trophy::Ace);
    for (Trophy t : won) {
        const char* raw = trophyRawValue(t);
        if (trophies.find(raw) == trophies.end()) {
            newTrophies.push_back(t);
            trophies.insert(raw);
        }
    }
    if (game->outcome == Outcome::Success) {
        unlocked = std::min(std::max(unlocked, sortie + 1), Game::finalSortie());
    }
    saveSettings();
    screen = Screen::Debrief;
}

void GameModel::openReplay() {
    replay = std::make_unique<ReplayControl>(game.get());
    screen = Screen::Replay;
}

void GameModel::closeReplay() {
    replay.reset();
    screen = Screen::Debrief;
}

void GameModel::nextSortie() {
    sortie = std::min(sortie + 1, unlocked);
    start();
}

ExternalPress GameModel::readExternal(float dt, bool windowFocused) {
    auto f = external.read(dt, windowFocused);
    style = f.style;
    const auto& p = f.pressed;
    if (settingsOpen || trophiesOpen) {
        if (f.back || p.menu) {
            settingsOpen = false;
            trophiesOpen = false;
        }
        return {};
    }
    switch (screen) {
        case Screen::Playing:
            stick = f.stick;
            stickHeld = (f.stick.x != 0.0f || f.stick.y != 0.0f);
            rudder = f.rudder;
            throttle = clampf(throttle + f.power * dt * 1.8f, 0.0f, 1.0f);
            if (p.menu) { pause(); return {}; }
            if (p.top) { firstPerson = !firstPerson; saveSettings(); }
            if (p.right) game->dropBomb();
            if (p.bottom) game->releaseChaff();
            return {p.left, p.right, p.bottom};
        case Screen::Title:
            titleTime += dt;
            if (titleTime >= kTitleLength || f.go || f.back || p.right || p.menu) skipTitle();
            break;
        case Screen::Menu:
            if (loading) break;
            if (p.padLeft) select(sortie - 1);
            if (p.padRight) select(sortie + 1);
            if (p.padUp || p.padDown) {
                int next = difficultyIndex(difficulty) + (p.padUp ? 1 : -1);
                if (next >= 0 && next <= 3) setDifficulty(static_cast<Difficulty>(next));
            }
            if (f.go) start();
            break;
        case Screen::Paused:
            if (f.go || p.menu) resume();
            break;
        case Screen::Debrief:
            if (f.go) {
                if (game->outcome == Outcome::Success && !campaignDone()) nextSortie();
                else start();
            } else if (p.left) {
                openReplay();
            } else if (f.back) {
                toMenu();
            }
            break;
        case Screen::Replay:
            if (f.back) closeReplay();
            else if (f.go && replay) replay->toggle();
            else if (p.left && replay) replay->follow = !replay->follow;
            break;
    }
    return {};
}

FlightInput GameModel::flightInput() const {
    auto curve = [](float x) { return x * (0.45f + 0.55f * std::fabs(x)); };
    auto quick = [](float x) { return x * (0.65f + 0.35f * std::fabs(x)); };
    return {curve(stick.x), quick(stick.y) * (invert ? -1.0f : 1.0f), throttle, rudder};
}

} // namespace dws

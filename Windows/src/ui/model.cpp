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

std::vector<FlightLog::Bang> ReplayControl::advance(float dt, const V3& ear) {
    std::vector<FlightLog::Bang> bangs;
    if (playing) {
        float was = time;
        time = std::min(length(), time + dt * speed);
        bangs = game->log.bangs(was, time, ear);
        if (time >= length()) playing = false;
    }
    if (!touched) yaw += dt * 0.05f;
    V3 want = center_;
    if (follow) {
        if (auto s = game->log.sample(time)) want = s->pos;
    }
    float farDist = 3200.0f;
    if (auto fb = game->log.fireball(time, 1.2f + speed * 0.35f)) {
        farDist = std::max(farDist, (fb->radius + distance(want, fb->pos) * 0.5f) * 2.1f);
        want = follow ? (want + fb->pos) * 0.5f : fb->pos;
    }
    back_ += (farDist - back_) * std::min(1.0f, dt * 4.0f);
    focus_ += (want - focus_) * std::min(1.0f, dt * 6.0f);
    return bangs;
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
    float dist = (follow ? back_ : std::max(back_, radius_ * 2.3f)) / zoom;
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
    game = std::make_unique<Game>(sortie, 0, difficulty, airframe, false);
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
        else if (k == "airframe") airframe = airframeFromRaw(std::atoi(v.c_str()));
        else if (k == "best") best = std::max(0, std::atoi(v.c_str()));
        else if (k == "initials") initials = Initials(v);
        else if (k == "survivalBoard") board = ScoreBoard::deserialize(v);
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
    out << "airframe=" << static_cast<int>(airframe) << "\n";
    out << "best=" << best << "\n";
    out << "initials=" << initials.text() << "\n";
    out << "survivalBoard=" << board.serialize() << "\n";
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
    auto g = std::make_unique<Game>(sortie, dist(rng), difficulty, airframe, survivalMode && !attract);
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

void GameModel::setAirframe(Airframe a) {
    if (airframe == a) return;
    airframe = a;
    saveSettings();
    if (screen == Screen::Menu) game->refit(airframe);
}

void GameModel::setSound(bool on) {
    sound = on;
    audio.muted.store(!sound, std::memory_order_relaxed);
    saveSettings();
}

void GameModel::fly() {
    survivalMode = false;
    start();
}

void GameModel::startSurvival() {
    survivalMode = true;
    start();
    if (screen != Screen::Title) survivalMode = false;
}

void GameModel::start() {
    replay.reset();
    killCam.reset();
    if (locked(airframe)) {
        if (screen == Screen::Menu || (screen == Screen::Scores && !game->survival)) {
            audio.click();
            return;
        }
        airframe = Airframe::Striker;
        saveSettings();
    }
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

void GameModel::saveRun() {
    if (screen != Screen::Initials) return;
    place = board.add({
        initials.text(),
        game->score(),
        static_cast<int>(game->survived()),
        game->evaded,
        static_cast<int>(game->jet.kind),
        difficultyIndex(game->difficulty)
    });
    saveSettings();
    initials.slot = 0;
    screen = Screen::Scores;
}

void GameModel::toMenu() {
    replay.reset();
    killCam.reset();
    survivalMode = false;
    loadGame(true);
    screen = Screen::Menu;
    audio.silence();
}

void GameModel::flightOver() {
    auto kc = KillCam::create(*game);
    if (!kc) { finish(); return; }
    audio.silence();
    killCam = std::move(kc);
    screen = Screen::KillCam;
}

void GameModel::endKillCam() {
    if (screen != Screen::KillCam) return;
    if (killCam) {
        killCam->end();
        killCam.reset();
    }
    finish();
}

void GameModel::finish() {
    audio.silence();
    newTrophies.clear();
    newJet = false;
    game->hitFlash = 0.0f;
    game->flash = 0.0f;
    if (game->survival) {
        place.reset();
        initials.slot = 0;
        screen = board.accepts(game->score()) ? Screen::Initials : Screen::Scores;
        return;
    }
    best = std::max(best, game->score());
    bool hadGhost = ghostEarned();
    int idx = game->stage.id - 1;
    if (idx >= 0 && idx < static_cast<int>(medals.size())) {
        medals[idx] = std::max(medals[idx], static_cast<int>(game->medal()));
    }
    newJet = ghostEarned() && !hadGhost;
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
    if (game->outcome == Outcome::Success) openReplay();
    else screen = Screen::Debrief;
}

void GameModel::openReplay() {
    replay = std::make_unique<ReplayControl>(game.get());
    screen = Screen::Replay;
}

void GameModel::closeReplay() {
    replay.reset();
    screen = game->survival ? Screen::Scores : Screen::Debrief;
}

void GameModel::nextSortie() {
    sortie = std::min(sortie + 1, unlocked);
    start();
}

GameModel::Panel GameModel::currentPanel() const {
    if (settingsOpen) return Panel::Settings;
    if (trophiesOpen) return Panel::Trophies;
    switch (screen) {
        case Screen::Menu:     return Panel::Menu;
        case Screen::Title:    return Panel::Title;
        case Screen::Playing:  return Panel::Playing;
        case Screen::Paused:   return Panel::Paused;
        case Screen::Debrief:  return Panel::Debrief;
        case Screen::Replay:   return Panel::Replay;
        case Screen::Initials: return Panel::Initials;
        case Screen::Scores:   return Panel::Scores;
        case Screen::KillCam:  return Panel::KillCam;
    }
    return Panel::Menu;
}

void GameModel::entered(Panel p) {
    Panel from = lastPanel_;
    lastPanel_ = p;
    panelTime_ = 0.0f;
    menuPad_.reset();
    switch (p) {
        case Panel::Menu:
            focus = (from == Panel::Settings) ? MenuItem::Settings
                  : (from == Panel::Trophies) ? MenuItem::Trophies
                  : (from == Panel::Scores) ? MenuItem::Scores : MenuItem::Fly;
            break;
        case Panel::Paused:
            focus = (from == Panel::Settings) ? MenuItem::Settings
                  : (from == Panel::Trophies) ? MenuItem::Trophies : MenuItem::Resume;
            break;
        case Panel::Debrief:
            focus = (from == Panel::Replay) ? MenuItem::Replay : (canContinue() ? MenuItem::Next : MenuItem::Again);
            break;
        case Panel::Settings: focus = MenuItem::FirstPerson; break;
        case Panel::Trophies: focus = MenuItem::Done; break;
        case Panel::Replay:
            focus = (from == Panel::Debrief || from == Panel::Scores) ? MenuItem::Play
                  : (canContinue() ? MenuItem::Next : MenuItem::Again);
            break;
        case Panel::Scores:
            focus = (from == Panel::Replay) ? MenuItem::Replay : (game->survival ? MenuItem::Again : MenuItem::Survival);
            break;
        case Panel::Initials: focus = MenuItem::Done; break;
        default: break;
    }
}

std::vector<std::vector<MenuItem>> GameModel::menuGrid() const {
    switch (currentPanel()) {
        case Panel::Menu:
            return {{MenuItem::Survival, MenuItem::Scores}, {MenuItem::Mission}, {MenuItem::Level}, {MenuItem::Jet}, {MenuItem::Fly}, {MenuItem::Settings, MenuItem::Trophies}};
        case Panel::Paused:
            return {{MenuItem::Resume}, {MenuItem::Restart}, {MenuItem::Settings}, {MenuItem::Quit}};
        case Panel::Debrief: {
            std::vector<std::vector<MenuItem>> rows;
            if (canContinue()) rows.push_back({MenuItem::Next});
            rows.push_back({MenuItem::Again});
            rows.push_back({MenuItem::Replay});
            rows.push_back({MenuItem::Quit});
            return rows;
        }
        case Panel::Settings:
            return {
                {MenuItem::FirstPerson, sharp ? MenuItem::None : MenuItem::Dither},
                {MenuItem::Sharp,       sharp ? MenuItem::None : MenuItem::Wobble},
                {MenuItem::Invert,      MenuItem::Sound},
                {MenuItem::Fullscreen,  MenuItem::None},
                {MenuItem::Done}
            };
        case Panel::Trophies:
            return {{MenuItem::Done}};
        case Panel::Replay: {
            std::vector<std::vector<MenuItem>> rows = {{MenuItem::Follow, MenuItem::Done}};
            if (canContinue()) rows.push_back({MenuItem::Next});
            rows.push_back({MenuItem::Again});
            rows.push_back({MenuItem::Quit});
            rows.push_back({MenuItem::Play, MenuItem::Speed, MenuItem::Scrub});
            return rows;
        }
        case Panel::Scores:
            return game->survival
                ? std::vector<std::vector<MenuItem>>{{MenuItem::Again}, {MenuItem::Replay}, {MenuItem::Quit}}
                : std::vector<std::vector<MenuItem>>{{MenuItem::Survival}, {MenuItem::Quit}};
        case Panel::Initials:
            return {{MenuItem::Done}};
        default:
            return {};
    }
}

void GameModel::moveFocus(int dx, int dy) {
    auto rows = menuGrid();
    int r = -1, c = -1;
    for (int i = 0; i < static_cast<int>(rows.size()); ++i) {
        for (int j = 0; j < static_cast<int>(rows[i].size()); ++j) {
            if (rows[i][j] == focus) { r = i; c = j; break; }
        }
    }
    if (r < 0) {
        for (const auto& row : rows) {
            for (MenuItem m : row) if (m != MenuItem::None) { focus = m; return; }
        }
        return;
    }
    if (dy != 0) {
        int k = r + dy;
        while (k >= 0 && k < static_cast<int>(rows.size())) {
            if (c < static_cast<int>(rows[k].size()) && rows[k][c] != MenuItem::None) {
                focus = rows[k][c];
                return;
            }
            for (int j = static_cast<int>(rows[k].size()) - 1; j >= 0; --j) {
                if (rows[k][j] != MenuItem::None) { focus = rows[k][j]; return; }
            }
            k += dy;
        }
        return;
    }
    if (focus == MenuItem::Mission || focus == MenuItem::Fly) {
        select(sortie + dx);
        return;
    }
    if (focus == MenuItem::Level) {
        int nd = difficultyIndex(difficulty) + dx;
        if (nd >= 0 && nd <= 3) setDifficulty(static_cast<Difficulty>(nd));
        return;
    }
    if (focus == MenuItem::Jet) {
        setAirframe(dx < 0 ? Airframe::Striker : Airframe::Ghost);
        return;
    }
    if (focus == MenuItem::Scrub && replay) {
        replay->playing = false;
        replay->time = clampf(replay->time + static_cast<float>(dx) * replay->length() / 40.0f, 0.0f, replay->length());
        return;
    }
    int k = c + dx;
    while (k >= 0 && k < static_cast<int>(rows[r].size())) {
        if (rows[r][k] != MenuItem::None) { focus = rows[r][k]; return; }
        k += dx;
    }
    int col = c + dx;
    int bestRow = -1, bestDist = 999;
    for (int i = 0; i < static_cast<int>(rows.size()); ++i) {
        if (col >= 0 && col < static_cast<int>(rows[i].size()) && rows[i][col] != MenuItem::None) {
            int dist = std::abs(i - r);
            if (dist < bestDist) { bestDist = dist; bestRow = i; }
        }
    }
    if (bestRow >= 0) focus = rows[bestRow][col];
}

void GameModel::activate(MenuItem item) {
    switch (item) {
        case MenuItem::Mission:
        case MenuItem::Level:
        case MenuItem::Jet:
        case MenuItem::Fly:         fly(); break;
        case MenuItem::Restart:
        case MenuItem::Again:       start(); break;
        case MenuItem::Settings:    settingsOpen = true; break;
        case MenuItem::Trophies:    trophiesOpen = true; break;
        case MenuItem::Resume:      resume(); break;
        case MenuItem::Survival:    startSurvival(); break;
        case MenuItem::Scores:      screen = Screen::Scores; break;
        case MenuItem::Quit:
            if (screen == Screen::Scores && !game->survival) screen = Screen::Menu;
            else toMenu();
            break;
        case MenuItem::Next:        nextSortie(); break;
        case MenuItem::Replay:      openReplay(); break;
        case MenuItem::FirstPerson: firstPerson = !firstPerson; saveSettings(); break;
        case MenuItem::Sharp:       sharp = !sharp; saveSettings(); break;
        case MenuItem::Invert:      invert = !invert; saveSettings(); break;
        case MenuItem::Fullscreen:  if (onToggleFullscreen) onToggleFullscreen(); break;
        case MenuItem::Dither:      if (!sharp) { dither = !dither; saveSettings(); } break;
        case MenuItem::Wobble:      if (!sharp) { wobble = !wobble; saveSettings(); } break;
        case MenuItem::Sound:       setSound(!sound); break;
        case MenuItem::Done:
            if (settingsOpen || trophiesOpen) { settingsOpen = false; trophiesOpen = false; }
            else if (screen == Screen::Initials) saveRun();
            else closeReplay();
            break;
        case MenuItem::Follow:      if (replay) { replay->follow = !replay->follow; replay->zoom = 1.0f; } break;
        case MenuItem::Play:
        case MenuItem::Scrub:       if (replay) replay->toggle(); break;
        case MenuItem::Speed:       if (replay) replay->cycleSpeed(); break;
        default: break;
    }
}

ExternalPress GameModel::readExternal(float dt, bool windowFocused) {
    external.typing = (screen == Screen::Initials);
    auto f = external.read(dt, windowFocused);
    style = f.style;
    const auto& p = f.pressed;

    Panel cur = currentPanel();
    if (cur != lastPanel_) entered(cur);
    panelTime_ += dt;
    bool results = (cur == Panel::Debrief || cur == Panel::Replay || cur == Panel::Initials || cur == Panel::Scores);
    bool go = f.go && (panelTime_ > 0.8f || !results);
    bool back = f.back && (panelTime_ > 0.8f || !results);

    bool inMenu = (cur != Panel::Playing && cur != Panel::Title && cur != Panel::KillCam && cur != Panel::Initials && !loading);
    if (inMenu) {
        auto [dx, dy] = menuPad_.step(dt, f.menu.x, f.menu.y);
        if (dx != 0 || dy != 0) moveFocus(dx, dy);
    }

    if (settingsOpen || trophiesOpen) {
        if (back || p.menu) {
            settingsOpen = false;
            trophiesOpen = false;
        } else if (go) {
            activate(focus);
        }
        return {};
    }

    switch (screen) {
        case Screen::Playing:
            stick = f.stick;
            stickHeld = (f.stick.x != 0.0f || f.stick.y != 0.0f);
            rudder = f.rudder;
            throttle = controlIsPad(f.style)
                ? PadPower::step(throttle, f.power, 1.8f, dt)
                : clampf(throttle + f.power * dt * 1.8f, 0.0f, 1.0f);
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
            if (!loading && go) activate(focus);
            break;
        case Screen::Paused:
            if (back || p.menu) resume();
            else if (go) activate(focus);
            break;
        case Screen::Debrief:
            if (go) activate(focus);
            else if (p.left) openReplay();
            else if (back) toMenu();
            break;
        case Screen::Replay:
            if (back) closeReplay();
            else if (go) activate(focus);
            else if (p.left && replay) replay->follow = !replay->follow;
            break;
        case Screen::Scores:
            if (go) activate(focus);
            else if (p.left && game->survival) openReplay();
            else if (back) {
                if (game->survival) toMenu();
                else screen = Screen::Menu;
            }
            break;
        case Screen::KillCam:
            if (panelTime_ > 0.4f && (f.go || f.back || p.bottom || p.right || p.menu)) endKillCam();
            break;
        case Screen::Initials:
            if (panelTime_ <= 0.8f) return {};
            for (char c : f.typed) initials.type(c);
            {
                auto [dx, dy] = menuPad_.step(dt, f.menu.x, f.menu.y);
                if (dy != 0) initials.turn(-dy);
                else if (dx != 0) initials.move(dx);
            }
            if (back) initials.move(-1);
            else if (go) {
                if (controlIsPad(f.style) && initials.slot < 2) initials.move(1);
                else saveRun();
            }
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

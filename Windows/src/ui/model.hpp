#pragma once

#include <memory>
#include <vector>
#include <set>
#include <string>
#include <functional>
#include "../core/game.hpp"
#include "../render/renderer.hpp"
#include "audio.hpp"
#include "input.hpp"

namespace dws {

enum class Screen { Menu, Title, Playing, Paused, Debrief, Replay };

class ReplayControl {
public:
    static constexpr float kSpeeds[5] = {1.0f, 5.0f, 10.0f, 20.0f, 40.0f};
    float time = 0.0f;
    bool playing = true;
    float speed = 5.0f;
    bool follow = true;
    const Game* game = nullptr;
    float yaw = 0.7f, pitch = 0.62f, zoom = 1.0f;
    bool touched = false;

    explicit ReplayControl(const Game* g);
    const FlightLog& log() const { return game->log; }
    float length() const { return std::max(1.0f, game->log.length); }

    void advance(float dt);
    void toggle();
    void cycleSpeed();
    Camera camera(float aspect) const;

private:
    V3 center_{};
    float radius_ = 5000.0f;
    V3 focus_{};
};

struct ExternalPress {
    bool map = false;
    bool bomb = false;
    bool chaff = false;
};

class GameModel {
public:
    static constexpr float kTitleLength = 3.0f;

    Screen screen = Screen::Menu;
    int sortie = 1;
    bool invert = false;
    bool firstPerson = false;
    bool wobble = true;
    bool sharp = false;
    bool dither = true;
    bool sound = true;
    int unlocked = 1;
    Difficulty difficulty = Difficulty::Medium;
    int best = 0;

    std::vector<int> medals;
    std::set<std::string> trophies;
    std::vector<Trophy> newTrophies;
    std::unique_ptr<ReplayControl> replay;

    std::unique_ptr<Game> game;
    std::function<void(const Game&)> onNewGame;
    AudioEngine audio;

    V2 stick{};
    bool stickHeld = false;
    float throttle = 0.7f;
    float rudder = 0.0f;
    bool loading = true;
    ExternalInput external;
    ControlStyle style = ControlStyle::Keyboard;
    bool settingsOpen = false;
    bool trophiesOpen = false;
    float titleTime = 0.0f;

    GameModel();

    Medal medal(int n) const {
        int id = Stage::number(n).id;
        if (id < 1 || id > static_cast<int>(medals.size())) return Medal::None;
        return static_cast<Medal>(clampf(static_cast<float>(medals[id - 1]), 0.0f, 3.0f));
    }

    void saveSettings();
    void loadSettings();

    void select(int n);
    void setDifficulty(Difficulty d);
    void setSound(bool on);
    void start();
    void skipTitle();
    void pause();
    void resume();
    void toMenu();
    void finish();
    void openReplay();
    void closeReplay();
    bool campaignDone() const { return game->outcome == Outcome::Success && sortie == Game::finalSortie(); }
    void nextSortie();

    ExternalPress readExternal(float dt, bool windowFocused);
    FlightInput flightInput() const;

private:
    void loadGame(bool attract);
    static std::wstring saveFilePath();
};

} // namespace dws

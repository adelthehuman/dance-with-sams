#pragma once

#include <memory>
#include <vector>
#include <set>
#include <string>
#include <optional>
#include <functional>
#include "../core/game.hpp"
#include "../core/killcam.hpp"
#include "../core/pad_input.hpp"
#include "../render/renderer.hpp"
#include "audio.hpp"
#include "input.hpp"

namespace dws {

enum class Screen { Menu, Title, Playing, Paused, Debrief, Replay, Initials, Scores, KillCam };

enum class MenuItem {
    None,
    Mission, Level, Jet, Fly, Settings, Trophies,
    Resume, Restart, Quit, Next, Again, Replay,
    FirstPerson, Sharp, Invert, Fullscreen, Dither, Wobble, Sound, Done,
    Follow, Play, Speed, Scrub,
    Survival, Scores
};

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

    std::vector<FlightLog::Bang> advance(float dt, const V3& ear);
    void toggle();
    void cycleSpeed();
    Camera camera(float aspect) const;

private:
    V3 center_{};
    float radius_ = 5000.0f;
    V3 focus_{};
    float back_ = 3200.0f;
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
    Airframe airframe = Airframe::Striker;
    int best = 0;

    std::vector<int> medals;
    std::set<std::string> trophies;
    std::vector<Trophy> newTrophies;
    bool newJet = false;

    ScoreBoard board;
    Initials initials{"AAA"};
    std::optional<int> place;
    bool survivalMode = false;

    std::unique_ptr<ReplayControl> replay;
    std::unique_ptr<KillCam> killCam;

    std::unique_ptr<Game> game;
    std::function<void(const Game&)> onNewGame;
    std::function<void()> onToggleFullscreen;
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

    MenuItem focus = MenuItem::Fly;

    GameModel();

    Medal medal(int n) const {
        int id = Stage::number(n).id;
        if (id < 1 || id > static_cast<int>(medals.size())) return Medal::None;
        return static_cast<Medal>(clampf(static_cast<float>(medals[id - 1]), 0.0f, 3.0f));
    }

    bool ghostEarned() const { return medal(Game::finalSortie()) != Medal::None; }
    bool locked(Airframe k) const { return k == Airframe::Ghost && !ghostEarned(); }
    bool campaignDone() const { return game->outcome == Outcome::Success && sortie == Game::finalSortie(); }
    bool canContinue() const { return game->outcome == Outcome::Success && !campaignDone() && sortie < unlocked; }

    MenuItem cursor() const { return focus; }

    void saveSettings();
    void loadSettings();

    void select(int n);
    void setDifficulty(Difficulty d);
    void setAirframe(Airframe a);
    void setSound(bool on);
    void fly();
    void startSurvival();
    void start();
    void skipTitle();
    void pause();
    void resume();
    void saveRun();
    void toMenu();
    void flightOver();
    void endKillCam();
    void finish();
    void openReplay();
    void closeReplay();
    void nextSortie();

    ExternalPress readExternal(float dt, bool windowFocused);
    FlightInput flightInput() const;

private:
    enum class Panel { Menu, Title, Playing, Paused, Debrief, Replay, Initials, Scores, KillCam, Settings, Trophies };

    MenuPad menuPad_;
    Panel lastPanel_ = Panel::Menu;
    float panelTime_ = 0.0f;

    Panel currentPanel() const;
    void entered(Panel p);
    std::vector<std::vector<MenuItem>> menuGrid() const;
    void moveFocus(int dx, int dy);
    void activate(MenuItem item);

    void loadGame(bool attract);
    static std::wstring saveFilePath();
};

} // namespace dws

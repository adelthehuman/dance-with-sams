#pragma once

#include <unordered_set>
#include <vector>
#include <utility>
#include "../core/math.hpp"
#include "../core/key_stick.hpp"

namespace dws {

enum class ControlStyle : int {
    Keyboard = 0,
    Xbox = 1,
    PlayStation = 2,
    Nintendo = 3
};

inline bool controlIsPad(ControlStyle s) {
    return s != ControlStyle::Keyboard;
}

struct ControlLabels {
    const char* bomb;
    const char* chaff;
    const char* map;
    const char* camera;
    const char* rudderL;
    const char* rudderR;
    const char* power;
    const char* steer;
    const char* move;
    const char* go;
    const char* back;
    const char* pause;
};

inline ControlLabels controlLabels(ControlStyle s) {
    switch (s) {
        case ControlStyle::Keyboard:
            return {"SPACE", "SHIFT", "M", "C", "LEFT", "RIGHT", "UP / DOWN", "WASD", "ARROWS", "RETURN", "ESC", "ESC"};
        case ControlStyle::Xbox:
            return {"B", "A", "X", "Y", "LB", "RB", "LT / RT", "LEFT STICK", "D-PAD / STICK", "A", "B", "MENU"};
        case ControlStyle::PlayStation:
            return {"O", "X", "SQ", "TRI", "L1", "R1", "L2 / R2", "LEFT STICK", "D-PAD / STICK", "X", "O", "OPTIONS"};
        case ControlStyle::Nintendo:
            return {"A", "B", "Y", "X", "L", "R", "ZL / ZR", "LEFT STICK", "D-PAD / STICK", "B", "A", "+"};
    }
    return controlLabels(ControlStyle::Keyboard);
}

class ExternalInput {
public:
    struct Buttons {
        bool bottom = false, right = false, left = false, top = false, menu = false;
        bool padLeft = false, padRight = false, padUp = false, padDown = false;

        bool operator==(const Buttons& o) const {
            return bottom == o.bottom && right == o.right && left == o.left && top == o.top && menu == o.menu
                && padLeft == o.padLeft && padRight == o.padRight && padUp == o.padUp && padDown == o.padDown;
        }
        bool operator!=(const Buttons& o) const { return !(*this == o); }
    };

    struct Frame {
        ControlStyle style = ControlStyle::Keyboard;
        V2 stick{};
        float rudder = 0.0f;
        float power = 0.0f;
        Buttons pressed{};
        bool go = false;
        bool back = false;
        std::vector<char> typed;
        V2 menu{}; // held direction for menus: x right, y down
    };

    bool typing = false;

    ExternalInput();
    void tap(int vk) { tapped_.insert(vk); }
    void reset() { keys_.centre(); tapped_.clear(); }
    ControlStyle style() const { return style_; }
    Frame read(float dt, bool windowFocused);

private:
    ControlStyle style_ = ControlStyle::Keyboard;
    KeyStick keys_;
    Buttons oldPad_{}, oldKeys_{};
    bool oldGo_ = false;
    std::unordered_set<int> tapped_;
    std::unordered_set<int> oldLetters_;
    int activeXInputSlot_ = -1;
    bool joyConnected_ = false;
    float probeCooldown_ = 0.0f;

    static V2 deadZone(const V2& v);
    bool pollGamepad(float dt, Buttons& pad, V2& stick, V2& aim, float& rudder, float& power, ControlStyle& outKind);
};

} // namespace dws

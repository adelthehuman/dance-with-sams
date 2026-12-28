#include "input.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <xinput.h>
#include <mmsystem.h>
#include <cmath>
#include <algorithm>
#include <string>

namespace dws {

namespace {
using XInputGetStateFn = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);
XInputGetStateFn gXInputGetState = nullptr;
bool gXInputLoaded = false;

void ensureXInputLoaded() {
    if (gXInputLoaded) return;
    gXInputLoaded = true;
    HMODULE mod = LoadLibraryW(L"xinput1_4.dll");
    if (!mod) mod = LoadLibraryW(L"xinput9_1_0.dll");
    if (!mod) mod = LoadLibraryW(L"xinput1_3.dll");
    if (mod) {
        gXInputGetState = reinterpret_cast<XInputGetStateFn>(reinterpret_cast<void*>(GetProcAddress(mod, "XInputGetState")));
    }
}
} // namespace

ExternalInput::ExternalInput() {
    ensureXInputLoaded();
}

V2 ExternalInput::deadZone(const V2& v) {
    float l = length(v);
    constexpr float dead = 0.1f;
    if (l < dead) return {0.0f, 0.0f};
    return (v / l) * std::min(1.0f, (l - dead) / (0.95f - dead));
}

bool ExternalInput::pollGamepad(float dt, Buttons& pad, V2& stick, V2& aim, float& rudder, float& power, ControlStyle& outKind) {
    probeCooldown_ -= dt;
    bool shouldProbe = (probeCooldown_ <= 0.0f);
    if (shouldProbe) probeCooldown_ = 1.0f;

    auto readXInput = [&](DWORD idx) -> bool {
        if (!gXInputGetState) return false;
        XINPUT_STATE st{};
        if (gXInputGetState(idx, &st) != ERROR_SUCCESS) return false;
        const auto& g = st.Gamepad;
        outKind = ControlStyle::Xbox;
        pad.bottom = (g.wButtons & XINPUT_GAMEPAD_A) != 0;
        pad.right  = (g.wButtons & XINPUT_GAMEPAD_B) != 0;
        pad.left   = (g.wButtons & XINPUT_GAMEPAD_X) != 0;
        pad.top    = (g.wButtons & XINPUT_GAMEPAD_Y) != 0;
        pad.menu   = (g.wButtons & (XINPUT_GAMEPAD_START | XINPUT_GAMEPAD_BACK)) != 0;
        pad.padLeft  = (g.wButtons & XINPUT_GAMEPAD_DPAD_LEFT) != 0;
        pad.padRight = (g.wButtons & XINPUT_GAMEPAD_DPAD_RIGHT) != 0;
        pad.padUp    = (g.wButtons & XINPUT_GAMEPAD_DPAD_UP) != 0;
        pad.padDown  = (g.wButtons & XINPUT_GAMEPAD_DPAD_DOWN) != 0;

        float lx = static_cast<float>(g.sThumbLX) / 32767.0f;
        float ly = static_cast<float>(g.sThumbLY) / 32767.0f;
        stick = deadZone({lx, -ly});
        float dx = (pad.padRight ? 1.0f : 0.0f) - (pad.padLeft ? 1.0f : 0.0f);
        float dy = (pad.padDown ? 1.0f : 0.0f) - (pad.padUp ? 1.0f : 0.0f);
        aim = stick + V2{dx, dy};
        rudder = ((g.wButtons & XINPUT_GAMEPAD_RIGHT_SHOULDER) ? 1.0f : 0.0f)
               - ((g.wButtons & XINPUT_GAMEPAD_LEFT_SHOULDER) ? 1.0f : 0.0f);
        power = (static_cast<float>(g.bRightTrigger) - static_cast<float>(g.bLeftTrigger)) / 255.0f;
        if (std::fabs(power) < 0.06f) power = 0.0f;
        return true;
    };

    if (activeXInputSlot_ >= 0) {
        if (readXInput(static_cast<DWORD>(activeXInputSlot_))) return true;
        activeXInputSlot_ = -1;
    } else if (shouldProbe && gXInputGetState) {
        for (DWORD idx = 0; idx < 4; ++idx) {
            if (readXInput(idx)) {
                activeXInputSlot_ = static_cast<int>(idx);
                joyConnected_ = false;
                return true;
            }
        }
    }

    if (!joyConnected_ && !shouldProbe) return false;

    JOYINFOEX ji{};
    ji.dwSize = sizeof(ji);
    ji.dwFlags = JOY_RETURNALL;
    if (joyGetPosEx(JOYSTICKID1, &ji) == JOYERR_NOERROR) {
        joyConnected_ = true;
        JOYCAPSW caps{};
        outKind = ControlStyle::Xbox;
        if (joyGetDevCapsW(JOYSTICKID1, &caps, sizeof(caps)) == JOYERR_NOERROR) {
            std::wstring name(caps.szPname);
            if (name.find(L"DualSense") != std::wstring::npos || name.find(L"DualShock") != std::wstring::npos
                || name.find(L"Wireless Controller") != std::wstring::npos || name.find(L"PlayStation") != std::wstring::npos) {
                outKind = ControlStyle::PlayStation;
            } else if (name.find(L"Switch") != std::wstring::npos || name.find(L"Nintendo") != std::wstring::npos
                       || name.find(L"Pro Controller") != std::wstring::npos) {
                outKind = ControlStyle::Nintendo;
            }
        }
        float lx = (static_cast<float>(ji.dwXpos) / 32767.5f) - 1.0f;
        float ly = (static_cast<float>(ji.dwYpos) / 32767.5f) - 1.0f;
        stick = deadZone({lx, ly});
        if (outKind == ControlStyle::PlayStation) {
            pad.left   = (ji.dwButtons & (1u << 0)) != 0;
            pad.bottom = (ji.dwButtons & (1u << 1)) != 0;
            pad.right  = (ji.dwButtons & (1u << 2)) != 0;
            pad.top    = (ji.dwButtons & (1u << 3)) != 0;
            rudder = ((ji.dwButtons & (1u << 5)) ? 1.0f : 0.0f) - ((ji.dwButtons & (1u << 4)) ? 1.0f : 0.0f);
            pad.menu = (ji.dwButtons & (1u << 9)) != 0;
            float l2 = (ji.dwButtons & (1u << 6)) ? 1.0f : 0.0f;
            float r2 = (ji.dwButtons & (1u << 7)) ? 1.0f : 0.0f;
            power = r2 - l2;
        } else {
            pad.bottom = (ji.dwButtons & (1u << 0)) != 0;
            pad.right  = (ji.dwButtons & (1u << 1)) != 0;
            pad.left   = (ji.dwButtons & (1u << 2)) != 0;
            pad.top    = (ji.dwButtons & (1u << 3)) != 0;
            rudder = ((ji.dwButtons & (1u << 5)) ? 1.0f : 0.0f) - ((ji.dwButtons & (1u << 4)) ? 1.0f : 0.0f);
            pad.menu = (ji.dwButtons & ((1u << 7) | (1u << 9))) != 0;
            power = 0.0f;
        }
        if (ji.dwPOV != JOY_POVCENTERED && ji.dwPOV <= 36000) {
            pad.padUp    = (ji.dwPOV <= 4500 || ji.dwPOV >= 31500);
            pad.padRight = (ji.dwPOV >= 4500 && ji.dwPOV <= 13500);
            pad.padDown  = (ji.dwPOV >= 13500 && ji.dwPOV <= 22500);
            pad.padLeft  = (ji.dwPOV >= 22500 && ji.dwPOV <= 31500);
        }
        float dx = (pad.padRight ? 1.0f : 0.0f) - (pad.padLeft ? 1.0f : 0.0f);
        float dy = (pad.padDown ? 1.0f : 0.0f) - (pad.padUp ? 1.0f : 0.0f);
        aim = stick + V2{dx, dy};
        return true;
    }
    joyConnected_ = false;
    return false;
}

ExternalInput::Frame ExternalInput::read(float dt, bool windowFocused) {
    Frame f;
    Buttons pad{}, key{};
    bool go = false;
    V2 padStick{}, aim{};
    float padRudder = 0.0f, padPower = 0.0f, keyRudder = 0.0f, keyPower = 0.0f;
    bool keysUsed = false;

    if (windowFocused) {
        ControlStyle padKind = ControlStyle::Xbox;
        if (pollGamepad(dt, pad, padStick, aim, padRudder, padPower, padKind)) {
            if (pad != oldPad_ || length(padStick) > 0.2f || padRudder != 0.0f || std::fabs(padPower) > 0.1f) {
                style_ = padKind;
            }
        } else if (style_ != ControlStyle::Keyboard) {
            style_ = ControlStyle::Keyboard;
        }

        auto isDown = [&](int vk) -> bool {
            return tapped_.count(vk) > 0 || (GetAsyncKeyState(vk) & 0x8000) != 0;
        };
        bool sysMod = ((GetAsyncKeyState(VK_MENU) & 0x8000) != 0)
                   || ((GetAsyncKeyState(VK_LWIN) & 0x8000) != 0)
                   || ((GetAsyncKeyState(VK_RWIN) & 0x8000) != 0)
                   || ((GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0);
        if (!sysMod) {
            std::unordered_set<int> held;
            for (int vk = 'A'; vk <= 'Z'; ++vk) {
                if (isDown(vk)) held.insert(vk);
            }
            if (typing) {
                for (int vk = 'A'; vk <= 'Z'; ++vk) {
                    if (held.count(vk) && !oldLetters_.count(vk)) {
                        f.typed.push_back(static_cast<char>(vk));
                    }
                }
            }
            oldLetters_ = std::move(held);

            float wx = typing ? 0.0f : ((isDown('D') ? 1.0f : 0.0f) - (isDown('A') ? 1.0f : 0.0f));
            float wy = typing ? 0.0f : ((isDown('S') ? 1.0f : 0.0f) - (isDown('W') ? 1.0f : 0.0f));
            keys_.step(dt, wx, wy);
            keyRudder = (isDown(VK_RIGHT) ? 1.0f : 0.0f) - (isDown(VK_LEFT) ? 1.0f : 0.0f);
            keyPower  = (isDown(VK_UP) ? 1.0f : 0.0f) - (isDown(VK_DOWN) ? 1.0f : 0.0f);
            aim += V2{wx + keyRudder, wy - keyPower};
            key.right    = isDown(VK_SPACE);
            key.bottom   = isDown(VK_SHIFT) || isDown(VK_LSHIFT) || isDown(VK_RSHIFT);
            key.left     = !typing && isDown('M');
            key.top      = !typing && isDown('C');
            key.menu     = typing ? (isDown(VK_ESCAPE) || isDown(VK_BACK)) : (isDown(VK_ESCAPE) || isDown('P'));
            key.padLeft  = isDown(VK_LEFT);
            key.padRight = isDown(VK_RIGHT);
            key.padUp    = isDown(VK_UP);
            key.padDown  = isDown(VK_DOWN);
            go           = isDown(VK_RETURN);
            keysUsed = wx != 0.0f || wy != 0.0f || keyRudder != 0.0f || keyPower != 0.0f || go || !f.typed.empty() || key != Buttons{};
        } else {
            keys_.centre();
            oldLetters_.clear();
        }
    } else {
        keys_.centre();
        oldLetters_.clear();
    }
    tapped_.clear();
    if (keysUsed) style_ = ControlStyle::Keyboard;

    f.style = style_;
    f.menu = clamp(aim, V2{-1.0f, -1.0f}, V2{1.0f, 1.0f});
    f.stick = clamp(padStick + V2{keys_.x, keys_.y}, V2{-1.0f, -1.0f}, V2{1.0f, 1.0f});
    f.rudder = clampf(padRudder + keyRudder, -1.0f, 1.0f);
    f.power = clampf(padPower + keyPower, -1.0f, 1.0f);

    auto edge = [&](bool pNow, bool pOld, bool kNow, bool kOld) {
        return (pNow && !pOld) || (kNow && !kOld);
    };
    f.pressed.bottom   = edge(pad.bottom, oldPad_.bottom, key.bottom, oldKeys_.bottom);
    f.pressed.right    = edge(pad.right, oldPad_.right, key.right, oldKeys_.right);
    f.pressed.left     = edge(pad.left, oldPad_.left, key.left, oldKeys_.left);
    f.pressed.top      = edge(pad.top, oldPad_.top, key.top, oldKeys_.top);
    f.pressed.menu     = edge(pad.menu, oldPad_.menu, key.menu, oldKeys_.menu);
    f.pressed.padLeft  = edge(pad.padLeft, oldPad_.padLeft, key.padLeft, oldKeys_.padLeft);
    f.pressed.padRight = edge(pad.padRight, oldPad_.padRight, key.padRight, oldKeys_.padRight);
    f.pressed.padUp    = edge(pad.padUp, oldPad_.padUp, key.padUp, oldKeys_.padUp);
    f.pressed.padDown  = edge(pad.padDown, oldPad_.padDown, key.padDown, oldKeys_.padDown);

    f.go = (go && !oldGo_) || (pad.bottom && !oldPad_.bottom);
    f.back = (key.menu && !oldKeys_.menu) || (pad.right && !oldPad_.right);

    oldPad_ = pad;
    oldKeys_ = key;
    oldGo_ = go;
    return f;
}

} // namespace dws

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <mmsystem.h>
#include <wincodec.h>
#ifdef near
#undef near
#endif
#ifdef far
#undef far
#endif
#include <chrono>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <random>
#include <string>
#include <vector>
#include <array>
#include <algorithm>
#include "../render/renderer.hpp"
#include "model.hpp"
#include "hud.hpp"

using namespace dws;

namespace {

constexpr int kResAppIcon = 100;

struct AppState {
    HWND hwnd = nullptr;
    Renderer renderer;
    GameModel model;
    HudAndUI hud;

    Quat camRot = Quat::identity();
    Camera lastCam{};
    std::optional<V3> deathCam;
    std::array<const FlightLog::Track*, AudioEngine::kVoices> hissing{};

    bool fullscreen = false;
    WINDOWPLACEMENT savedPlacement{sizeof(WINDOWPLACEMENT)};
    DWORD savedStyle = 0;

    bool leftMouseDown = false;
    bool running = true;
    int pendingW = 0, pendingH = 0;

    std::mt19937 shakeRng{12345};

    void toggleFullscreen() {
        if (!fullscreen) {
            savedStyle = static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_STYLE));
            GetWindowPlacement(hwnd, &savedPlacement);
            MONITORINFO mi{sizeof(MONITORINFO)};
            GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi);
            SetWindowLongPtrW(hwnd, GWL_STYLE, savedStyle & ~WS_OVERLAPPEDWINDOW);
            SetWindowPos(hwnd, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top,
                         mi.rcMonitor.right - mi.rcMonitor.left,
                         mi.rcMonitor.bottom - mi.rcMonitor.top,
                         SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
            fullscreen = true;
        } else {
            SetWindowLongPtrW(hwnd, GWL_STYLE, savedStyle);
            SetWindowPlacement(hwnd, &savedPlacement);
            SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
            fullscreen = false;
        }
    }

    Camera buildCamera(const Game& g, float dt, bool fp, float aspect) {
        Camera c;
        c.aspect = aspect;
        const Aircraft& j = g.jet;
        V3 jPos = g.renderJetPos();
        Quat jRot = g.renderJetRot();
        float rTime = g.renderTime();
        if (g.attract) {
            float a = rTime * 0.12f;
            V3 off{std::cos(a) * 30.0f, 7.0f + 4.0f * std::sin(a * 0.7f), std::sin(a) * 30.0f};
            c.pos = jPos + off;
            c.rot = Quat::fromAngleAxis(0.36f, {0, 1, 0}) * Camera::look(-off) * Quat::fromAngleAxis(-0.13f, {1, 0, 0});
            c.tanY = 0.46f;
            return c;
        }
        if (fp) {
            c.rot = jRot;
            c.pos = jPos + jRot.act({0, 0, -1}) * 3.2f + jRot.act({0, 1, 0}) * 1.3f;
            c.tanY = std::tan(0.5f * 52.0f * kPi / 180.0f);
            camRot = jRot;
        } else if (j.alive) {
            camRot = slerp(camRot, jRot, 1.0f - std::exp(-dt * 5.5f)).normalized();
            c.rot = camRot;
            c.tanY = std::tan(0.5f * (56.0f + 8.0f * std::max(0.0f, j.engine - 0.8f) * 5.0f) * kPi / 180.0f);
            c.pos = jPos - camRot.act({0, 0, -1}) * 24.0f + camRot.act({0, 1, 0}) * 8.6f;
        } else {
            if (!deathCam.has_value()) {
                deathCam = jPos - normalize(j.vel) * 90.0f + V3{0, 45.0f, 0};
            }
            c.pos = *deathCam;
            c.rot = Camera::look(jPos - c.pos);
            c.tanY = 0.5f;
        }
        c.pos.y = std::max(c.pos.y, g.terrain.surface(c.pos) + 2.5f);
        float s = g.shake * g.shake * 0.05f;
        if (s > 0.0f && model.screen == Screen::Playing) {
            std::uniform_real_distribution<float> dist(-s, s);
            c.rot = c.rot * Quat::fromAngleAxis(dist(shakeRng), {1, 0, 0})
                          * Quat::fromAngleAxis(dist(shakeRng), {0, 0, 1});
        }
        return c;
    }

    void handleEvents(Game& g) {
        for (const auto& e : g.events) {
            switch (e.kind) {
                case GameEvent::Kind::BombAway:  model.audio.click(); break;
                case GameEvent::Kind::NoBombs:   g.say("NO BOMBS LEFT", 1.5f); break;
                case GameEvent::Kind::Explosion: model.audio.boom(e.value, e.pitch, e.far); break;
                case GameEvent::Kind::Thunder:   model.audio.thunder(e.value, e.pitch, e.far); break;
                case GameEvent::Kind::Chaff:     model.audio.click(); break;
                case GameEvent::Kind::Touchdown: model.audio.boom(0.25f); break;
                case GameEvent::Kind::Serviced:  model.audio.click(); break;
                default: break;
            }
        }
        g.events.clear();
    }

    void updateSound(const Game& g) {
        auto& a = model.audio;
        if (g.attract || !g.jet.alive) {
            a.silence();
            hissing.fill(nullptr);
            return;
        }

        CIWS::Heard bestGun{0.0f, 1.0f, 0.0f};
        for (const auto& gun : g.guns) {
            auto h = gun->heard(g.jet);
            if (h.level > bestGun.level) bestGun = h;
        }
        a.hush.store(false, std::memory_order_relaxed);
        a.guns.store(bestGun.level, std::memory_order_relaxed);
        if (bestGun.level > 0.0f) {
            a.gunPitch.store(bestGun.pitch, std::memory_order_relaxed);
            a.gunFar.store(bestGun.far, std::memory_order_relaxed);
        }

        a.rain.store(g.stage.sky == Sky::Rain ? 1.0f : (g.stage.sky == Sky::Storm ? 1.7f : 0.0f), std::memory_order_relaxed);
        a.engineLevel.store(0.35f + g.jet.engine * 0.65f, std::memory_order_relaxed);
        a.afterburner.store(g.jet.afterburner() ? 1.0f : 0.0f, std::memory_order_relaxed);

        struct HeardTrack {
            const FlightLog::Track* track;
            float level, pitch, far;
        };
        std::vector<HeardTrack> heard;
        for (const auto& tr : g.log.tracks) {
            if (!tr->lit.has_value()) continue;
            float endT = tr->end.has_value() ? *tr->end : g.time;
            if (g.time - endT >= Acoustics::kHissRange / Acoustics::kHissSpeed) continue;
            if (auto h = Acoustics::hiss(*tr, g.time, g.jet)) {
                heard.push_back({tr.get(), h->level, h->pitch, h->far});
            }
        }
        std::sort(heard.begin(), heard.end(), [](const HeardTrack& x, const HeardTrack& y) { return x.level > y.level; });
        if (heard.size() > static_cast<size_t>(AudioEngine::kVoices)) heard.resize(AudioEngine::kVoices);

        for (auto& slot : hissing) {
            if (!slot) continue;
            bool found = false;
            for (const auto& h : heard) if (h.track == slot) { found = true; break; }
            if (!found) slot = nullptr;
        }
        for (const auto& h : heard) {
            bool assigned = false;
            for (auto& slot : hissing) if (slot == h.track) { assigned = true; break; }
            if (!assigned) {
                for (auto& slot : hissing) if (!slot) { slot = h.track; break; }
            }
        }
        for (int i = 0; i < AudioEngine::kVoices; ++i) {
            const HeardTrack* match = nullptr;
            for (const auto& h : heard) if (h.track == hissing[i]) { match = &h; break; }
            if (match) a.setHiss(i, match->level, match->pitch, match->far);
            else a.setHiss(i, 0.0f, 1.0f, 0.0f);
        }

        auto cue = g.strikeCue();
        float seekerVal = (!g.outcome.has_value() && (cue == StrikeCue::Locking || cue == StrikeCue::Ready))
            ? std::max(0.01f, g.seeker) : 0.0f;
        a.seeker.store(seekerVal, std::memory_order_relaxed);

        AudioEngine::Tone tone = AudioEngine::Tone::None;
        if (g.outcome.has_value()) tone = AudioEngine::Tone::None;
        else if (g.groundWarning()) tone = AudioEngine::Tone::PullUp;
        else if (!g.inbound().empty()) tone = AudioEngine::Tone::Launch;
        else {
            for (const auto& s : g.sams) {
                if (s->alive() && s->state != SAMSite::State::Search) { tone = AudioEngine::Tone::Tracked; break; }
            }
        }
        a.tone.store(static_cast<int>(tone), std::memory_order_relaxed);
    }

    void renderFrame(float dt, float nowSec, bool stepInput = true, bool vsync = true,
                     const std::wstring* capturePath = nullptr, Camera* outCam = nullptr) {
        if (pendingW > 0 && pendingH > 0) {
            hud.releaseBackbuffer();
            renderer.resize(pendingW, pendingH);
            hud.onResize(renderer.backBuffer(), renderer.backWidth(), renderer.backHeight());
            pendingW = pendingH = 0;
        }
        if (renderer.backHeight() <= 0) return;

        hud.update(dt);
        Game* curGame = model.game.get();
        if (stepInput) {
            bool focused = (GetForegroundWindow() == hwnd);
            auto press = model.readExternal(dt, focused);
            hud.onExternalPress(press);
        }
        bool gameChanged = (model.game.get() != curGame);

        Game& game = *model.game;
        if (!gameChanged && (model.screen == Screen::Playing || model.screen == Screen::Menu
                             || (model.screen == Screen::Scores && game.attract))) {
            if (model.screen == Screen::Playing) game.input = model.flightInput();
            game.update(dt);
            handleEvents(game);
            updateSound(game);
            if (game.finished() && model.screen == Screen::Playing) model.flightOver();
        }

        float aspect = static_cast<float>(renderer.backWidth()) / static_cast<float>(renderer.backHeight());
        if (model.screen == Screen::Replay && model.replay) {
            auto bangs = model.replay->advance(dt, lastCam.pos);
            for (const auto& b : bangs) model.audio.boom(b.level, b.pitch, b.far);
            Camera cam = model.replay->camera(aspect);
            lastCam = cam;
            if (outCam) *outCam = cam;
            ReplayView rv{&model.replay->log(), model.replay->time, 1.2f + model.replay->speed * 0.35f};
            renderer.drawScene(game, cam, false, model.dither, model.wobble, model.sharp, &rv);
            auto* srv = hud.renderHud(model, cam, nowSec);
            renderer.compositeHud(srv, model.sharp);
            hud.renderPanels(model, fullscreen, [this]() { toggleFullscreen(); });
            if (capturePath) saveBackbufferPng(*capturePath);
            renderer.present(vsync);
            return;
        }

        if (model.screen == Screen::KillCam && model.killCam) {
            auto& k = *model.killCam;
            V3 before = k.view().pos;
            auto bangs = k.advance(dt);
            for (const auto& b : bangs) model.audio.boom(b.level, b.pitch, b.far);
            auto e = k.view();
            auto s = k.shot();
            float lvl = (k.launched() && !k.struck())
                ? clampf(1.1f - distance(s.pos, e.pos) / 700.0f, 0.0f, 1.0f) * (k.time - k.launch < Missile::kBoostTime ? 1.0f : 0.55f)
                : 0.0f;
            model.audio.setHiss(0, lvl,
                Acoustics::doppler(s.pos, s.vel, e.pos, (e.pos - before) / std::max(dt, 1e-3f)),
                distance(s.pos, e.pos));
            Camera cam;
            cam.aspect = aspect;
            cam.pos = e.pos;
            cam.rot = Camera::look(e.look);
            cam.tanY = e.tanY;
            lastCam = cam;
            if (outCam) *outCam = cam;
            renderer.drawScene(game, cam, false, model.dither, model.wobble, model.sharp, nullptr);
            auto* srv = hud.renderHud(model, cam, nowSec);
            renderer.compositeHud(srv, model.sharp);
            hud.renderPanels(model, fullscreen, [this]() { toggleFullscreen(); });
            if (capturePath) saveBackbufferPng(*capturePath);
            renderer.present(vsync);
            if (k.over()) model.endKillCam();
            return;
        }

        bool fp = model.firstPerson && game.jet.alive && !game.attract;
        Camera cam = buildCamera(game, dt, fp, aspect);
        lastCam = cam;
        if (outCam) *outCam = cam;
        renderer.drawScene(game, cam, fp, model.dither, model.wobble, model.sharp, nullptr);
        auto* srv = hud.renderHud(model, cam, nowSec);
        renderer.compositeHud(srv, model.sharp);
        hud.renderPanels(model, fullscreen, [this]() { toggleFullscreen(); });
        if (capturePath) saveBackbufferPng(*capturePath);
        renderer.present(vsync);
    }

    bool saveBackbufferPng(const std::wstring& path) {
        ID3D11Texture2D* bb = renderer.backBuffer();
        if (!bb) return false;
        D3D11_TEXTURE2D_DESC td{};
        bb->GetDesc(&td);
        td.Usage = D3D11_USAGE_STAGING;
        td.BindFlags = 0;
        td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        td.MiscFlags = 0;
        ComPtr<ID3D11Texture2D> staging;
        if (FAILED(renderer.device()->CreateTexture2D(&td, nullptr, staging.GetAddressOf()))) return false;
        renderer.context()->CopyResource(staging.Get(), bb);

        D3D11_MAPPED_SUBRESOURCE ms{};
        if (FAILED(renderer.context()->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &ms))) return false;

        ComPtr<IWICImagingFactory> wic;
        bool ok = false;
        if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic.GetAddressOf())))) {
            ComPtr<IWICStream> stream;
            ComPtr<IWICBitmapEncoder> enc;
            ComPtr<IWICBitmapFrameEncode> frame;
            if (SUCCEEDED(wic->CreateStream(stream.GetAddressOf())) &&
                SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
                SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, enc.GetAddressOf())) &&
                SUCCEEDED(enc->Initialize(stream.Get(), WICBitmapEncoderNoCache)) &&
                SUCCEEDED(enc->CreateNewFrame(frame.GetAddressOf(), nullptr)) &&
                SUCCEEDED(frame->Initialize(nullptr))) {
                frame->SetSize(td.Width, td.Height);
                WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
                frame->SetPixelFormat(&fmt);
                frame->WritePixels(td.Height, ms.RowPitch, ms.RowPitch * td.Height, static_cast<BYTE*>(ms.pData));
                frame->Commit();
                enc->Commit();
                ok = true;
            }
        }
        renderer.context()->Unmap(staging.Get(), 0);
        return ok;
    }
};

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* app = reinterpret_cast<AppState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return 0;
        }
        case WM_GETMINMAXINFO: {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
            mmi->ptMinTrackSize.x = 860;
            mmi->ptMinTrackSize.y = 480;
            return 0;
        }
        case WM_SIZE:
            if (app && wp != SIZE_MINIMIZED) {
                app->pendingW = LOWORD(lp);
                app->pendingH = HIWORD(lp);
            }
            return 0;
        case WM_KEYDOWN:
            if (app) {
                if (wp == VK_F11) { app->toggleFullscreen(); return 0; }
                app->model.external.tap(static_cast<int>(wp));
            }
            return 0;
        case WM_SYSKEYDOWN:
            if (app && wp == VK_RETURN && (lp & (1 << 29))) {
                app->toggleFullscreen();
                return 0;
            }
            break;
        case WM_MOUSEMOVE:
            if (app) {
                app->hud.onMouseMove(static_cast<float>(GET_X_LPARAM(lp)), static_cast<float>(GET_Y_LPARAM(lp)),
                                     app->leftMouseDown, app->model);
            }
            return 0;
        case WM_LBUTTONDOWN:
            if (app) {
                SetCapture(hwnd);
                app->leftMouseDown = true;
                app->hud.onMouseDown(static_cast<float>(GET_X_LPARAM(lp)), static_cast<float>(GET_Y_LPARAM(lp)),
                                     app->model, [app]() { app->toggleFullscreen(); });
            }
            return 0;
        case WM_LBUTTONUP:
            if (app) {
                ReleaseCapture();
                app->leftMouseDown = false;
                app->hud.onMouseUp();
            }
            return 0;
        case WM_MOUSEWHEEL:
            if (app) {
                app->hud.onMouseWheel(static_cast<float>(GET_WHEEL_DELTA_WPARAM(wp)) / 120.0f, app->model);
            }
            return 0;
        case WM_ACTIVATE:
            if (app && LOWORD(wp) == WA_INACTIVE) {
                if (app->model.screen == Screen::Playing) app->model.pause();
                app->model.audio.silence();
            }
            return 0;
        case WM_DESTROY:
            if (app) app->running = false;
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR cmdLine, int showCmd) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    auto parseArg = [&](const wchar_t* flag) -> std::wstring {
        if (!cmdLine) return {};
        const wchar_t* p = wcsstr(cmdLine, flag);
        if (!p) return {};
        p += wcslen(flag);
        while (*p == L' ') ++p;
        if (*p == L'"') {
            ++p;
            const wchar_t* end = wcschr(p, L'"');
            return end ? std::wstring(p, end) : std::wstring(p);
        }
        const wchar_t* end = p;
        while (*end && *end != L' ') ++end;
        return std::wstring(p, end);
    };
    std::wstring verifyDir = parseArg(L"--verify");
    std::wstring benchPath = parseArg(L"--bench");

    WNDCLASSEXW wc{sizeof(WNDCLASSEXW)};
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(kResAppIcon));
    wc.hIconSm = LoadIconW(hInst, MAKEINTRESOURCEW(kResAppIcon));
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"DanceWithSamsWindow";
    RegisterClassExW(&wc);

    int screenW = GetSystemMetrics(SM_CXSCREEN);
    int screenH = GetSystemMetrics(SM_CYSCREEN);
    int winW = static_cast<int>(std::min(1440.0, screenW * 0.85));
    int winH = static_cast<int>(std::min(winW * 0.58, screenH * 0.85));
    winW = std::max(winW, 860);
    winH = std::max(winH, 480);

    RECT rc{0, 0, winW, winH};
    AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);
    int outerW = rc.right - rc.left;
    int outerH = rc.bottom - rc.top;
    int posX = (screenW - outerW) / 2;
    int posY = (screenH - outerH) / 2;

    auto app = std::make_unique<AppState>();
    app->hwnd = CreateWindowExW(0, wc.lpszClassName, L"Dance with SAMs", WS_OVERLAPPEDWINDOW,
                                posX, posY, outerW, outerH, nullptr, nullptr, hInst, app.get());
    if (!app->hwnd) return 1;

    BOOL dark = TRUE;
    DwmSetWindowAttribute(app->hwnd, 20, &dark, sizeof(dark));

    std::string err;
    RECT client{};
    GetClientRect(app->hwnd, &client);
    if (!app->renderer.init(app->hwnd, client.right - client.left, client.bottom - client.top, err)) {
        MessageBoxA(app->hwnd, err.c_str(), "Dance with SAMs", MB_ICONERROR | MB_OK);
        return 1;
    }

    app->hud.init(app->renderer.device(), app->renderer.swapChain(), hInst);
    app->renderer.load(*app->model.game);
    app->model.onNewGame = [&app](const Game& g) {
        app->renderer.load(g);
        app->deathCam.reset();
        app->camRot = g.jet.rot;
    };
    app->model.onToggleFullscreen = [&app]() { app->toggleFullscreen(); };
    app->model.loading = false;

    if (!verifyDir.empty()) {
        ShowWindow(app->hwnd, SW_SHOWNOACTIVATE);
        UpdateWindow(app->hwnd);
        CreateDirectoryW(verifyDir.c_str(), nullptr);

        // 1. Menu (with Survival + Hangar panels)
        app->model.sharp = false;
        std::wstring p1 = verifyDir + L"\\01_menu.png";
        for (int i = 0; i < 4; ++i) app->renderFrame(1.0f / 60.0f, static_cast<float>(i) / 60.0f, false, false, i == 3 ? &p1 : nullptr);

        // 2. Survival flight (sharp, Mountains dusk)
        app->model.sharp = true;
        app->model.startSurvival();
        app->model.skipTitle();
        std::wstring p2 = verifyDir + L"\\02_survival.png";
        for (int i = 0; i < 45; ++i) app->renderFrame(1.0f / 60.0f, 1.0f + static_cast<float>(i) / 60.0f, false, false, i == 44 ? &p2 : nullptr);

        // 3. Survival scores screen
        app->model.screen = Screen::Scores;
        std::wstring p3 = verifyDir + L"\\03_scores.png";
        app->renderFrame(1.0f / 60.0f, 2.0f, false, false, &p3);

        // 4. Retro campaign flight
        app->model.toMenu();
        app->model.sharp = false;
        app->model.dither = true;
        app->model.wobble = true;
        app->model.fly();
        app->model.skipTitle();
        std::wstring p4 = verifyDir + L"\\04_retro_flight.png";
        for (int i = 0; i < 45; ++i) app->renderFrame(1.0f / 60.0f, 3.0f + static_cast<float>(i) / 60.0f, false, false, i == 44 ? &p4 : nullptr);

        DestroyWindow(app->hwnd);
        CoUninitialize();
        return 0;
    }

    if (!benchPath.empty()) {
        timeBeginPeriod(1);
        ShowWindow(app->hwnd, SW_SHOWNOACTIVATE);
        UpdateWindow(app->hwnd);
        app->model.fly();
        app->model.skipTitle();

        std::string outPath(benchPath.begin(), benchPath.end());
        std::ofstream out(outPath);
        out << "flip_model=" << (app->renderer.isFlipModel() ? 1 : 0) << "\n";

        auto runPass = [&](const char* label, bool sharpMode) {
            app->model.sharp = sharpMode;
            constexpr int kWarmup = 20;
            constexpr int kFrames = 225;
            std::vector<double> dts, workMs, camStepRatios;
            dts.reserve(kFrames); workMs.reserve(kFrames); camStepRatios.reserve(kFrames);
            auto startT = std::chrono::steady_clock::now();
            auto lastT = startT;
            V3 prevCam{};
            bool havePrev = false;

            for (int i = 0; i < kWarmup + kFrames; ++i) {
                MSG m{};
                while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
                    TranslateMessage(&m);
                    DispatchMessageW(&m);
                }
                app->renderer.waitForNextFrame();
                auto t0 = std::chrono::steady_clock::now();
                double dtMs = std::chrono::duration<double, std::milli>(t0 - lastT).count();
                float dt = std::min(0.1f, static_cast<float>(dtMs / 1000.0));
                float nowSec = std::chrono::duration<float>(t0 - startT).count();
                lastT = t0;

                Camera cam{};
                app->renderFrame(dt, nowSec, true, true, nullptr, &cam);
                auto t1 = std::chrono::steady_clock::now();
                double wMs = std::chrono::duration<double, std::milli>(t1 - t0).count();

                if (i >= kWarmup) {
                    dts.push_back(dtMs);
                    workMs.push_back(wMs);
                    if (havePrev && dt > 1e-4f) camStepRatios.push_back(distance(cam.pos, prevCam) / dt);
                }
                prevCam = cam.pos;
                havePrev = true;
            }
            auto sorted = dts;
            std::sort(sorted.begin(), sorted.end());
            double sum = 0.0, wSum = 0.0;
            for (double v : dts) sum += v;
            for (double v : workMs) wSum += v;
            double avg = sum / dts.size();
            double stepJitter = 0.0;
            for (size_t i = 1; i < camStepRatios.size(); ++i) {
                stepJitter = std::max(stepJitter, std::fabs(camStepRatios[i] - camStepRatios[i - 1]));
            }
            out << std::fixed << std::setprecision(2)
                << label << ": fps=" << (1000.0 / avg)
                << " avg_ms=" << avg << " p50_ms=" << sorted[sorted.size() * 50 / 100]
                << " p95_ms=" << sorted[sorted.size() * 95 / 100] << " p99_ms=" << sorted[sorted.size() * 99 / 100]
                << " max_ms=" << sorted.back()
                << " work_avg_ms=" << (wSum / workMs.size())
                << " cam_speed_max_delta_mps=" << stepJitter << "\n";
        };

        runPass("retro", false);
        runPass("sharp", true);
        out.close();

        timeEndPeriod(1);
        DestroyWindow(app->hwnd);
        CoUninitialize();
        return 0;
    }

    timeBeginPeriod(1);
    app->model.audio.start();
    ShowWindow(app->hwnd, showCmd);
    UpdateWindow(app->hwnd);

    auto startTime = std::chrono::steady_clock::now();
    auto lastTime = startTime;

    MSG msg{};
    while (app->running) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) { app->running = false; break; }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!app->running) break;

        if (IsIconic(app->hwnd)) {
            Sleep(16);
            lastTime = std::chrono::steady_clock::now();
            continue;
        }

        app->renderer.waitForNextFrame();

        auto now = std::chrono::steady_clock::now();
        float dt = std::min(0.1f, std::chrono::duration<float>(now - lastTime).count());
        float nowSec = std::chrono::duration<float>(now - startTime).count();
        lastTime = now;

        app->renderFrame(dt, nowSec, true, true);
    }

    app->model.audio.stop();
    timeEndPeriod(1);
    CoUninitialize();
    return 0;
}

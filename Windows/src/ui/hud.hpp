#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d2d1.h>
#include <d2d1helper.h>
#include <dwrite.h>
#include <wincodec.h>
#include <d3d11.h>
#include "../render/com_ptr.hpp"
#include <string>
#include <vector>
#include <unordered_map>
#include <cstdint>
#include <functional>
#include "model.hpp"
#include "../render/renderer.hpp"

namespace dws {

class HudAndUI {
public:
    bool init(ID3D11Device* device, IDXGISwapChain* swapChain, HINSTANCE hInst);
    void releaseBackbuffer();
    void onResize(ID3D11Texture2D* backBuffer, int backW, int backH);

    void onExternalPress(const ExternalPress& p);
    void update(float dt);

    // Draws the flight HUD (or replay/killcam labels) into the offscreen HUD texture and returns its SRV.
    ID3D11ShaderResourceView* renderHud(const GameModel& model, const Camera& cam, float nowSec);

    // Draws crisp full-res UI panels onto the backbuffer.
    void renderPanels(GameModel& model, bool isFullscreen, std::function<void()> toggleFullscreen);

    // Mouse interaction (screen pixel coordinates)
    void onMouseMove(float px, float py, bool leftDown, GameModel& model);
    void onMouseDown(float px, float py, GameModel& model, std::function<void()> toggleFullscreen);
    void onMouseUp();
    void onMouseWheel(float delta, GameModel& model);

private:
    struct RectF { float x, y, w, h; };
    struct HitItem {
        RectF rect; // in screen pixels
        std::function<void()> action;
        bool isSlider = false;
    };

    ID3D11Device* device_ = nullptr;
    ComPtr<ID2D1Factory> d2dFactory_;
    ComPtr<IDWriteFactory> dwriteFactory_;
    ComPtr<IWICImagingFactory> wicFactory_;

    ComPtr<ID2D1RenderTarget> uiRT_;
    ComPtr<ID2D1SolidColorBrush> uiBrush_;
    ComPtr<ID2D1Bitmap> logoBmp_, launchLogoBmp_;

    ComPtr<ID3D11Texture2D> hudTex_;
    ComPtr<ID3D11ShaderResourceView> hudSRV_;
    ComPtr<ID2D1RenderTarget> hudRT_;
    ComPtr<ID2D1SolidColorBrush> hudBrush_;
    ComPtr<ID2D1Layer> hudClipLayer_;
    ComPtr<ID2D1StrokeStyle> dashStyle_;
    ComPtr<ID2D1StrokeStyle> dashStyleLong_;
    std::unordered_map<uint64_t, ComPtr<IDWriteTextFormat>> formatCache_;

    int backW_ = 1280, backH_ = 720;
    int hudTexW_ = 0, hudTexH_ = 0;
    bool hudSharp_ = false;
    float hudZoom_ = 1.0f;
    float uiScale_ = 1.0f;

    // Radar zoom state (3, 5, 10 NM)
    static constexpr float kRanges[3] = {3.0f * 1852.0f, 5.0f * 1852.0f, 10.0f * 1852.0f};
    int rangeIndex_ = 1;
    float rangeFrom_ = 5.0f * 1852.0f;
    float rangeStart_ = 0.0f;
    float clockSec_ = 0.0f;
    float bombFlash_ = 0.0f;
    float chaffFlash_ = 0.0f;

    // Interactive state
    float mouseX_ = -1000.0f, mouseY_ = -1000.0f;
    bool draggingReplay_ = false;
    bool scrubbingReplay_ = false;
    float lastDragX_ = 0.0f, lastDragY_ = 0.0f;
    RectF replaySliderScreen_{};
    RectF hudPauseScreen_{}, hudViewScreen_{};
    V2 hudRadarCenterScreen_{};
    float hudRadarRadiusScreen_ = 0.0f;
    std::vector<HitItem> hits_;

    ComPtr<ID2D1Bitmap> loadPngResource(ID2D1RenderTarget* rt, HINSTANCE hInst, int resId);
    void ensureHudTarget(bool sharp);
    float radarRange() const;
    void cycleRange();

    // Drawing helpers
    IDWriteTextFormat* makeFormat(const wchar_t* family, float size, DWRITE_FONT_WEIGHT weight,
                                  DWRITE_FONT_STYLE style = DWRITE_FONT_STYLE_NORMAL);
    void drawText(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* brush, const std::string& s,
                  float x, float y, D2D1_COLOR_F col, float size = 11.0f, float alignX = 0.0f,
                  bool back = false, bool blackFont = false, bool italic = false, float tracking = 0.0f);
    void drawPolyline(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* brush, const std::vector<D2D1_POINT_2F>& pts,
                      D2D1_COLOR_F col, float width = 1.0f, ID2D1StrokeStyle* stroke = nullptr);

    // HUD sub-passes
    struct HudLayout {
        V2 stick{}; float stickR = 58;
        RectF throttle{};
        V2 bomb{}; float bombR = 17;
        V2 chaff{}; float chaffR = 17;
        V2 radar{}; float radarR = 68;
        RectF view{}, pause{};
    };
    HudLayout computeHudLayout(float w, float h) const;

    void drawKillLabels(const GameModel& model, const Camera& cam, float w, float h);
    void drawReplayLabels(const GameModel& model, const Camera& cam, float w, float h);
    void drawSymbology(const GameModel& model, const Camera& cam, float w, float h);
    void drawStrikeCues(const GameModel& model, const Camera& cam, float w, float h);
    void drawSeekerBox(const GameModel& model, const Camera& cam, const V3& target, float w, float h);
    void drawLandingAids(const GameModel& model, const Camera& cam, float w, float h);
    void drawLadder(const Aircraft& j, const Camera& cam, float w, float h);
    void drawEdgeArrow(const Camera& cam, const V3& worldPos, D2D1_COLOR_F col, const std::string& label, float w, float h);
    void drawThreats(const GameModel& model, const Camera& cam, float w, float h);
    void drawRadar(const GameModel& model, const HudLayout& lay);
    void drawControls(const GameModel& model, const HudLayout& lay);
    void drawLegend(const GameModel& model, const HudLayout& lay);
    void drawBanners(const GameModel& model, float w, float h);

    // UI Panel sub-passes
    void drawFocusRing(float x, float y, float w, float h, bool active);
    void drawLockIcon(float cx, float cy, D2D1_COLOR_F col, bool open = false);
    void drawMedalIcon(float cx, float cy, float size, Medal m);
    void drawTrophyIcon(float cx, float cy, Trophy t, D2D1_COLOR_F col);
    bool drawButton(const std::string& label, float x, float y, float w, float h, bool primary,
                    bool disabled, std::function<void()> onClick, float fontSize = 15.0f,
                    bool selected = false, MenuItem item = MenuItem::None, MenuItem cursor = MenuItem::None,
                    float opacity = 1.0f);
    void drawToggle(const std::string& title, const std::string& desc, float x, float y, float w,
                    bool on, bool disabled, std::function<void()> onClick,
                    MenuItem item = MenuItem::None, MenuItem cursor = MenuItem::None);
    void drawLoading(float w, float h);
    void drawMenu(GameModel& model, float w, float h);
    void drawSurvivalPanel(GameModel& model, float rx, float ry);
    void drawHangar(GameModel& model, float rx, float by);
    void drawMissionTitle(GameModel& model, float w, float h);
    void drawPaused(GameModel& model, float w, float h);
    void drawDebrief(GameModel& model, float w, float h);
    void drawKillCamPanel(GameModel& model, float w, float h);
    void drawInitialsPanel(GameModel& model, float w, float h);
    void drawScorePanel(GameModel& model, float w, float h);
    void drawSettings(GameModel& model, float w, float h, bool isFullscreen, std::function<void()> toggleFullscreen);
    void drawTrophies(GameModel& model, float w, float h);
    void drawReplayPanel(GameModel& model, float w, float h);
};

} // namespace dws

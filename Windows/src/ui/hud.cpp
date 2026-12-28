#include "hud.hpp"
#include <cmath>
#include <cstdio>
#include <algorithm>
#include <sstream>

namespace dws {

namespace {
constexpr int kResLogoPng = 101;
constexpr int kResLaunchLogoPng = 102;

const D2D1_COLOR_F kCream  = {0.96f, 0.93f, 0.85f, 1.0f};
const D2D1_COLOR_F kInk    = {0.07f, 0.13f, 0.20f, 1.0f};
const D2D1_COLOR_F kAccent = {0.85f, 0.87f, 0.894f, 1.0f};
const D2D1_COLOR_F kGreen  = {0.35f, 1.00f, 0.45f, 1.0f};
const D2D1_COLOR_F kAmber  = {1.00f, 0.75f, 0.20f, 1.0f};
const D2D1_COLOR_F kRed    = {1.00f, 0.27f, 0.20f, 1.0f};
const D2D1_COLOR_F kBlue   = {0.35f, 0.75f, 1.00f, 1.0f};
const D2D1_COLOR_F kOrange = {1.00f, 0.60f, 0.20f, 1.0f};
const D2D1_COLOR_F kWhite  = {1.00f, 1.00f, 1.00f, 1.0f};
const D2D1_COLOR_F kDim    = {1.00f, 1.00f, 1.00f, 0.55f};
const D2D1_COLOR_F kPanel  = {0.03f, 0.07f, 0.09f, 0.55f};

D2D1_COLOR_F withAlpha(D2D1_COLOR_F c, float a) { c.a = a; return c; }

D2D1_COLOR_F medalColor(Medal m) {
    switch (m) {
        case Medal::None:   return withAlpha(kCream, 0.45f);
        case Medal::Bronze: return {0.85f, 0.55f, 0.33f, 1.0f};
        case Medal::Silver: return {0.80f, 0.84f, 0.88f, 1.0f};
        case Medal::Gold:   return {1.00f, 0.80f, 0.25f, 1.0f};
    }
    return kCream;
}

std::wstring toWide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

std::string formatClock(float t) {
    int sec = std::max(0, static_cast<int>(t));
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%d:%02d", sec / 60, sec % 60);
    return buf;
}

std::string formatNm(float m) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.1f NM", m / 1852.0f);
    return buf;
}

std::string toGoNm(const Game& game, int idx) {
    float rem = 0.0f;
    if (idx >= 0 && idx < static_cast<int>(game.structures.size()) && game.structures[idx].route) {
        rem = game.structures[idx].route->toGo(game.time);
    }
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.1f", rem / 1852.0f);
    return buf;
}

bool containsPt(float px, float py, float x, float y, float w, float h) {
    return px >= x && px <= x + w && py >= y && py <= y + h;
}
} // namespace

bool HudAndUI::init(ID3D11Device* device, IDXGISwapChain* swapChain, HINSTANCE hInst) {
    device_ = device;
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2dFactory_.GetAddressOf()))) return false;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(dwriteFactory_.GetAddressOf())))) return false;
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wicFactory_.GetAddressOf()));

    const float dashes1[2] = {4.0f, 3.0f};
    D2D1_STROKE_STYLE_PROPERTIES sp = D2D1::StrokeStyleProperties();
    sp.dashStyle = D2D1_DASH_STYLE_CUSTOM;
    d2dFactory_->CreateStrokeStyle(&sp, dashes1, 2, dashStyle_.GetAddressOf());

    const float dashes2[2] = {6.0f, 5.0f};
    d2dFactory_->CreateStrokeStyle(&sp, dashes2, 2, dashStyleLong_.GetAddressOf());

    ComPtr<ID3D11Texture2D> bb;
    if (SUCCEEDED(swapChain->GetBuffer(0, IID_PPV_ARGS(bb.GetAddressOf())))) {
        D3D11_TEXTURE2D_DESC td{};
        bb->GetDesc(&td);
        onResize(bb.Get(), static_cast<int>(td.Width), static_cast<int>(td.Height));
    }

    if (uiRT_) {
        logoBmp_ = loadPngResource(uiRT_.Get(), hInst, kResLogoPng);
        launchLogoBmp_ = loadPngResource(uiRT_.Get(), hInst, kResLaunchLogoPng);
    }
    return true;
}

ComPtr<ID2D1Bitmap> HudAndUI::loadPngResource(ID2D1RenderTarget* rt, HINSTANCE hInst, int resId) {
    if (!wicFactory_ || !rt) return nullptr;
    HRSRC hrsrc = FindResourceW(hInst, MAKEINTRESOURCEW(resId), RT_RCDATA);
    if (!hrsrc) return nullptr;
    HGLOBAL hglob = LoadResource(hInst, hrsrc);
    if (!hglob) return nullptr;
    void* data = LockResource(hglob);
    DWORD size = SizeofResource(hInst, hrsrc);
    if (!data || size == 0) return nullptr;

    ComPtr<IWICStream> stream;
    if (FAILED(wicFactory_->CreateStream(stream.GetAddressOf()))) return nullptr;
    if (FAILED(stream->InitializeFromMemory(static_cast<BYTE*>(data), size))) return nullptr;

    ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(wicFactory_->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnLoad, decoder.GetAddressOf()))) return nullptr;

    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, frame.GetAddressOf()))) return nullptr;

    ComPtr<IWICFormatConverter> conv;
    if (FAILED(wicFactory_->CreateFormatConverter(conv.GetAddressOf()))) return nullptr;
    if (FAILED(conv->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) return nullptr;

    ComPtr<ID2D1Bitmap> bmp;
    rt->CreateBitmapFromWicBitmap(conv.Get(), nullptr, bmp.GetAddressOf());
    return bmp;
}

void HudAndUI::releaseBackbuffer() {
    uiRT_.Reset();
    uiBrush_.Reset();
    logoBmp_.Reset();
    launchLogoBmp_.Reset();
}

void HudAndUI::onResize(ID3D11Texture2D* backBuffer, int backW, int backH) {
    backW_ = std::max(1, backW);
    backH_ = std::max(1, backH);
    releaseBackbuffer();

    if (!backBuffer || !d2dFactory_) return;
    ComPtr<IDXGISurface> surf;
    if (FAILED(backBuffer->QueryInterface(IID_PPV_ARGS(surf.GetAddressOf())))) return;

    D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.0f, 96.0f);
    if (SUCCEEDED(d2dFactory_->CreateDxgiSurfaceRenderTarget(surf.Get(), &props, uiRT_.GetAddressOf()))) {
        uiRT_->CreateSolidColorBrush(kWhite, uiBrush_.GetAddressOf());
        HINSTANCE hInst = GetModuleHandleW(nullptr);
        logoBmp_ = loadPngResource(uiRT_.Get(), hInst, kResLogoPng);
        launchLogoBmp_ = loadPngResource(uiRT_.Get(), hInst, kResLaunchLogoPng);
    }

    hudZoom_ = std::max(1.0f, std::floor(std::min(static_cast<float>(backH_) / 430.0f, static_cast<float>(backW_) / 740.0f) * 2.0f) * 0.5f);
    uiScale_ = std::max(1.0f, std::min(static_cast<float>(backH_) / 430.0f, static_cast<float>(backW_) / 740.0f));
    hudTex_.Reset(); hudSRV_.Reset(); hudRT_.Reset(); hudBrush_.Reset(); hudClipLayer_.Reset();
}

void HudAndUI::ensureHudTarget(bool sharp) {
    int wantW = sharp ? backW_ : std::max(1, static_cast<int>(std::round(static_cast<float>(backW_) / hudZoom_)));
    int wantH = sharp ? backH_ : std::max(1, static_cast<int>(std::round(static_cast<float>(backH_) / hudZoom_)));
    if (hudTex_ && hudTexW_ == wantW && hudTexH_ == wantH && hudSharp_ == sharp) return;

    hudTexW_ = wantW;
    hudTexH_ = wantH;
    hudSharp_ = sharp;
    hudTex_.Reset(); hudSRV_.Reset(); hudRT_.Reset(); hudBrush_.Reset(); hudClipLayer_.Reset();

    D3D11_TEXTURE2D_DESC td{};
    td.Width = static_cast<UINT>(wantW);
    td.Height = static_cast<UINT>(wantH);
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(device_->CreateTexture2D(&td, nullptr, hudTex_.GetAddressOf()))) return;
    device_->CreateShaderResourceView(hudTex_.Get(), nullptr, hudSRV_.GetAddressOf());

    ComPtr<IDXGISurface> surf;
    if (SUCCEEDED(hudTex_->QueryInterface(IID_PPV_ARGS(surf.GetAddressOf())))) {
        D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
            96.0f, 96.0f);
        if (SUCCEEDED(d2dFactory_->CreateDxgiSurfaceRenderTarget(surf.Get(), &props, hudRT_.GetAddressOf()))) {
            hudRT_->CreateSolidColorBrush(kWhite, hudBrush_.GetAddressOf());
            hudRT_->CreateLayer(nullptr, hudClipLayer_.GetAddressOf());
        }
    }
}

float HudAndUI::radarRange() const {
    float t = clampf((clockSec_ - rangeStart_) / 0.2f, 0.0f, 1.0f);
    float e = t * t * (3.0f - 2.0f * t);
    return rangeFrom_ + (kRanges[rangeIndex_] - rangeFrom_) * e;
}

void HudAndUI::cycleRange() {
    rangeFrom_ = radarRange();
    rangeStart_ = clockSec_;
    rangeIndex_ = (rangeIndex_ + 1) % 3;
}

void HudAndUI::onExternalPress(const ExternalPress& p) {
    if (p.map) cycleRange();
    if (p.bomb) bombFlash_ = 1.0f;
    if (p.chaff) chaffFlash_ = 1.0f;
}

void HudAndUI::update(float dt) {
    clockSec_ += dt;
    bombFlash_ = std::max(0.0f, bombFlash_ - dt * 4.8f);
    chaffFlash_ = std::max(0.0f, chaffFlash_ - dt * 4.8f);
}

IDWriteTextFormat* HudAndUI::makeFormat(const wchar_t* family, float size, DWRITE_FONT_WEIGHT weight, DWRITE_FONT_STYLE style) {
    uint64_t famBit = (family && family[0] == L'S') ? 1ULL : 0ULL;
    uint64_t wtBits = static_cast<uint64_t>(weight) & 0xFFFFULL;
    uint64_t stBits = static_cast<uint64_t>(style) & 0xFULL;
    uint64_t szBits = static_cast<uint64_t>(std::max(1L, std::lround(size * 10.0f))) & 0xFFFFFULL;
    uint64_t key = (famBit << 40) | (stBits << 36) | (wtBits << 20) | szBits;
    auto it = formatCache_.find(key);
    if (it != formatCache_.end()) return it->second.Get();

    ComPtr<IDWriteTextFormat> fmt;
    if (SUCCEEDED(dwriteFactory_->CreateTextFormat(family, nullptr, weight, style, DWRITE_FONT_STRETCH_NORMAL, size, L"en-US", fmt.GetAddressOf())) && fmt) {
        fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        IDWriteTextFormat* raw = fmt.Get();
        formatCache_.emplace(key, std::move(fmt));
        return raw;
    }
    return nullptr;
}

void HudAndUI::drawText(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* brush, const std::string& s,
                        float x, float y, D2D1_COLOR_F col, float size, float alignX,
                        bool back, bool blackFont, bool italic, float tracking) {
    if (!rt || !brush || s.empty()) return;
    std::wstring ws = toWide(s);
    if (tracking > 0.0f) {
        std::wstring spaced;
        for (size_t i = 0; i < ws.size(); ++i) {
            if (i > 0) spaced += L' ';
            spaced += ws[i];
        }
        ws = std::move(spaced);
    }

    IDWriteTextFormat* fmt = makeFormat(blackFont ? L"Segoe UI" : L"Consolas", size,
                                        blackFont ? DWRITE_FONT_WEIGHT_BLACK : DWRITE_FONT_WEIGHT_BOLD,
                                        italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL);
    if (!fmt) return;

    ComPtr<IDWriteTextLayout> layout;
    if (FAILED(dwriteFactory_->CreateTextLayout(ws.c_str(), static_cast<UINT32>(ws.size()), fmt, 2000.0f, 200.0f, layout.GetAddressOf()))) return;
    DWRITE_TEXT_METRICS m{};
    layout->GetMetrics(&m);

    float ox = std::round(x - m.width * alignX);
    float oy = std::round(y - m.height * 0.5f);
    if (back) {
        brush->SetColor(kPanel);
        rt->FillRectangle(D2D1::RectF(ox - 5.0f, oy - 2.0f, ox + m.width + 5.0f, oy + m.height + 2.0f), brush);
    } else if (rt == hudRT_.Get()) {
        brush->SetColor({0.0f, 0.0f, 0.0f, 0.6f});
        rt->DrawTextLayout(D2D1::Point2F(ox + 1.0f, oy + 1.0f), layout.Get(), brush);
    }
    brush->SetColor(col);
    rt->DrawTextLayout(D2D1::Point2F(ox, oy), layout.Get(), brush);
}

void HudAndUI::drawPolyline(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* brush,
                            const std::vector<D2D1_POINT_2F>& pts, D2D1_COLOR_F col,
                            float width, ID2D1StrokeStyle* stroke) {
    if (pts.size() < 2) return;
    brush->SetColor(col);
    for (size_t i = 1; i < pts.size(); ++i) {
        rt->DrawLine(pts[i - 1], pts[i], brush, width, stroke);
    }
}

HudAndUI::HudLayout HudAndUI::computeHudLayout(float w, float h) const {
    HudLayout lay;
    float l = 18.0f, r = w - 18.0f, b = h - 20.0f;
    float k = clampf(h / 390.0f, 1.0f, 1.5f);
    lay.stickR = 58.0f * k;
    lay.radarR = 68.0f * k;
    float tw = 42.0f * k;
    lay.stick = {l + lay.stickR + 12.0f, b - lay.stickR - 8.0f};
    lay.throttle = {r - tw, b - 210.0f * k, tw, 210.0f * k};
    lay.radar = {r - tw - 22.0f - lay.radarR, b - lay.radarR};
    lay.bombR = 17.0f * k;
    lay.chaffR = 17.0f * k;
    lay.chaff = {lay.throttle.x + lay.throttle.w * 0.5f, lay.throttle.y - 20.0f - lay.chaffR};
    lay.bomb = {lay.throttle.x + lay.throttle.w * 0.5f, lay.chaff.y - lay.chaffR - 5.0f - lay.bombR};
    lay.pause = {r - 40.0f, 10.0f, 40.0f, 32.0f};
    lay.view = {lay.pause.x - 62.0f, 10.0f, 54.0f, 32.0f};
    return lay;
}

ID3D11ShaderResourceView* HudAndUI::renderHud(const GameModel& model, const Camera& cam, float nowSec) {
    clockSec_ = nowSec;
    ensureHudTarget(model.sharp);
    if (!hudRT_) return nullptr;

    float virtW = static_cast<float>(backW_) / hudZoom_;
    float virtH = static_cast<float>(backH_) / hudZoom_;

    hudRT_->BeginDraw();
    hudRT_->SetAntialiasMode(model.sharp ? D2D1_ANTIALIAS_MODE_PER_PRIMITIVE : D2D1_ANTIALIAS_MODE_ALIASED);
    hudRT_->SetTextAntialiasMode(model.sharp ? D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE : D2D1_TEXT_ANTIALIAS_MODE_ALIASED);
    hudRT_->SetTransform(model.sharp ? D2D1::Matrix3x2F::Scale(hudZoom_, hudZoom_) : D2D1::Matrix3x2F::Identity());
    hudRT_->Clear(D2D1::ColorF(0, 0, 0, 0));

    if (model.screen == Screen::Replay && model.replay) {
        drawReplayLabels(model, cam, virtW, virtH);
    } else if (model.screen == Screen::KillCam && model.killCam) {
        drawKillLabels(model, cam, virtW, virtH);
    } else if (model.screen == Screen::Playing || model.screen == Screen::Paused) {
        auto lay = computeHudLayout(virtW, virtH);
        hudPauseScreen_ = {lay.pause.x * hudZoom_, lay.pause.y * hudZoom_, lay.pause.w * hudZoom_, lay.pause.h * hudZoom_};
        hudViewScreen_ = {lay.view.x * hudZoom_, lay.view.y * hudZoom_, lay.view.w * hudZoom_, lay.view.h * hudZoom_};
        hudRadarCenterScreen_ = {lay.radar.x * hudZoom_, lay.radar.y * hudZoom_};
        hudRadarRadiusScreen_ = lay.radarR * hudZoom_;

        if (model.game->jet.alive) {
            drawSymbology(model, cam, virtW, virtH);
            drawThreats(model, cam, virtW, virtH);
        }
        drawRadar(model, lay);
        drawControls(model, lay);
        drawBanners(model, virtW, virtH);
    }

    hudRT_->EndDraw();
    return hudSRV_.Get();
}

void HudAndUI::drawKillLabels(const GameModel& model, const Camera& cam, float w, float h) {
    const KillCam& k = *model.killCam;
    if (k.struck()) return;
    auto n = cam.ndc(k.jet().pos - cam.pos);
    if (!n) return;
    D2D1_POINT_2F p = D2D1::Point2F(w * 0.5f + n->x * w * 0.5f, h * 0.5f - n->y * h * 0.5f);
    float away = distance(k.jet().pos, k.launched() ? k.shot().pos : k.site->pos);
    float size = clampf(9000.0f / std::max(distance(k.jet().pos, cam.pos), 1.0f), 9.0f, 60.0f);
    constexpr float c = 5.0f;
    const float dirs[4][2] = {{-1, -1}, {1, -1}, {-1, 1}, {1, 1}};
    for (auto& d : dirs) {
        float qx = p.x + d[0] * size, qy = p.y + d[1] * size;
        drawPolyline(hudRT_.Get(), hudBrush_.Get(), {
            {qx - d[0] * c, qy}, {qx, qy}, {qx, qy - d[1] * c}
        }, kGreen, 1.0f);
    }
    drawText(hudRT_.Get(), hudBrush_.Get(), "YOU", p.x, p.y - size - 9.0f, kGreen, 10.0f, 0.5f);
    drawText(hudRT_.Get(), hudBrush_.Get(), formatNm(away), p.x, p.y + size + 9.0f, kGreen, 10.0f, 0.5f);
}

void HudAndUI::drawReplayLabels(const GameModel& model, const Camera& cam, float w, float h) {
    const auto& r = *model.replay;
    const auto& log = r.log();
    float t = r.time;

    auto project = [&](const V3& world) -> std::optional<D2D1_POINT_2F> {
        auto n = cam.ndc(world - cam.pos);
        if (!n) return std::nullopt;
        return D2D1::Point2F(w * 0.5f + n->x * w * 0.5f, h * 0.5f - n->y * h * 0.5f);
    };
    auto crossMark = [&](D2D1_POINT_2F p, D2D1_COLOR_F c) {
        drawPolyline(hudRT_.Get(), hudBrush_.Get(), {{p.x - 5, p.y - 5}, {p.x + 5, p.y + 5}}, c, 2.0f);
        drawPolyline(hudRT_.Get(), hudBrush_.Get(), {{p.x + 5, p.y - 5}, {p.x - 5, p.y + 5}}, c, 2.0f);
    };

    for (size_t i = 0; i < r.game->guns.size(); ++i) {
        auto p = project(r.game->guns[i]->pos);
        if (!p) continue;
        auto it = log.gunLost.find(static_cast<int>(i));
        float lost = it != log.gunLost.end() ? it->second : std::numeric_limits<float>::infinity();
        if (t < lost) drawText(hudRT_.Get(), hudBrush_.Get(), "CIWS", p->x, p->y, kOrange, 9.0f, 0.5f);
        else crossMark(*p, kDim);
    }
    for (size_t i = 0; i < r.game->sams.size(); ++i) {
        auto p = project(r.game->sams[i]->pos);
        if (!p) continue;
        auto it = log.siteLost.find(static_cast<int>(i));
        float lost = it != log.siteLost.end() ? it->second : std::numeric_limits<float>::infinity();
        bool up = t < lost;
        drawText(hudRT_.Get(), hudBrush_.Get(), "SAM", p->x, p->y - 11.0f, up ? kRed : kDim, 10.0f, 0.5f);
        if (up) {
            hudBrush_->SetColor(kRed);
            hudRT_->DrawEllipse(D2D1::Ellipse(*p, 4.0f, 4.0f), hudBrush_.Get(), 1.0f);
        } else {
            crossMark(*p, kDim);
        }
    }
    for (size_t i = 0; i < r.game->structures.size(); ++i) {
        if (!r.game->structures[i].primary) continue;
        auto it = log.structureLost.find(static_cast<int>(i));
        float lost = it != log.structureLost.end() ? it->second : std::numeric_limits<float>::infinity();
        auto p = project(r.game->place(static_cast<int>(i), std::min(t, lost)).pos);
        if (!p) continue;
        if (t < lost) {
            hudBrush_->SetColor(kAmber);
            hudRT_->DrawRectangle(D2D1::RectF(p->x - 6, p->y - 6, p->x + 6, p->y + 6), hudBrush_.Get(), 2.0f);
        } else {
            crossMark(*p, kAmber);
        }
    }
    if (!r.game->survival) {
        if (auto p = project(Airbase::center())) {
            drawText(hudRT_.Get(), hudBrush_.Get(), "BASE", p->x, p->y, kBlue, 11.0f, 0.5f);
        }
    }
    if (t <= log.jetEnd() + 0.2f) {
        if (auto j = log.sample(t)) {
            if (auto p = project(j->pos)) {
                char buf[64];
                std::snprintf(buf, sizeof(buf), "%d KT  %d FT", static_cast<int>(j->speed * 1.944f), static_cast<int>(j->pos.y * 3.281f));
                drawText(hudRT_.Get(), hudBrush_.Get(), buf, p->x + 16.0f, p->y - 14.0f, kWhite, 11.0f);
            }
        }
    }
    for (auto it = log.notes.rbegin(); it != log.notes.rend(); ++it) {
        if (it->t <= t) {
            if (t - it->t < 2.0f + r.speed * 0.8f) {
                drawText(hudRT_.Get(), hudBrush_.Get(), it->text, w * 0.5f, h - 92.0f, kWhite, 14.0f, 0.5f, true);
            }
            break;
        }
    }
}

void HudAndUI::drawSymbology(const GameModel& model, const Camera& cam, float w, float h) {
    const Game& game = *model.game;
    const Aircraft& j = game.jet;
    float cx = w * 0.5f, cy = h * 0.5f;
    bool fp = model.firstPerson;

    auto screen = [&](const V2& n) -> D2D1_POINT_2F {
        return D2D1::Point2F(cx + n.x * cx, cy - n.y * cy);
    };
    auto project = [&](const V3& world) -> std::optional<D2D1_POINT_2F> {
        auto n = cam.ndc(world - cam.pos);
        return n ? std::optional<D2D1_POINT_2F>(screen(*n)) : std::nullopt;
    };
    auto inRect = [&](D2D1_POINT_2F p, float dx, float dy) {
        return p.x >= dx && p.x <= w - dx && p.y >= dy && p.y <= h - dy;
    };

    if (fp) drawLadder(j, cam, w, h);

    V3 jPos = game.renderJetPos();
    Quat jRot = game.renderJetRot();
    V3 jFwd = jRot.act({0, 0, -1});
    float alpha = game.renderAlpha();

    if (auto n = cam.ndc(jFwd)) {
        auto p = screen(*n);
        drawPolyline(hudRT_.Get(), hudBrush_.Get(), {
            {p.x - 9, p.y}, {p.x - 3, p.y + 4}, {p.x, p.y}, {p.x + 3, p.y + 4}, {p.x + 9, p.y}
        }, kGreen);
    }
    if (fp) {
        if (auto n = cam.ndc(j.vel)) {
            auto p = screen(*n);
            hudBrush_->SetColor(kGreen);
            hudRT_->DrawEllipse(D2D1::Ellipse(p, 5.0f, 5.0f), hudBrush_.Get(), 1.0f);
            drawPolyline(hudRT_.Get(), hudBrush_.Get(), {{p.x - 13, p.y}, {p.x - 5, p.y}}, kGreen);
            drawPolyline(hudRT_.Get(), hudBrush_.Get(), {{p.x + 5, p.y}, {p.x + 13, p.y}}, kGreen);
            drawPolyline(hudRT_.Get(), hudBrush_.Get(), {{p.x, p.y - 5}, {p.x, p.y - 11}}, kGreen);
        }
    }

    float dx = std::min(w * 0.13f, 132.0f);
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%3d", static_cast<int>(j.speed() * 1.944f));
    drawText(hudRT_.Get(), hudBrush_.Get(), buf, cx - dx, cy, j.stalled ? kRed : kGreen, 15.0f, 1.0f, true);
    drawText(hudRT_.Get(), hudBrush_.Get(), "KTS", cx - dx, cy - 17.0f, kDim, 9.0f, 1.0f);
    std::snprintf(buf, sizeof(buf), "G %.1f", j.shownG());
    drawText(hudRT_.Get(), hudBrush_.Get(), buf, cx - dx, cy + 19.0f, kGreen, 11.0f, 1.0f);

    float aglFt = game.agl() * 3.281f;
    std::snprintf(buf, sizeof(buf), "%d", static_cast<int>(j.pos.y * 3.281f));
    drawText(hudRT_.Get(), hudBrush_.Get(), buf, cx + dx, cy, kGreen, 15.0f, 0.0f, true);
    drawText(hudRT_.Get(), hudBrush_.Get(), "ALT FT", cx + dx, cy - 17.0f, kDim, 9.0f);
    std::snprintf(buf, sizeof(buf), "R %d", static_cast<int>(aglFt));
    drawText(hudRT_.Get(), hudBrush_.Get(), buf, cx + dx, cy + 19.0f, aglFt < 500.0f ? kAmber : kGreen, 11.0f);

    // Heading tape
    float hdg = j.heading() * 180.0f / kPi;
    float y = 26.0f;
    static const char* kCompass[12] = {"N", "3", "6", "E", "12", "15", "S", "21", "24", "W", "30", "33"};
    for (int k = -40; k <= 40; k += 10) {
        float deg = std::round(hdg / 10.0f) * 10.0f + static_cast<float>(k);
        float x = cx + (deg - hdg) * 2.6f;
        int d = (static_cast<int>(deg) % 360 + 360) % 360;
        drawPolyline(hudRT_.Get(), hudBrush_.Get(), {{x, y}, {x, y + (d % 30 == 0 ? 7.0f : 4.0f)}}, kGreen);
        if (d % 30 == 0) drawText(hudRT_.Get(), hudBrush_.Get(), kCompass[d / 30], x, y - 8.0f, kGreen, 10.0f, 0.5f);
    }
    drawPolyline(hudRT_.Get(), hudBrush_.Get(), {{cx - 4, y + 14}, {cx, y + 9}, {cx + 4, y + 14}}, kAmber);

    if (j.hp < 100.0f) {
        std::snprintf(buf, sizeof(buf), "DMG %d%%", static_cast<int>(100.0f - j.hp));
        drawText(hudRT_.Get(), hudBrush_.Get(), buf, cx - dx, cy + 34.0f, j.hp < 60.0f ? kRed : kAmber, 11.0f, 1.0f);
    }
    if (airframeHasBay(j.kind)) {
        bool up = game.bay > 0.0f;
        D2D1_COLOR_F col = up ? ((static_cast<int>(game.time * 8.0f) % 2 == 0) ? kRed : kWhite) : kGreen;
        drawText(hudRT_.Get(), hudBrush_.Get(), up ? "BAY OPEN" : "STEALTH",
                 cx - dx, cy + (j.hp < 100.0f ? 49.0f : 34.0f), col, 11.0f, 1.0f);
    }

    // Friendly base
    float toBase = flatLength(Airbase::center() - j.pos);
    if (!j.onGround && !game.survival && (game.needsBase() || toBase < 9000.0f)) {
        V3 bw = Airbase::center() + V3{0, 8, 0};
        if (auto p = project(bw); p && inRect(*p, 30, 45)) {
            drawPolyline(hudRT_.Get(), hudBrush_.Get(), {
                {p->x - 9, p->y - 14}, {p->x + 9, p->y - 14}, {p->x, p->y - 5}, {p->x - 9, p->y - 14}
            }, kBlue, 2.0f);
            std::snprintf(buf, sizeof(buf), "BASE %.1f", toBase / 1852.0f);
            drawText(hudRT_.Get(), hudBrush_.Get(), buf, p->x, p->y - 23.0f, kBlue, 11.0f, 0.5f);
        } else if (game.needsBase()) {
            drawEdgeArrow(cam, bw, kBlue, "BASE", w, h);
        }
    }
    if (game.showGuides()) drawLandingAids(model, cam, w, h);
    if (auto a = game.approachAdvice()) {
        drawText(hudRT_.Get(), hudBrush_.Get(), a->speed + "  /  " + a->height, cx, h - 46.0f, a->good ? kGreen : kAmber, 13.0f, 0.5f, true);
    }

    // Targets (movers first so their label wins in clusters)
    std::vector<int> targetIdx;
    for (int i = 0; i < static_cast<int>(game.structures.size()); ++i) {
        if (game.structures[i].primary && game.structures[i].alive()) targetIdx.push_back(i);
    }
    std::stable_sort(targetIdx.begin(), targetIdx.end(), [&](int a, int b) {
        return game.structures[a].route.has_value() && !game.structures[b].route.has_value();
    });

    bool shown = false;
    std::vector<V3> hidden;
    std::vector<D2D1_POINT_2F> labels;
    for (int idx : targetIdx) {
        const auto& s = game.structures[idx];
        V3 sPos = s.route.has_value() ? (s.prevPos + (s.pos - s.prevPos) * alpha) : s.pos;
        V3 tw = sPos + V3{0, s.half.y, 0};
        bool moving = s.route.has_value();
        bool strike = (s.kind == Structure::Kind::Plant);
        if (auto p = project(tw); p && inRect(*p, 30, 45)) {
            float r = clampf(26000.0f / std::max(distance(tw, cam.pos), 1.0f), 9.0f, 40.0f);
            hudBrush_->SetColor(strike ? kRed : kAmber);
            hudRT_->DrawRectangle(D2D1::RectF(p->x - r, p->y - r, p->x + r, p->y + r), hudBrush_.Get(), strike ? 2.0f : 1.0f);
            if (moving) {
                if (auto q = project(tw + V3{std::sin(s.yaw), 0.0f, -std::cos(s.yaw)} * 120.0f)) {
                    float l = std::max(std::hypot(q->x - p->x, q->y - p->y), 0.01f);
                    float ux = (q->x - p->x) / l, uy = (q->y - p->y) / l;
                    float o = r / std::max(std::fabs(ux), std::fabs(uy)) + 4.0f;
                    float bx = p->x + ux * o, by = p->y + uy * o;
                    ComPtr<ID2D1PathGeometry> geo;
                    if (SUCCEEDED(d2dFactory_->CreatePathGeometry(geo.GetAddressOf()))) {
                        ComPtr<ID2D1GeometrySink> sink;
                        if (SUCCEEDED(geo->Open(sink.GetAddressOf()))) {
                            sink->BeginFigure({bx + ux * 9.0f, by + uy * 9.0f}, D2D1_FIGURE_BEGIN_FILLED);
                            sink->AddLine({bx - uy * 6.0f, by + ux * 6.0f});
                            sink->AddLine({bx + uy * 6.0f, by - ux * 6.0f});
                            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                            sink->Close();
                            hudBrush_->SetColor(kAmber);
                            hudRT_->FillGeometry(geo.Get(), hudBrush_.Get());
                        }
                    }
                }
            }
            bool farFromLabels = true;
            for (const auto& lp : labels) if (std::hypot(lp.x - p->x, lp.y - p->y) <= 26.0f) { farFromLabels = false; break; }
            if (farFromLabels) {
                labels.push_back(*p);
                const char* prefix = strike ? "STRIKE TARGET " : (moving ? (s.kind == Structure::Kind::Ship ? "SHIP " : "CONVOY ") : "");
                std::snprintf(buf, sizeof(buf), "%s%.1f", prefix, flatLength(sPos - jPos) / 1852.0f);
                drawText(hudRT_.Get(), hudBrush_.Get(), buf, p->x, p->y + r + (moving ? 17.0f : 9.0f),
                         strike ? kRed : kAmber, 11.0f, 0.5f);
            }
            shown = true;
        } else {
            hidden.push_back(tw);
        }
    }

    auto movers = game.movers();
    bool urgentArrowDrawn = false;
    if (!movers.empty() && movers[0].left < 60.0f) {
        V3 mw = game.structures[movers[0].index].pos;
        for (const auto& hw : hidden) {
            if (flatLength(hw - mw) < 1.0f) {
                drawEdgeArrow(cam, mw, kRed, "DEST IN " + toGoNm(game, movers[0].index), w, h);
                urgentArrowDrawn = true;
                break;
            }
        }
    }
    if (!urgentArrowDrawn && !shown && !hidden.empty()) {
        auto best = *std::min_element(hidden.begin(), hidden.end(), [&](const V3& a, const V3& b) {
            return distance(a, j.pos) < distance(b, j.pos);
        });
        drawEdgeArrow(cam, best, game.strikeOn() ? kRed : kAmber, game.strikeOn() ? "STRIKE" : "TGT", w, h);
    }

    for (const auto& m : movers) {
        const auto& rt = game.structures[m.index].route;
        if (!rt) continue;
        V3 d = rt->end;
        if (flatLength(d - j.pos) >= 7000.0f) continue;
        if (auto p = project(d + V3{0, 60, 0}); p && inRect(*p, 30, 45)) {
            drawPolyline(hudRT_.Get(), hudBrush_.Get(), {
                {p->x - 5, p->y - 9}, {p->x + 5, p->y - 9}, {p->x, p->y}, {p->x - 5, p->y - 9}
            }, kWhite);
            drawText(hudRT_.Get(), hudBrush_.Get(), "DEST", p->x, p->y - 16.0f, kWhite, 9.0f, 0.5f);
        }
    }

    if (game.egress() && !game.outcome.has_value()) {
        V3 e = game.exitPoint();
        V3 ew{e.x, std::max(j.pos.y, 300.0f), e.z};
        float left = flatLength(e - j.pos) / 1852.0f;
        if (auto p = project(ew); p && inRect(*p, 30, 45)) {
            drawPolyline(hudRT_.Get(), hudBrush_.Get(), {{p->x - 9, p->y}, {p->x, p->y - 9}, {p->x + 9, p->y}}, kAmber, 2.0f);
            drawPolyline(hudRT_.Get(), hudBrush_.Get(), {{p->x - 9, p->y + 7}, {p->x, p->y - 2}, {p->x + 9, p->y + 7}}, kAmber, 2.0f);
            std::snprintf(buf, sizeof(buf), "EXIT %.1f", left);
            drawText(hudRT_.Get(), hudBrush_.Get(), buf, p->x, p->y - 18.0f, kAmber, 11.0f, 0.5f);
        } else {
            drawEdgeArrow(cam, ew, kAmber, "EXIT", w, h);
        }
        std::snprintf(buf, sizeof(buf), "EGRESS %03d  %.1f NM", game.exitDegrees(), left);
        drawText(hudRT_.Get(), hudBrush_.Get(), buf, cx, h - 24.0f, kAmber, 13.0f, 0.5f, true);
    }

    drawStrikeCues(model, cam, w, h);

    // Bomb fall line and pipper
    if (game.impactPoint && (game.bombLock.has_value() || j.gear < 0.5f)) {
        if (auto p = project(*game.impactPoint)) {
            if (auto vn = cam.ndc(j.vel)) {
                drawPolyline(hudRT_.Get(), hudBrush_.Get(), {screen(*vn), *p}, withAlpha(kGreen, 0.5f));
            }
            bool hot = game.bombLock.has_value(), wall = game.bombBlocked;
            D2D1_COLOR_F col = hot ? (wall ? kAmber : kRed) : kGreen;
            hudBrush_->SetColor(col);
            hudRT_->DrawEllipse(D2D1::Ellipse(*p, 12.0f, 12.0f), hudBrush_.Get(), hot ? 2.0f : 1.0f);
            hudRT_->FillRectangle(D2D1::RectF(p->x - 1, p->y - 1, p->x + 2, p->y + 2), hudBrush_.Get());
            if (game.bombLock) {
                if (auto q = project(*game.bombLock)) {
                    drawPolyline(hudRT_.Get(), hudBrush_.Get(), {*p, *q}, kRed, 1.0f, dashStyle_.Get());
                    drawPolyline(hudRT_.Get(), hudBrush_.Get(), {
                        {q->x, q->y - 9}, {q->x + 9, q->y}, {q->x, q->y + 9}, {q->x - 9, q->y}, {q->x, q->y - 9}
                    }, kRed, 2.0f);
                }
            }
            if (hot) drawText(hudRT_.Get(), hudBrush_.Get(), wall ? "BLOCKED - GO STEEPER" : "RELEASE", p->x, p->y + 22.0f, col, 13.0f, 0.5f);
        }
    }
}

void HudAndUI::drawStrikeCues(const GameModel& model, const Camera& cam, float w, float h) {
    const Game& game = *model.game;
    const Structure* s = game.strikeTarget();
    if (game.outcome.has_value() || !s) return;

    float x = w * 0.5f, y = h - 24.0f;
    float d = flatLength(s->pos - game.jet.pos);
    bool blink = (static_cast<int>(game.time * 5.0f) % 2) == 0;

    if (auto cue = game.strikeCue()) {
        switch (*cue) {
            case StrikeCue::TooFar:
                drawText(hudRT_.Get(), hudBrush_.Get(),
                         "LOCK RANGE " + formatNm(airframeLockRange(game.jet.kind)) + "  -  NOW " + formatNm(d),
                         x, y, kAmber, 13.0f, 0.5f, true);
                break;
            case StrikeCue::TurnIn:
                drawText(hudRT_.Get(), hudBrush_.Get(), "POINT AT THE TARGET TO LOCK", x, y, kAmber, 13.0f, 0.5f, true);
                break;
            case StrikeCue::Locking:
                drawText(hudRT_.Get(), hudBrush_.Get(), "LOCKING", x, y, kGreen, 14.0f, 0.5f, true);
                break;
            case StrikeCue::Ready:
                drawText(hudRT_.Get(), hudBrush_.Get(), "LOCK  -  FIRE", x, y, blink ? kRed : kWhite, 18.0f, 0.5f, true);
                break;
            case StrikeCue::TooClose:
                drawText(hudRT_.Get(), hudBrush_.Get(), "TOO CLOSE  -  TURN AWAY", x, y, kRed, 13.0f, 0.5f, true);
                break;
        }
        drawSeekerBox(model, cam, s->pos + V3{0, s->half.y, 0}, w, h);
    } else if (auto t = game.fuse()) {
        bool safe = d > Game::kSafeRadius;
        std::string msg = std::string(safe ? "KEEP GOING" : "RUN")
                        + "  -  BLAST IN " + std::to_string(static_cast<int>(std::ceil(*t)))
                        + "  -  " + formatNm(d) + " OF " + formatNm(Game::kSafeRadius);
        drawText(hudRT_.Get(), hudBrush_.Get(), msg, x, y, safe ? kGreen : (blink ? kRed : kWhite), 14.0f, 0.5f, true);
    } else {
        const Shock* wv = nullptr;
        for (auto it = game.shocks.rbegin(); it != game.shocks.rend(); ++it) {
            if (it->nuclear && !it->reachedJet) { wv = &(*it); break; }
        }
        if (wv && game.time - wv->born < 25.0f) {
            float gap = std::max(0.0f, distance(wv->pos, game.jet.pos) - wv->radius(game.time)) / 1852.0f;
            float left = Game::kSafeRadius - distance(wv->pos, game.jet.pos);
            char buf[96];
            std::snprintf(buf, sizeof(buf), "SHOCKWAVE %.1f BEHIND  -  %s",
                          gap, (left > 0.0f ? ("SAFE IN " + formatNm(left)) : std::string("CLEAR")).c_str());
            drawText(hudRT_.Get(), hudBrush_.Get(), buf, x, y - 22.0f,
                     left > 0.0f ? (blink ? kRed : kWhite) : kGreen, 13.0f, 0.5f, true);
        }
    }
}

void HudAndUI::drawSeekerBox(const GameModel& model, const Camera& cam, const V3& target, float w, float h) {
    const Game& game = *model.game;
    float k = game.seeker;
    if (k <= 0.0f) return;

    float cx = w * 0.5f, cy = h * 0.5f;
    auto screen = [&](const V2& n) -> D2D1_POINT_2F { return D2D1::Point2F(cx + n.x * cx, cy - n.y * cy); };
    auto qn = cam.ndc(target - cam.pos);
    auto nn = cam.ndc(game.renderJetRot().act({0, 0, -1}));
    if (!qn || !nn) return;
    D2D1_POINT_2F q = screen(*qn), nose = screen(*nn);

    bool locked = (k >= 1.0f);
    float ease = k * k * (3.0f - 2.0f * k);
    float pulse = locked ? 2.0f * std::sin(game.time * 22.0f) : 0.0f;
    D2D1_POINT_2F c{nose.x + (q.x - nose.x) * ease, nose.y + (q.y - nose.y) * ease};

    if (model.firstPerson) {
        float e = 24.0f - 6.0f * ease + pulse;
        D2D1_COLOR_F col = locked ? kRed : kGreen;
        drawPolyline(hudRT_.Get(), hudBrush_.Get(), {
            {c.x, c.y - e}, {c.x + e, c.y}, {c.x, c.y + e}, {c.x - e, c.y}, {c.x, c.y - e}
        }, col, 2.0f);
        if (locked) drawText(hudRT_.Get(), hudBrush_.Get(), "LOCK", c.x, c.y - e - 12.0f, kRed, 13.0f, 0.5f);
        return;
    }

    float r = 74.0f + (19.0f - 74.0f) * ease + pulse;
    float turn = (1.0f - ease) * kPi;
    D2D1_COLOR_F col = locked ? kRed : ((static_cast<int>(game.time * (6.0f + 14.0f * k)) % 2 == 0) ? kGreen : kWhite);
    auto at = [&](float x, float y, float a) -> D2D1_POINT_2F {
        return {c.x + x * std::cos(a) - y * std::sin(a), c.y + x * std::sin(a) + y * std::cos(a)};
    };
    for (int s = 0; s < 4; ++s) {
        float a = turn + static_cast<float>(s) * kPi * 0.5f;
        drawPolyline(hudRT_.Get(), hudBrush_.Get(), {at(r, r * 0.45f, a), at(r, r, a), at(r * 0.45f, r, a)}, col, 2.0f);
    }
    if (locked) {
        float e = r;
        drawPolyline(hudRT_.Get(), hudBrush_.Get(), {
            at(0, -e, 0), at(e, 0, 0), at(0, e, 0), at(-e, 0, 0), at(0, -e, 0)
        }, kRed, 2.0f);
        drawText(hudRT_.Get(), hudBrush_.Get(), "LOCK", c.x, c.y - r - 12.0f, kRed, 13.0f, 0.5f);
    } else {
        drawPolyline(hudRT_.Get(), hudBrush_.Get(), {c, q}, withAlpha(col, 0.6f), 1.0f, dashStyle_.Get());
    }
}

void HudAndUI::drawLandingAids(const GameModel& model, const Camera& cam, float w, float h) {
    const Game& game = *model.game;
    float cx = w * 0.5f, cy = h * 0.5f;
    auto screen = [&](const V2& n) -> D2D1_POINT_2F { return D2D1::Point2F(cx + n.x * cx, cy - n.y * cy); };
    auto project = [&](const V3& world) -> std::optional<D2D1_POINT_2F> {
        auto n = cam.ndc(world - cam.pos);
        return n ? std::optional<D2D1_POINT_2F>(screen(*n)) : std::nullopt;
    };

    float y = Airbase::kLevel + 1.0f, rw = Airbase::kRunwayHalfWidth;
    float nearZ = Airbase::kZ - Airbase::kHalfLength, farZ = Airbase::kZ + Airbase::kHalfLength;
    V3 q[4] = {{-rw, y, nearZ}, {rw, y, nearZ}, {rw, y, farZ}, {-rw, y, farZ}};
    for (int i = 0; i < 4; ++i) {
        if (auto p1 = project(q[i]), p2 = project(q[(i + 1) % 4]); p1 && p2) {
            drawPolyline(hudRT_.Get(), hudBrush_.Get(), {*p1, *p2}, withAlpha(kGreen, 0.7f));
        }
    }

    auto ils = game.ils();
    if (!ils) return;
    D2D1_POINT_2F v = {cx, cy};
    if (auto vn = cam.ndc(game.jet.vel)) v = screen(*vn);
    D2D1_POINT_2F c = {clampf(v.x, cx - 50.0f, cx + 50.0f), clampf(v.y, cy - 40.0f, cy + 30.0f)};
    constexpr float full = 44.0f, arm = 52.0f;
    hudBrush_->SetColor(kDim);
    for (float k : {-1.0f, -0.5f, 0.5f, 1.0f}) {
        hudRT_->FillRectangle(D2D1::RectF(c.x + k * full - 1, c.y - 1, c.x + k * full + 1, c.y + 1), hudBrush_.Get());
        hudRT_->FillRectangle(D2D1::RectF(c.x - 1, c.y + k * full - 1, c.x + 1, c.y + k * full + 1), hudBrush_.Get());
    }
    if (!model.firstPerson) {
        hudBrush_->SetColor(kGreen);
        hudRT_->DrawEllipse(D2D1::Ellipse(c, 5.0f, 5.0f), hudBrush_.Get(), 1.0f);
    }
    float x = c.x + ils->course * full, hy = c.y - ils->slope * full;
    drawPolyline(hudRT_.Get(), hudBrush_.Get(), {{x, c.y - arm}, {x, c.y + arm}}, kGreen, 2.0f,
                 std::fabs(ils->course) >= 1.0f ? dashStyleLong_.Get() : nullptr);
    drawPolyline(hudRT_.Get(), hudBrush_.Get(), {{c.x - arm, hy}, {c.x + arm, hy}}, kGreen, 2.0f,
                 std::fabs(ils->slope) >= 1.0f ? dashStyleLong_.Get() : nullptr);
}

void HudAndUI::drawLadder(const Aircraft& j, const Camera& cam, float w, float h) {
    float cx = w * 0.5f, cy = h * 0.5f;
    float focal = cy / cam.tanY;
    float pitch = j.pitchAngle() * 180.0f / kPi;

    hudRT_->PushAxisAlignedClip(D2D1::RectF(cx - 125.0f, 44.0f, cx + 125.0f, h - 44.0f),
                                hudSharp_ ? D2D1_ANTIALIAS_MODE_PER_PRIMITIVE : D2D1_ANTIALIAS_MODE_ALIASED);
    D2D1_MATRIX_3X2_F saved;
    hudRT_->GetTransform(&saved);
    D2D1_MATRIX_3X2_F rot = D2D1::Matrix3x2F::Rotation(-j.bankAngle() * 180.0f / kPi)
                          * D2D1::Matrix3x2F::Translation(cx, cy) * saved;
    hudRT_->SetTransform(rot);

    for (int d = -90; d <= 90; d += 5) {
        float off = static_cast<float>(d) - pitch;
        if (std::fabs(off) >= 30.0f) continue;
        float y = -std::tan(off * kPi / 180.0f) * focal;
        float half = (d == 0) ? 110.0f : ((d % 10 == 0) ? 62.0f : 44.0f);
        constexpr float gap = 24.0f;
        float tick = (d == 0) ? 0.0f : (d > 0 ? 6.0f : -6.0f);
        for (float s : {-1.0f, 1.0f}) {
            drawPolyline(hudRT_.Get(), hudBrush_.Get(), {{s * gap, y}, {s * half, y}}, kGreen, 1.0f,
                         d < 0 ? dashStyleLong_.Get() : nullptr);
            if (tick != 0.0f) {
                drawPolyline(hudRT_.Get(), hudBrush_.Get(), {{s * half, y}, {s * half, y + tick}}, kGreen, 1.0f);
            }
            if (d % 10 == 0 && d != 0) {
                drawText(hudRT_.Get(), hudBrush_.Get(), std::to_string(std::abs(d)), s * (half + 13.0f), y, kGreen, 10.0f, 0.5f);
            }
        }
    }
    hudRT_->SetTransform(saved);
    hudRT_->PopAxisAlignedClip();
}

void HudAndUI::drawEdgeArrow(const Camera& cam, const V3& worldPos, D2D1_COLOR_F col, const std::string& label, float w, float h) {
    V3 v = cam.rot.inverse().act(worldPos - cam.pos);
    float dx = v.x, dy = -v.y;
    float l = std::max(std::hypot(dx, dy), 0.001f);
    dx /= l; dy /= l;
    constexpr float r = 105.0f;
    float px = w * 0.5f + dx * r, py = h * 0.5f + dy * r;
    float nx = -dy, ny = dx;

    ComPtr<ID2D1PathGeometry> geo;
    if (SUCCEEDED(d2dFactory_->CreatePathGeometry(geo.GetAddressOf()))) {
        ComPtr<ID2D1GeometrySink> sink;
        if (SUCCEEDED(geo->Open(sink.GetAddressOf()))) {
            sink->BeginFigure({px + dx * 11, py + dy * 11}, D2D1_FIGURE_BEGIN_FILLED);
            sink->AddLine({px + nx * 6, py + ny * 6});
            sink->AddLine({px - nx * 6, py - ny * 6});
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            sink->Close();
            hudBrush_->SetColor(col);
            hudRT_->FillGeometry(geo.Get(), hudBrush_.Get());
        }
    }
    drawText(hudRT_.Get(), hudBrush_.Get(), label, px - dx * 14.0f, py - dy * 14.0f, col, 10.0f, 0.5f);
}

void HudAndUI::drawThreats(const GameModel& model, const Camera& cam, float w, float h) {
    const Game& game = *model.game;
    auto project = [&](const V3& world) -> std::optional<D2D1_POINT_2F> {
        auto n = cam.ndc(world - cam.pos);
        if (!n) return std::nullopt;
        return D2D1::Point2F(w * 0.5f + n->x * w * 0.5f, h * 0.5f - n->y * h * 0.5f);
    };
    auto inRect = [&](D2D1_POINT_2F p, float dx, float dy) {
        return p.x >= dx && p.x <= w - dx && p.y >= dy && p.y <= h - dy;
    };

    char buf[32];
    float alpha = game.renderAlpha();
    V3 jPos = game.renderJetPos();
    for (Missile* m : game.inbound()) {
        V3 mPos = m->prevPos + (m->pos - m->prevPos) * alpha;
        float dist = distance(mPos, jPos);
        bool on = (static_cast<int>(game.time * (Game::timeToImpact(*m, game.jet) < 3.5f ? 16.0f : 7.0f)) % 2) == 0;
        std::snprintf(buf, sizeof(buf), "%.1f", dist / 1852.0f);
        if (auto p = project(mPos); p && inRect(*p, 10, 30)) {
            if (on) {
                drawPolyline(hudRT_.Get(), hudBrush_.Get(), {
                    {p->x, p->y - 10}, {p->x + 10, p->y}, {p->x, p->y + 10}, {p->x - 10, p->y}, {p->x, p->y - 10}
                }, kRed, 2.0f);
            }
            if (m->homing) {
                hudBrush_->SetColor(kRed);
                hudRT_->FillRectangle(D2D1::RectF(p->x - 3, p->y - 3, p->x + 3, p->y + 3), hudBrush_.Get());
            }
            drawText(hudRT_.Get(), hudBrush_.Get(), buf, p->x, p->y + 17.0f, kRed, 10.0f, 0.5f);
        } else {
            drawEdgeArrow(cam, mPos, kRed, buf, w, h);
        }
    }
    for (const auto& s : game.guns) {
        if (s->dead || distance(s->pos, cam.pos) >= 4600.0f) continue;
        if (auto p = project(s->muzzlePos()); p && inRect(*p, 20, 40)) {
            drawPolyline(hudRT_.Get(), hudBrush_.Get(), {
                {p->x - 4, p->y + 3}, {p->x, p->y - 4}, {p->x + 4, p->y + 3}, {p->x - 4, p->y + 3}
            }, kOrange);
            drawText(hudRT_.Get(), hudBrush_.Get(), "CIWS", p->x, p->y - 11.0f, kOrange, 9.0f, 0.5f);
        }
    }
    for (const auto& s : game.sams) {
        if (!s->alive() || s->state == SAMSite::State::Search || distance(s->pos, cam.pos) >= 9000.0f) continue;
        if (auto p = project(s->antenna())) {
            hudBrush_->SetColor(withAlpha(kRed, 0.8f));
            hudRT_->DrawRectangle(D2D1::RectF(p->x - 5, p->y - 5, p->x + 5, p->y + 5), hudBrush_.Get(), 1.0f);
            drawText(hudRT_.Get(), hudBrush_.Get(), "SAM", p->x, p->y - 12.0f, kRed, 9.0f, 0.5f);
        }
    }
}

void HudAndUI::drawRadar(const GameModel& model, const HudLayout& lay) {
    const Game& game = *model.game;
    const Aircraft& j = game.jet;
    V2 c = lay.radar;
    float r = lay.radarR, range = radarRange(), scale = r / range;

    hudBrush_->SetColor({0.01f, 0.09f, 0.05f, 0.78f});
    hudRT_->FillEllipse(D2D1::Ellipse({c.x, c.y}, r, r), hudBrush_.Get());
    hudBrush_->SetColor(withAlpha(kGreen, 0.45f));
    hudRT_->DrawEllipse(D2D1::Ellipse({c.x, c.y}, r, r), hudBrush_.Get(), 1.0f);
    hudRT_->DrawEllipse(D2D1::Ellipse({c.x, c.y}, r * 0.5f, r * 0.5f), hudBrush_.Get(), 1.0f);

    float h = j.heading();
    float ch = std::cos(h), sh = std::sin(h);
    auto plotRaw = [&](const V3& w) -> D2D1_POINT_2F {
        V3 d = w - j.pos;
        float x = (d.x * ch + d.z * sh) * scale;
        float y = (-d.x * sh + d.z * ch) * scale;
        return {c.x + x, c.y + y};
    };
    auto plot = [&](const V3& w) -> std::pair<D2D1_POINT_2F, bool> {
        V3 d = w - j.pos;
        float x = (d.x * ch + d.z * sh) * scale;
        float y = (-d.x * sh + d.z * ch) * scale;
        float l = std::hypot(x, y), lim = r - 7.0f;
        bool inside = (l <= lim);
        if (!inside) { x *= lim / l; y *= lim / l; }
        return {{c.x + x, c.y + y}, inside};
    };

    ComPtr<ID2D1EllipseGeometry> radarClip;
    d2dFactory_->CreateEllipseGeometry(D2D1::Ellipse({c.x, c.y}, r, r), radarClip.GetAddressOf());
    auto pushRadarClip = [&]() -> bool {
        if (!radarClip || !hudClipLayer_) return false;
        hudRT_->PushLayer(D2D1::LayerParameters(D2D1::RectF(c.x - r, c.y - r, c.x + r, c.y + r), radarClip.Get()),
                          hudClipLayer_.Get());
        return true;
    };

    auto nPt = plot(j.pos + V3{0, 0, -90000}).first;
    drawText(hudRT_.Get(), hudBrush_.Get(), "N", nPt.x, nPt.y, kDim, 9.0f, 0.5f);

    bool blink = (static_cast<int>(game.time * 6.0f) % 2) == 0;
    if (game.egress() && !game.outcome.has_value()) {
        auto ep = plot(game.exitPoint()).first;
        drawPolyline(hudRT_.Get(), hudBrush_.Get(), {{c.x, c.y}, ep}, withAlpha(kAmber, 0.6f));
        drawText(hudRT_.Get(), hudBrush_.Get(), "E", ep.x, ep.y, kAmber, 12.0f, 0.5f);
    }

    // Ghost radar visibility rings
    if (airframeHasBay(j.kind)) {
        bool clipped = pushRadarClip();
        hudBrush_->SetColor(withAlpha(game.bay > 0.0f ? kRed : kGreen, game.bay > 0.0f ? 0.5f : 0.35f));
        float q = SAMSite::kDetectRange * game.visibility() * scale;
        for (const auto& s : game.sams) {
            if (!s->alive() || !s->awake) continue;
            auto at = plotRaw(s->pos);
            hudRT_->DrawEllipse(D2D1::Ellipse(at, q, q), hudBrush_.Get(), 1.0f);
        }
        if (clipped) hudRT_->PopLayer();
    }

    for (const auto& s : game.sams) {
        if (!s->alive() || !s->awake) continue;
        auto [p, inside] = plot(s->pos);
        D2D1_COLOR_F col = s->state == SAMSite::State::Search ? kGreen : (s->state == SAMSite::State::Track ? kAmber : kRed);
        if (s->state != SAMSite::State::Search && inside) {
            hudBrush_->SetColor(col);
            hudRT_->DrawEllipse(D2D1::Ellipse(p, 8.0f, 8.0f), hudBrush_.Get(), 1.0f);
        }
        drawText(hudRT_.Get(), hudBrush_.Get(), "S", p.x, p.y, col, 11.0f, 0.5f);
    }
    for (const auto& g : game.guns) {
        if (g->dead) continue;
        auto [p, inside] = plot(g->pos);
        if (inside) {
            hudBrush_->SetColor({1.0f, 0.55f, 0.1f, 1.0f});
            hudRT_->FillRectangle(D2D1::RectF(p.x - 1, p.y - 3, p.x + 2, p.y + 3), hudBrush_.Get());
        }
    }

    // Remaining road or sea lane ahead of each moving convoy/ship
    for (const auto& m : game.movers()) {
        const auto& rt = game.structures[m.index].route;
        if (!rt) continue;
        bool urgent = m.left < 60.0f;
        D2D1_COLOR_F col = urgent ? kRed : D2D1_COLOR_F{1, 1, 1, 0.4f};
        std::optional<D2D1_POINT_2F> last;
        for (float s = rt->travelled(game.time); s < rt->lane->length + 150.0f; s += 150.0f) {
            V2 q = rt->lane->at(s);
            auto [p, inside] = plot({q.x, 0.0f, q.y});
            if (inside && last) drawPolyline(hudRT_.Get(), hudBrush_.Get(), {*last, p}, col, 1.0f);
            last = inside ? std::optional<D2D1_POINT_2F>(p) : std::nullopt;
        }
        auto [ep, inside] = plot(rt->end);
        if (inside) {
            hudBrush_->SetColor(urgent ? kRed : kWhite);
            hudRT_->FillEllipse(D2D1::Ellipse(ep, 2.5f, 2.5f), hudBrush_.Get());
        }
    }

    for (const auto& s : game.structures) {
        if (!s.primary || !s.alive()) continue;
        auto tp = plot(s.pos).first;
        if (s.kind == Structure::Kind::Plant) {
            bool clipped = pushRadarClip();
            auto at = plotRaw(s.pos);
            float qr = Game::kSafeRadius * scale;
            hudBrush_->SetColor(kRed);
            hudRT_->DrawEllipse(D2D1::Ellipse(at, qr, qr), hudBrush_.Get(), 1.0f);
            if (game.bombsLeft > 0) {
                float lr = airframeLockRange(j.kind) * scale;
                hudBrush_->SetColor(kAmber);
                hudRT_->DrawEllipse(D2D1::Ellipse(at, lr, lr), hudBrush_.Get(), 1.0f, dashStyle_.Get());
            }
            if (clipped) hudRT_->PopLayer();
            hudBrush_->SetColor(kRed);
            hudRT_->FillRectangle(D2D1::RectF(tp.x - 4, tp.y - 4, tp.x + 4, tp.y + 4), hudBrush_.Get());
        } else if (s.route.has_value()) {
            float a = s.yaw - h;
            float ux = std::sin(a), uy = -std::cos(a);
            drawPolyline(hudRT_.Get(), hudBrush_.Get(), {
                {tp.x + ux * 6, tp.y + uy * 6},
                {tp.x - ux * 4 - uy * 4, tp.y - uy * 4 + ux * 4},
                {tp.x - ux * 4 + uy * 4, tp.y - uy * 4 - ux * 4},
                {tp.x + ux * 6, tp.y + uy * 6}
            }, kAmber, 1.0f);
        } else {
            hudBrush_->SetColor(kAmber);
            hudRT_->DrawRectangle(D2D1::RectF(tp.x - 3, tp.y - 3, tp.x + 3, tp.y + 3), hudBrush_.Get(), 1.0f);
        }
    }

    if (game.survival) {
        bool clipped = pushRadarClip();
        auto at = plotRaw({0, 0, 0});
        float q = Survival::kRadius * scale;
        hudBrush_->SetColor(kBlue);
        hudRT_->DrawEllipse(D2D1::Ellipse(at, q, q), hudBrush_.Get(), 1.0f);
        if (clipped) hudRT_->PopLayer();
    } else {
        auto b = plot(Airbase::center()).first;
        float way = game.landingDirection();
        V2 u{sh * way, ch * way};
        float len = std::max(10.0f, Airbase::kHalfLength * scale);
        D2D1_POINT_2F tip{b.x + u.x * len, b.y + u.y * len};
        D2D1_POINT_2F tail{b.x - u.x * len, b.y - u.y * len};
        drawPolyline(hudRT_.Get(), hudBrush_.Get(), {tail, tip}, kBlue, 2.0f);
        drawPolyline(hudRT_.Get(), hudBrush_.Get(), {
            {tip.x - u.x * 6 - u.y * 5, tip.y - u.y * 6 + u.x * 5}, tip,
            {tip.x - u.x * 6 + u.y * 5, tip.y - u.y * 6 - u.x * 5}
        }, kBlue, 2.0f);
    }

    drawText(hudRT_.Get(), hudBrush_.Get(), std::to_string(static_cast<int>(kRanges[rangeIndex_] / 1852.0f)) + " NM",
             c.x, c.y + r * 0.5f + 8.0f, kDim, 9.0f, 0.5f);

    for (const auto& m : game.missiles) {
        auto p = plot(m->pos).first;
        if (m->guiding && !m->fooled()) drawPolyline(hudRT_.Get(), hudBrush_.Get(), {p, {c.x, c.y}}, kRed);
        hudBrush_->SetColor(m->guiding ? (blink ? kRed : kWhite) : kDim);
        hudRT_->FillRectangle(D2D1::RectF(p.x - 2, p.y - 2, p.x + 3, p.y + 3), hudBrush_.Get());
    }
    hudBrush_->SetColor(kWhite);
    for (const auto& b : game.bombs) {
        auto p = plot(b.pos).first;
        hudRT_->FillRectangle(D2D1::RectF(std::round(p.x) - 1, std::round(p.y) - 1, std::round(p.x) + 2, std::round(p.y) + 2), hudBrush_.Get());
    }
    drawPolyline(hudRT_.Get(), hudBrush_.Get(), {
        {c.x, c.y - 5}, {c.x + 4, c.y + 4}, {c.x - 4, c.y + 4}, {c.x, c.y - 5}
    }, kWhite);
}

void HudAndUI::drawControls(const GameModel& model, const HudLayout& lay) {
    const Game& game = *model.game;
    const auto labels = controlLabels(model.style);

    // Power slider
    const auto& t = lay.throttle;
    float v = model.throttle;
    hudBrush_->SetColor(kPanel);
    hudRT_->FillRectangle(D2D1::RectF(t.x, t.y, t.x + t.w, t.y + t.h), hudBrush_.Get());
    float ix = t.x + 6, iy = t.y + 6, iw = t.w - 12, ih = t.h - 12;
    float ab = Aircraft::kAbThreshold, bz = Aircraft::kBrakeZone;
    bool braking = v < bz;
    constexpr int seg = 16;
    float sh = ih / static_cast<float>(seg);
    for (int k = 0; k < seg; ++k) {
        float f = (static_cast<float>(k) + 0.5f) / static_cast<float>(seg);
        bool lit = f <= v || (braking && f < bz);
        D2D1_COLOR_F c = f < bz ? withAlpha(kBlue, braking ? 1.0f : 0.35f)
                       : (lit ? (f > ab ? kAmber : kGreen) : D2D1_COLOR_F{1, 1, 1, 0.13f});
        hudBrush_->SetColor(c);
        float topY = iy + ih - static_cast<float>(k + 1) * sh + 1.0f;
        hudRT_->FillRectangle(D2D1::RectF(ix, topY, ix + iw, topY + sh - 2.0f), hudBrush_.Get());
    }
    if (!braking) drawText(hudRT_.Get(), hudBrush_.Get(), "BRK", t.x + t.w * 0.5f, iy + ih - bz * ih * 0.5f, kWhite, 10.0f, 0.5f);
    float ky = iy + ih - v * ih;
    hudBrush_->SetColor(kWhite);
    hudRT_->FillRectangle(D2D1::RectF(t.x - 3, ky - 4, t.x + t.w + 3, ky + 4), hudBrush_.Get());
    hudBrush_->SetColor(kDim);
    hudRT_->DrawRectangle(D2D1::RectF(t.x, t.y, t.x + t.w, t.y + t.h), hudBrush_.Get(), 1.0f);
    drawText(hudRT_.Get(), hudBrush_.Get(), braking ? "BRAKE" : (v > ab ? "BURNER" : "PWR"),
             t.x + t.w * 0.5f, t.y - 10.0f, braking ? kBlue : (v > ab ? kAmber : kWhite), 10.0f, 0.5f);

    if (game.survival) {
        float x = lay.stick.x - lay.stickR, y = 20.0f;
        int best = model.board.entries.empty() ? 0 : model.board.entries[0].score;
        drawText(hudRT_.Get(), hudBrush_.Get(), formatClock(game.survived()), x, y, kWhite, 18.0f);
        drawText(hudRT_.Get(), hudBrush_.Get(), "WAVE " + std::to_string(std::max(1, game.wave)), x + 62.0f, y + 1.0f, kAmber, 12.0f);
        int sc = game.score();
        drawText(hudRT_.Get(), hudBrush_.Get(), "SCORE " + std::to_string(sc), x, y + 19.0f, sc > best ? kGreen : kWhite, 12.0f);
        if (best > 0) drawText(hudRT_.Get(), hudBrush_.Get(), "BEST " + std::to_string(best), x, y + 34.0f, kDim, 10.0f);
    } else {
        // Fuel
        float fl = game.jet.fuel;
        bool low = fl < Game::kLowFuel;
        D2D1_COLOR_F fc = fl < 0.1f ? kRed : (low ? kAmber : kGreen);
        RectF fr{lay.stick.x - lay.stickR + 34.0f, 16.0f, 112.0f, 14.0f};
        drawText(hudRT_.Get(), hudBrush_.Get(), "FUEL", fr.x - 6.0f, fr.y + fr.h * 0.5f, low ? fc : kWhite, 11.0f, 1.0f);
        hudBrush_->SetColor(kPanel);
        hudRT_->FillRectangle(D2D1::RectF(fr.x, fr.y, fr.x + fr.w, fr.y + fr.h), hudBrush_.Get());
        if (!low || (static_cast<int>(game.time * 3.0f) % 2) == 0) {
            hudBrush_->SetColor(fc);
            hudRT_->FillRectangle(D2D1::RectF(fr.x + 2, fr.y + 2, fr.x + 2 + (fr.w - 4) * fl, fr.y + fr.h - 2), hudBrush_.Get());
        }
        float mx = fr.x + 2.0f + (fr.w - 4.0f) * Game::kLowFuel;
        drawPolyline(hudRT_.Get(), hudBrush_.Get(), {{mx, fr.y}, {mx, fr.y + fr.h}}, kWhite);
        hudBrush_->SetColor(kDim);
        hudRT_->DrawRectangle(D2D1::RectF(fr.x, fr.y, fr.x + fr.w, fr.y + fr.h), hudBrush_.Get(), 1.0f);

        // Moving target distances left
        if (!game.outcome.has_value()) {
            auto movers = game.movers();
            for (size_t n = 0; n < movers.size(); ++n) {
                const auto& m = movers[n];
                D2D1_COLOR_F col = m.left < 60.0f
                    ? ((m.left < 30.0f && (static_cast<int>(game.time * 4.0f) % 2) == 0) ? kWhite : kRed)
                    : (n == 0 ? kAmber : kDim);
                std::string line = std::string(game.structures[m.index].kind == Structure::Kind::Ship ? "SHIP " : "CONVOY ")
                                 + toGoNm(game, m.index) + " NM" + (n == 0 ? " TO GO" : "");
                drawText(hudRT_.Get(), hudBrush_.Get(), line, fr.x, fr.y + fr.h + 14.0f + static_cast<float>(n) * 16.0f, col, 12.0f);
            }
        }
    }

    drawLegend(model, lay);

    if (!game.survival) {
        // Chaff
        V2 q = lay.chaff; float qr = lay.chaffR;
        hudBrush_->SetColor(game.chaffLeft == 0 ? kPanel : withAlpha(kBlue, 0.5f + chaffFlash_ * 0.5f));
        hudRT_->FillEllipse(D2D1::Ellipse({q.x, q.y}, qr, qr), hudBrush_.Get());
        hudBrush_->SetColor(withAlpha(kWhite, 0.8f));
        hudRT_->DrawEllipse(D2D1::Ellipse({q.x, q.y}, qr, qr), hudBrush_.Get(), 1.0f);
        drawText(hudRT_.Get(), hudBrush_.Get(), labels.chaff, q.x - qr - 7.0f, q.y, kWhite, 10.0f, 1.0f);
        drawText(hudRT_.Get(), hudBrush_.Get(), "CHAFF", q.x, q.y - 6.0f, kWhite, 9.0f, 0.5f);
        drawText(hudRT_.Get(), hudBrush_.Get(), "x" + std::to_string(game.chaffLeft), q.x, q.y + 7.0f, kWhite, 11.0f, 0.5f);

        // Bomb / Nuke
        V2 b = lay.bomb; float br = lay.bombR;
        hudBrush_->SetColor(game.bombsLeft == 0 ? kPanel : withAlpha(kRed, 0.6f + bombFlash_ * 0.4f));
        hudRT_->FillEllipse(D2D1::Ellipse({b.x, b.y}, br, br), hudBrush_.Get());
        hudBrush_->SetColor(withAlpha(kWhite, 0.8f));
        hudRT_->DrawEllipse(D2D1::Ellipse({b.x, b.y}, br, br), hudBrush_.Get(), 1.0f);
        drawText(hudRT_.Get(), hudBrush_.Get(), labels.bomb, b.x - br - 7.0f, b.y, kWhite, 10.0f, 1.0f);
        drawText(hudRT_.Get(), hudBrush_.Get(), game.strikeOn() ? "NUKE" : "BOMB", b.x, b.y - 6.0f, kWhite, 9.0f, 0.5f);
        drawText(hudRT_.Get(), hudBrush_.Get(), "x" + std::to_string(game.bombsLeft), b.x, b.y + 6.0f, kWhite, 11.0f, 0.5f);
    }

    drawText(hudRT_.Get(), hudBrush_.Get(), labels.map, lay.radar.x - lay.radarR + 6.0f, lay.radar.y - lay.radarR + 8.0f, kDim, 10.0f, 0.5f);

    // Corner buttons
    auto drawCorner = [&](const RectF& rc, const char* lbl) {
        hudBrush_->SetColor(kPanel);
        hudRT_->FillRectangle(D2D1::RectF(rc.x, rc.y, rc.x + rc.w, rc.y + rc.h), hudBrush_.Get());
        hudBrush_->SetColor(kDim);
        hudRT_->DrawRectangle(D2D1::RectF(rc.x, rc.y, rc.x + rc.w, rc.y + rc.h), hudBrush_.Get(), 1.0f);
        drawText(hudRT_.Get(), hudBrush_.Get(), lbl, rc.x + rc.w * 0.5f, rc.y + rc.h * 0.5f, kWhite, 11.0f, 0.5f);
    };
    drawCorner(lay.view, model.firstPerson ? "CHASE" : "PILOT");
    drawCorner(lay.pause, "II");
}

void HudAndUI::drawLegend(const GameModel& model, const HudLayout& lay) {
    constexpr float r = 26.0f;
    V2 c{lay.stick.x - lay.stickR + r, lay.stick.y + lay.stickR - r - 10.0f};
    hudBrush_->SetColor(kPanel);
    hudRT_->FillRectangle(D2D1::RectF(c.x - r, c.y - r, c.x + r, c.y + r), hudBrush_.Get());
    hudBrush_->SetColor(kDim);
    hudRT_->DrawRectangle(D2D1::RectF(c.x - r, c.y - r, c.x + r, c.y + r), hudBrush_.Get(), 1.0f);
    drawPolyline(hudRT_.Get(), hudBrush_.Get(), {{c.x - r, c.y}, {c.x + r, c.y}}, {1, 1, 1, 0.2f});
    drawPolyline(hudRT_.Get(), hudBrush_.Get(), {{c.x, c.y - r}, {c.x, c.y + r}}, {1, 1, 1, 0.2f});
    hudBrush_->SetColor(kWhite);
    float sx = c.x + model.stick.x * (r - 4.0f), sy = c.y + model.stick.y * (r - 4.0f);
    hudRT_->FillRectangle(D2D1::RectF(sx - 3, sy - 3, sx + 3, sy + 3), hudBrush_.Get());
    float rx = c.x + model.rudder * (r - 4.0f);
    hudRT_->FillRectangle(D2D1::RectF(rx - 2, c.y + r + 3, rx + 2, c.y + r + 9), hudBrush_.Get());

    if (model.game->time >= 14.0f) return;
    auto l = controlLabels(model.style);
    std::string rud = std::string(l.rudderL) + " / " + l.rudderR;
    std::vector<std::pair<std::string, const char*>> rows = {
        {l.steer, "FLY"}, {l.power, "POWER"}, {rud, "RUDDER"}
    };
    if (!model.game->survival) {
        rows.push_back({l.bomb, "BOMB"});
        rows.push_back({l.chaff, "CHAFF"});
    }
    rows.push_back({l.map, "MAP RANGE"});
    rows.push_back({l.camera, "CAMERA"});
    rows.push_back({l.pause, "PAUSE"});

    float x = c.x - r, top = c.y - r - 18.0f - static_cast<float>(rows.size()) * 15.0f;
    hudBrush_->SetColor(kPanel);
    hudRT_->FillRectangle(D2D1::RectF(x, top - 6, x + 168, top + static_cast<float>(rows.size()) * 15.0f + 6), hudBrush_.Get());
    for (size_t i = 0; i < rows.size(); ++i) {
        float y = top + static_cast<float>(i) * 15.0f + 7.0f;
        drawText(hudRT_.Get(), hudBrush_.Get(), rows[i].first, x + 82.0f, y, kWhite, 10.0f, 1.0f);
        drawText(hudRT_.Get(), hudBrush_.Get(), rows[i].second, x + 92.0f, y, kGreen, 10.0f);
    }
}

void HudAndUI::drawBanners(const GameModel& model, float w, float h) {
    const Game& game = *model.game;
    float x = w * 0.5f;
    bool blink = (static_cast<int>(game.time * 5.0f) % 2) == 0;

    if (game.survival && game.countdown() > 0.0f && !game.outcome.has_value()) {
        drawText(hudRT_.Get(), hudBrush_.Get(), "ENEMIES FIRE IN", x, 124.0f, kWhite, 13.0f, 0.5f, true);
        drawText(hudRT_.Get(), hudBrush_.Get(), std::to_string(static_cast<int>(std::ceil(game.countdown()))),
                 x, 158.0f, game.countdown() < 3.0f ? kRed : kAmber, 44.0f, 0.5f);
    }
    if (game.messageTime > 0.0f && !game.message.empty()) {
        drawText(hudRT_.Get(), hudBrush_.Get(), game.message, x, 92.0f, kWhite, 14.0f, 0.5f, true);
    }
    if (!game.jet.alive || game.outcome.has_value()) return;

    float news = game.time - game.updatedAt;
    if (news < 7.0f && game.bombsLeft > 0) {
        bool on = news > 1.6f || (static_cast<int>(news * 6.0f) % 2) == 0;
        if (on) drawText(hudRT_.Get(), hudBrush_.Get(), "MISSION UPDATE", x, 96.0f, kRed, 24.0f, 0.5f, true);
        if (news > 0.8f) drawText(hudRT_.Get(), hudBrush_.Get(), "NEW TARGET FOUND - HEAVY SAM DEFENCES", x, 122.0f, kWhite, 13.0f, 0.5f, true);
        if (news > 1.8f) drawText(hudRT_.Get(), hudBrush_.Get(), "ONE NUCLEAR MISSILE: LOCK ON, FIRE, THEN RUN", x, 142.0f, kWhite, 13.0f, 0.5f, true);
    }

    if (game.jet.stall > 0.25f) {
        drawText(hudRT_.Get(), hudBrush_.Get(), game.jet.stalled ? "STALL - EASE OFF, ADD POWER" : "SLOW",
                 x, h * 0.66f, game.jet.stalled ? kRed : kAmber, 14.0f, 0.5f, true);
    }
    float y = 62.0f;
    if (game.servicing) {
        char buf[128];
        std::snprintf(buf, sizeof(buf), "BOMBS %d/%d   CHAFF %d/%d   REPAIR %d%%   FUEL %d%%",
                      game.bombsLeft, game.fullLoad(), game.chaffLeft, game.chaffLoad(),
                      static_cast<int>(game.jet.hp), static_cast<int>(game.jet.fuel * 100.0f));
        drawText(hudRT_.Get(), hudBrush_.Get(), buf, x, y, kBlue, 14.0f, 0.5f, true);
    } else if (game.groundWarning() && blink) {
        drawText(hudRT_.Get(), hudBrush_.Get(), "PULL UP", x, y, kRed, 20.0f, 0.5f, true);
    } else if (Missile* m = game.closestMissile()) {
        V3 d = m->pos - game.jet.pos;
        float rel = (std::atan2(d.x, -d.z) - game.jet.heading()) * 6.0f / kPi;
        int clock = static_cast<int>(std::round(rel)) % 12;
        if (clock <= 0) clock += 12;
        int n = static_cast<int>(game.inbound().size());
        char buf[64];
        if (n > 1) std::snprintf(buf, sizeof(buf), "%d MISSILES - NEAREST %d O'CLOCK", n, clock);
        else std::snprintf(buf, sizeof(buf), "MISSILE %d O'CLOCK", clock);
        drawText(hudRT_.Get(), hudBrush_.Get(), buf, x, y, blink ? kRed : kWhite, 14.0f, 0.5f, true);
    } else {
        bool locked = false;
        for (const auto& s : game.sams) if (s->alive() && s->state != SAMSite::State::Search) { locked = true; break; }
        if (locked) drawText(hudRT_.Get(), hudBrush_.Get(), "RADAR LOCK", x, y, kAmber, 12.0f, 0.5f, true);
    }
}

// MARK: Crisp UI Panels (Direct2D on Backbuffer)

void HudAndUI::drawFocusRing(float x, float y, float w, float h, bool active) {
    if (!active) return;
    uiBrush_->SetColor(kWhite);
    uiRT_->DrawRectangle(D2D1::RectF(x - 4.0f, y - 4.0f, x + w + 4.0f, y + h + 4.0f), uiBrush_.Get(), 2.0f);
}

void HudAndUI::drawLockIcon(float cx, float cy, D2D1_COLOR_F col, bool open) {
    uiBrush_->SetColor(col);
    uiRT_->FillRectangle(D2D1::RectF(cx - 4.0f, cy - 0.5f, cx + 4.0f, cy + 5.5f), uiBrush_.Get());
    float sx = open ? (cx + 2.5f) : cx;
    uiRT_->DrawEllipse(D2D1::Ellipse({sx, cy - 2.0f}, 2.6f, 3.0f), uiBrush_.Get(), 1.4f);
}

void HudAndUI::drawMedalIcon(float cx, float cy, float size, Medal m) {
    float r = size * 0.5f;
    uiBrush_->SetColor(m == Medal::None ? withAlpha(kCream, 0.12f) : medalColor(m));
    uiRT_->FillEllipse(D2D1::Ellipse({cx, cy}, r, r), uiBrush_.Get());

    ComPtr<ID2D1PathGeometry> geo;
    if (SUCCEEDED(d2dFactory_->CreatePathGeometry(geo.GetAddressOf()))) {
        ComPtr<ID2D1GeometrySink> sink;
        if (SUCCEEDED(geo->Open(sink.GetAddressOf()))) {
            float outerR = r * 0.62f, innerR = r * 0.27f;
            for (int i = 0; i < 10; ++i) {
                float a = -kPi * 0.5f + static_cast<float>(i) * kPi / 5.0f;
                float rad = (i % 2 == 0) ? outerR : innerR;
                D2D1_POINT_2F pt{cx + std::cos(a) * rad, cy + std::sin(a) * rad};
                if (i == 0) sink->BeginFigure(pt, D2D1_FIGURE_BEGIN_FILLED);
                else sink->AddLine(pt);
            }
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            sink->Close();
            uiBrush_->SetColor(m == Medal::None ? withAlpha(kCream, 0.25f) : kInk);
            uiRT_->FillGeometry(geo.Get(), uiBrush_.Get());
        }
    }
}

void HudAndUI::drawTrophyIcon(float cx, float cy, Trophy t, D2D1_COLOR_F col) {
    uiBrush_->SetColor(col);
    switch (t) {
        case Trophy::Untouched:
            drawPolyline(uiRT_.Get(), uiBrush_.Get(), {
                {cx - 7, cy - 8}, {cx + 7, cy - 8}, {cx + 7, cy + 1}, {cx, cy + 9}, {cx - 7, cy + 1}, {cx - 7, cy - 8}
            }, col, 2.0f);
            break;
        case Trophy::Dancer:
            drawPolyline(uiRT_.Get(), uiBrush_.Get(), {
                {cx, cy - 8}, {cx + 8, cy}, {cx, cy + 8}, {cx - 8, cy}, {cx, cy - 8}
            }, col, 2.0f);
            break;
        case Trophy::Weasel:
            uiRT_->DrawEllipse(D2D1::Ellipse({cx, cy}, 7, 7), uiBrush_.Get(), 1.8f);
            drawPolyline(uiRT_.Get(), uiBrush_.Get(), {{cx - 10, cy}, {cx + 10, cy}}, col, 1.5f);
            drawPolyline(uiRT_.Get(), uiBrush_.Get(), {{cx, cy - 10}, {cx, cy + 10}}, col, 1.5f);
            break;
        case Trophy::Bullseye:
            uiRT_->DrawEllipse(D2D1::Ellipse({cx, cy}, 8, 8), uiBrush_.Get(), 1.8f);
            uiRT_->DrawEllipse(D2D1::Ellipse({cx, cy}, 4, 4), uiBrush_.Get(), 1.5f);
            uiRT_->FillEllipse(D2D1::Ellipse({cx, cy}, 1.5f, 1.5f), uiBrush_.Get());
            break;
        case Trophy::Quick:
            uiRT_->DrawEllipse(D2D1::Ellipse({cx, cy + 1}, 7, 7), uiBrush_.Get(), 1.8f);
            drawPolyline(uiRT_.Get(), uiBrush_.Get(), {{cx, cy + 1}, {cx + 4, cy - 3}}, col, 1.8f);
            drawPolyline(uiRT_.Get(), uiBrush_.Get(), {{cx - 3, cy - 8}, {cx + 3, cy - 8}}, col, 1.8f);
            break;
        case Trophy::LongHaul:
            uiRT_->DrawRectangle(D2D1::RectF(cx - 5, cy - 8, cx + 4, cy + 8), uiBrush_.Get(), 1.8f);
            drawPolyline(uiRT_.Get(), uiBrush_.Get(), {{cx + 4, cy - 4}, {cx + 8, cy - 1}, {cx + 8, cy + 6}}, col, 1.8f);
            break;
        case Trophy::Butter:
            drawPolyline(uiRT_.Get(), uiBrush_.Get(), {{cx - 9, cy + 7}, {cx + 9, cy + 7}}, col, 1.8f);
            drawPolyline(uiRT_.Get(), uiBrush_.Get(), {{cx - 7, cy - 4}, {cx + 6, cy + 2}, {cx + 2, cy - 4}}, col, 1.8f);
            break;
        case Trophy::Ace: {
            ComPtr<ID2D1PathGeometry> geo;
            if (SUCCEEDED(d2dFactory_->CreatePathGeometry(geo.GetAddressOf()))) {
                ComPtr<ID2D1GeometrySink> sink;
                if (SUCCEEDED(geo->Open(sink.GetAddressOf()))) {
                    float outerR = 8.5f, innerR = 3.8f;
                    for (int i = 0; i < 10; ++i) {
                        float a = -kPi * 0.5f + static_cast<float>(i) * kPi / 5.0f;
                        float rad = (i % 2 == 0) ? outerR : innerR;
                        D2D1_POINT_2F pt{cx + std::cos(a) * rad, cy + std::sin(a) * rad};
                        if (i == 0) sink->BeginFigure(pt, D2D1_FIGURE_BEGIN_FILLED);
                        else sink->AddLine(pt);
                    }
                    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                    sink->Close();
                    uiBrush_->SetColor(col);
                    uiRT_->FillGeometry(geo.Get(), uiBrush_.Get());
                }
            }
            break;
        }
    }
}

bool HudAndUI::drawButton(const std::string& label, float x, float y, float w, float h, bool primary,
                          bool disabled, std::function<void()> onClick, float fontSize,
                          bool selected, MenuItem item, MenuItem cursor, float opacity) {
    RectF sr{x * uiScale_, y * uiScale_, w * uiScale_, h * uiScale_};
    bool hover = !disabled && containsPt(mouseX_, mouseY_, sr.x, sr.y, sr.w, sr.h);
    bool focused = (item != MenuItem::None && item == cursor);
    bool lit = selected || (cursor == MenuItem::None ? primary : focused);

    D2D1_COLOR_F bg = selected ? kCream : (lit ? kAccent : withAlpha(kCream, 0.14f));
    if (hover) {
        if (lit) bg = kWhite;
        else bg = withAlpha(kCream, 0.25f);
    }
    bg.a *= opacity;
    if (disabled) bg.a *= 0.35f;

    uiBrush_->SetColor(bg);
    uiRT_->FillRectangle(D2D1::RectF(x, y, x + w, y + h), uiBrush_.Get());
    D2D1_COLOR_F fg = lit ? kInk : kCream;
    fg.a *= opacity;
    if (disabled) fg.a *= 0.35f;
    drawText(uiRT_.Get(), uiBrush_.Get(), label, x + w * 0.5f, y + h * 0.5f, fg, fontSize, 0.5f);
    drawFocusRing(x, y, w, h, focused);

    if (!disabled && onClick) {
        hits_.push_back({sr, std::move(onClick), false});
    }
    return hover;
}

void HudAndUI::drawToggle(const std::string& title, const std::string& desc, float x, float y, float w,
                          bool on, bool disabled, std::function<void()> onClick,
                          MenuItem item, MenuItem cursor) {
    float alpha = disabled ? 0.4f : 1.0f;
    drawText(uiRT_.Get(), uiBrush_.Get(), title, x, y + 10.0f, withAlpha(kCream, alpha), 13.0f);
    if (!desc.empty()) {
        drawText(uiRT_.Get(), uiBrush_.Get(), desc, x, y + 26.0f, withAlpha(kCream, 0.7f * alpha), 10.5f);
    }
    float sw = 44.0f, sh = 24.0f;
    float sx = x + w - sw, sy = y + 6.0f;
    D2D1_COLOR_F track = on ? D2D1_COLOR_F{0.58f, 0.58f, 0.58f, alpha} : D2D1_COLOR_F{1, 1, 1, 0.16f * alpha};
    uiBrush_->SetColor(track);
    uiRT_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(sx, sy, sx + sw, sy + sh), 12.0f, 12.0f), uiBrush_.Get());
    float kx = on ? (sx + sw - 12.0f) : (sx + 12.0f);
    uiBrush_->SetColor(withAlpha(kCream, alpha));
    uiRT_->FillEllipse(D2D1::Ellipse({kx, sy + 12.0f}, 9.5f, 9.5f), uiBrush_.Get());
    drawFocusRing(x, y, w, 36.0f, item != MenuItem::None && item == cursor);

    if (!disabled && onClick) {
        hits_.push_back({{x * uiScale_, y * uiScale_, w * uiScale_, 38.0f * uiScale_}, std::move(onClick), false});
    }
}

void HudAndUI::renderPanels(GameModel& model, bool isFullscreen, std::function<void()> toggleFullscreen) {
    hits_.clear();
    if (!uiRT_) return;
    if (model.screen == Screen::Playing && !model.settingsOpen && !model.trophiesOpen) return;

    float virtW = static_cast<float>(backW_) / uiScale_;
    float virtH = static_cast<float>(backH_) / uiScale_;

    uiRT_->BeginDraw();
    uiRT_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    uiRT_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    uiRT_->SetTransform(D2D1::Matrix3x2F::Scale(uiScale_, uiScale_));

    switch (model.screen) {
        case Screen::Playing:  break;
        case Screen::Title:    drawMissionTitle(model, virtW, virtH); break;
        case Screen::Menu:
            if (model.loading) drawLoading(virtW, virtH);
            else drawMenu(model, virtW, virtH);
            break;
        case Screen::Paused:   drawPaused(model, virtW, virtH); break;
        case Screen::Debrief:  drawDebrief(model, virtW, virtH); break;
        case Screen::KillCam:  drawKillCamPanel(model, virtW, virtH); break;
        case Screen::Initials: drawInitialsPanel(model, virtW, virtH); break;
        case Screen::Scores:   drawScorePanel(model, virtW, virtH); break;
        case Screen::Replay:   drawReplayPanel(model, virtW, virtH); break;
    }

    if (model.settingsOpen) {
        hits_.clear();
        drawSettings(model, virtW, virtH, isFullscreen, std::move(toggleFullscreen));
    } else if (model.trophiesOpen) {
        hits_.clear();
        drawTrophies(model, virtW, virtH);
    }

    uiRT_->EndDraw();
}

void HudAndUI::drawLoading(float w, float h) {
    uiBrush_->SetColor(kInk);
    uiRT_->FillRectangle(D2D1::RectF(0, 0, w, h), uiBrush_.Get());
    if (launchLogoBmp_) {
        auto sz = launchLogoBmp_->GetSize();
        float s = std::min(160.0f / sz.width, 160.0f / sz.height);
        float dw = sz.width * s, dh = sz.height * s;
        uiRT_->DrawBitmap(launchLogoBmp_.Get(), D2D1::RectF((w - dw) * 0.5f, (h - dh) * 0.5f, (w + dw) * 0.5f, (h + dh) * 0.5f));
    }
    drawText(uiRT_.Get(), uiBrush_.Get(), "LOADING", w * 0.5f, h * 0.5f + 98.0f, withAlpha(kCream, 0.8f), 12.0f, 0.5f);
}

void HudAndUI::drawMenu(GameModel& model, float w, float h) {
    MenuItem cur = model.cursor();
    constexpr float sideW = 272.0f;
    uiBrush_->SetColor(withAlpha(kInk, 0.88f));
    uiRT_->FillRectangle(D2D1::RectF(0, 0, sideW, h), uiBrush_.Get());

    float x = 22.0f;
    float totalH = 382.0f;
    float y = std::max(18.0f, (h - totalH) * 0.5f);

    if (logoBmp_) {
        uiRT_->DrawBitmap(logoBmp_.Get(), D2D1::RectF(x, y, x + 62.0f, y + 62.0f));
    }
    drawText(uiRT_.Get(), uiBrush_.Get(), "DANCE", x + 76.0f, y + 18.0f, kCream, 34.0f, 0.0f, false, true);
    drawText(uiRT_.Get(), uiBrush_.Get(), "WITH SAMS", x + 76.0f, y + 48.0f, kAccent, 22.0f, 0.0f, false, true);
    y += 74.0f;

    // Mission selector
    drawButton("<", x, y, 44, 44, false, model.sortie <= 1, [&]() { model.select(model.sortie - 1); });
    char buf[64];
    std::snprintf(buf, sizeof(buf), "MISSION %d/%d", model.sortie, Game::finalSortie());
    drawText(uiRT_.Get(), uiBrush_.Get(), buf, x + 44 + 70, y + 22, kCream, 15.0f, 0.5f);
    drawButton(">", x + 184, y, 44, 44, false, model.sortie >= model.unlocked, [&]() { model.select(model.sortie + 1); });
    drawFocusRing(x, y, 228.0f, 44.0f, cur == MenuItem::Mission);
    y += 54.0f;

    // Stage name + medal
    const auto& s = model.game->stage;
    float tx = x;
    if (model.medal(model.sortie) != Medal::None) {
        drawMedalIcon(x + 13.0f, y + 16.0f, 26.0f, model.medal(model.sortie));
        tx += 36.0f;
    }
    drawText(uiRT_.Get(), uiBrush_.Get(), s.name, tx, y + 10.0f, kCream, 17.0f, 0.0f, false, true);
    std::string sub = std::string(mapKindName(s.map)) + " / " + skyName(s.sky);
    drawText(uiRT_.Get(), uiBrush_.Get(), sub, tx, y + 28.0f, kAccent, 11.0f);
    y += 44.0f;

    // Difficulty buttons
    const Difficulty diffs[4] = {Difficulty::Easy, Difficulty::Medium, Difficulty::Hard, Difficulty::TopGun};
    for (int i = 0; i < 4; ++i) {
        Difficulty d = diffs[i];
        bool on = (model.difficulty == d);
        drawButton(difficultyName(d), x + static_cast<float>(i) * 58.0f, y, 54.0f, 40.0f, false, false,
                   [&model, d]() { model.setDifficulty(d); }, 10.0f, on);
    }
    drawFocusRing(x, y, 228.0f, 40.0f, cur == MenuItem::Level);
    y += 50.0f;

    bool jetLocked = model.locked(model.airframe);
    drawButton(jetLocked ? "GHOST LOCKED" : "FLY", x, y, 228.0f, 44.0f, true, false,
               [&]() { model.fly(); }, 15.0f, false, MenuItem::Fly, cur, jetLocked ? 0.45f : 1.0f);
    y += 52.0f;

    auto lbl = controlLabels(model.style);
    drawText(uiRT_.Get(), uiBrush_.Get(), std::string(lbl.move) + ": MOVE   " + lbl.go + ": SELECT",
             x, y + 6.0f, withAlpha(kCream, 0.7f), 10.0f);
    y += 20.0f;

    drawButton("SETTINGS", x, y, 110.0f, 44.0f, false, false, [&]() { model.settingsOpen = true; },
               15.0f, false, MenuItem::Settings, cur);
    drawButton("TROPHIES", x + 118.0f, y, 110.0f, 44.0f, false, false, [&]() { model.trophiesOpen = true; },
               15.0f, false, MenuItem::Trophies, cur);
    y += 54.0f;

    int tl = model.game->targetsLeft();
    std::snprintf(buf, sizeof(buf), "%d SAM SITES  %d TARGET%s  BEST %d",
                  static_cast<int>(model.game->sams.size()), tl, tl == 1 ? "" : "S", model.best);
    drawText(uiRT_.Get(), uiBrush_.Get(), buf, x, y + 8.0f, withAlpha(kCream, 0.8f), 10.0f);

    // Right column: SurvivalPanel (top) and Hangar (bottom)
    drawSurvivalPanel(model, w - 14.0f, 14.0f);
    drawHangar(model, w - 14.0f, h - 14.0f);
}

void HudAndUI::drawSurvivalPanel(GameModel& model, float rx, float ry) {
    MenuItem cur = model.cursor();
    bool hasBest = !model.board.entries.empty();
    float pw = 284.0f;
    float ph = hasBest ? 122.0f : 104.0f;
    float px = rx - pw, py = ry;

    uiBrush_->SetColor(withAlpha(kInk, 0.88f));
    uiRT_->FillRectangle(D2D1::RectF(px, py, px + pw, py + ph), uiBrush_.Get());

    float x = px + 12.0f, y = py + 18.0f;
    drawText(uiRT_.Get(), uiBrush_.Get(), "SURVIVAL", x, y, kCream, 20.0f, 0.0f, false, true);
    drawText(uiRT_.Get(), uiBrush_.Get(), "No bombs, no chaff. Just SAMs and guns.", x, y + 20.0f, kAccent, 10.0f);

    bool jetLocked = model.locked(model.airframe);
    drawButton("START", x, y + 32.0f, 128.0f, 44.0f, true, false, [&]() { model.startSurvival(); },
               15.0f, false, MenuItem::Survival, cur, jetLocked ? 0.45f : 1.0f);
    drawButton("SCORES", x + 132.0f, y + 32.0f, 128.0f, 44.0f, false, false, [&]() { model.screen = Screen::Scores; },
               15.0f, false, MenuItem::Scores, cur);

    if (hasBest) {
        const auto& e = model.board.entries[0];
        drawText(uiRT_.Get(), uiBrush_.Get(), "BEST  " + e.name + "  " + std::to_string(e.score),
                 x, y + 88.0f, medalColor(Medal::Gold), 11.0f);
    }
}

void HudAndUI::drawHangar(GameModel& model, float rx, float by) {
    MenuItem cur = model.cursor();
    Airframe k = model.airframe;
    bool shut = model.locked(k);
    bool stealth = (k == Airframe::Ghost);

    float pw = 284.0f, ph = 148.0f;
    float px = rx - pw, py = by - ph;

    uiBrush_->SetColor(withAlpha(kInk, 0.88f));
    uiRT_->FillRectangle(D2D1::RectF(px, py, px + pw, py + ph), uiBrush_.Get());

    float x = px + 12.0f, y = py + 12.0f;
    const Airframe jets[2] = {Airframe::Striker, Airframe::Ghost};
    for (int i = 0; i < 2; ++i) {
        Airframe a = jets[i];
        bool on = (k == a);
        bool isLocked = model.locked(a);
        float bx = x + static_cast<float>(i) * 132.0f;
        drawButton(isLocked ? ("  " + std::string(airframeName(a))) : std::string(airframeName(a)),
                   bx, y, 128.0f, 40.0f, false, false, [&model, a]() { model.setAirframe(a); }, 12.0f, on);
        if (isLocked) {
            drawLockIcon(bx + 36.0f, y + 20.0f, on ? kInk : kCream, false);
        }
    }
    drawFocusRing(x, y, 260.0f, 40.0f, cur == MenuItem::Jet);

    y += 50.0f;
    auto drawBar = [&](const char* name, float v, float rowY) {
        drawText(uiRT_.Get(), uiBrush_.Get(), name, x, rowY + 3.0f, withAlpha(kCream, 0.8f), 10.0f);
        uiBrush_->SetColor(withAlpha(kCream, 0.16f));
        uiRT_->FillRectangle(D2D1::RectF(x + 56.0f, rowY, x + 56.0f + 66.0f, rowY + 6.0f), uiBrush_.Get());
        uiBrush_->SetColor(kAccent);
        uiRT_->FillRectangle(D2D1::RectF(x + 56.0f, rowY, x + 56.0f + 66.0f * v, rowY + 6.0f), uiBrush_.Get());
    };
    drawBar("ARMOUR",  stealth ? 0.60f : 0.85f, y);
    drawBar("TURN",    stealth ? 1.00f : 0.79f, y + 14.0f);
    drawBar("SPEED",   stealth ? 1.00f : 0.93f, y + 28.0f);
    drawBar("STEALTH", stealth ? 1.00f : 0.05f, y + 42.0f);

    int bombs = std::max(model.game->stage.targets, airframeBombs(k, model.difficulty));
    int chaff = airframeChaff(k, model.difficulty);
    drawText(uiRT_.Get(), uiBrush_.Get(), "BOMBS " + std::to_string(bombs), x + 140.0f, y + 4.0f, kCream, 11.0f);
    drawText(uiRT_.Get(), uiBrush_.Get(), "CHAFF " + std::to_string(chaff), x + 140.0f, y + 20.0f, kCream, 11.0f);

    std::string blurb = shut
        ? ("CLASSIFIED - BEAT MISSION " + std::to_string(Game::finalSortie()) + " TO FLY IT")
        : std::string(airframeBlurb(k));
    drawText(uiRT_.Get(), uiBrush_.Get(), blurb, x, y + 66.0f, shut ? kCream : kAccent, 9.5f);
}

void HudAndUI::drawMissionTitle(GameModel& model, float w, float h) {
    float t = model.titleTime;
    float lineProg = clampf(t / 0.45f, 0.0f, 1.0f);
    lineProg = 1.0f - (1.0f - lineProg) * (1.0f - lineProg);
    float wordProg = clampf((t - 0.3f) / 0.4f, 0.0f, 1.0f);
    wordProg = 1.0f - (1.0f - wordProg) * (1.0f - wordProg);
    float fadeOut = 1.0f - clampf((t - (GameModel::kTitleLength - 0.45f)) / 0.4f, 0.0f, 1.0f);

    uiBrush_->SetColor({0.02f, 0.04f, 0.07f, fadeOut});
    uiRT_->FillRectangle(D2D1::RectF(0, 0, w, h), uiBrush_.Get());

    float boxW = std::min(560.0f, w - 80.0f);
    float x0 = (w - boxW) * 0.5f;
    float cy = h * 0.5f;
    float slide = (1.0f - wordProg) * 90.0f;

    char numBuf[32];
    if (model.game->survival) std::snprintf(numBuf, sizeof(numBuf), "NO WAY OUT");
    else std::snprintf(numBuf, sizeof(numBuf), "MISSION %02d", model.sortie);
    drawText(uiRT_.Get(), uiBrush_.Get(), numBuf, x0 - slide, cy - 34.0f, withAlpha(kAccent, wordProg * fadeOut), 18.0f, 0.0f, false, false, false, 6.0f);

    uiBrush_->SetColor(withAlpha(kCream, fadeOut));
    uiRT_->FillRectangle(D2D1::RectF(x0, cy - 14.0f, x0 + boxW * lineProg, cy - 12.0f), uiBrush_.Get());

    const auto& s = model.game->stage;
    drawText(uiRT_.Get(), uiBrush_.Get(), s.name, x0 + slide, cy + 22.0f, withAlpha(kCream, wordProg * fadeOut), 54.0f, 0.0f, false, true, true);

    int tl = model.game->targetsLeft();
    std::string middle = model.game->survival
        ? std::string("NO BOMBS   NO CHAFF")
        : (std::to_string(tl) + " TARGET" + (tl == 1 ? "" : "S"));
    std::string sub = std::string(mapKindName(s.map)) + " / " + skyName(s.sky)
                    + "   " + middle
                    + "   " + difficultyName(model.game->difficulty)
                    + "   " + airframeName(model.game->jet.kind);
    drawText(uiRT_.Get(), uiBrush_.Get(), sub, x0, cy + 62.0f, withAlpha(kCream, 0.75f * wordProg * fadeOut), 12.0f);

    hits_.push_back({{0, 0, static_cast<float>(backW_), static_cast<float>(backH_)}, [&]() { model.skipTitle(); }, false});
}

void HudAndUI::drawPaused(GameModel& model, float w, float h) {
    MenuItem cur = model.cursor();
    float cw = 272.0f, ch = 286.0f;
    float x = (w - cw) * 0.5f, y = (h - ch) * 0.5f;
    uiBrush_->SetColor(withAlpha(kInk, 0.92f));
    uiRT_->FillRectangle(D2D1::RectF(x, y, x + cw, y + ch), uiBrush_.Get());

    drawText(uiRT_.Get(), uiBrush_.Get(), "PAUSED", w * 0.5f, y + 32.0f, kCream, 26.0f, 0.5f, false, true);
    float bx = x + 22.0f, by = y + 62.0f;
    drawButton("RESUME", bx, by, 228, 44, true, false, [&]() { model.resume(); }, 15.0f, false, MenuItem::Resume, cur); by += 52;
    drawButton("RESTART", bx, by, 228, 44, false, false, [&]() { model.start(); }, 15.0f, false, MenuItem::Restart, cur); by += 52;
    drawButton("SETTINGS", bx, by, 228, 44, false, false, [&]() { model.settingsOpen = true; }, 15.0f, false, MenuItem::Settings, cur); by += 52;
    drawButton("QUIT TO TITLE", bx, by, 228, 44, false, false, [&]() { model.toMenu(); }, 15.0f, false, MenuItem::Quit, cur); by += 52;
    auto lbl = controlLabels(model.style);
    drawText(uiRT_.Get(), uiBrush_.Get(), std::string(lbl.move) + ": MOVE   " + lbl.go + ": SELECT",
             w * 0.5f, by + 6.0f, withAlpha(kCream, 0.7f), 10.0f, 0.5f);
}

void HudAndUI::drawDebrief(GameModel& model, float w, float h) {
    MenuItem cur = model.cursor();
    const Game& g = *model.game;
    bool won = g.outcome == Outcome::Success;
    const char* title = "LEFT THE AREA";
    if (g.outcome == Outcome::Success) title = model.campaignDone() ? "CAMPAIGN WON" : "MISSION COMPLETE";
    else if (g.outcome == Outcome::ShotDown) title = "SHOT DOWN";
    else if (g.outcome == Outcome::Crashed) title = "CRASHED";
    else if (g.outcome == Outcome::Escaped) title = "TARGET GOT THROUGH";

    float extraH = (static_cast<float>(model.newTrophies.size()) + (model.newJet ? 1.0f : 0.0f)) * 20.0f;
    float cw = 540.0f, ch = 295.0f + extraH;
    float x = (w - cw) * 0.5f, y = (h - ch) * 0.5f;
    uiBrush_->SetColor(withAlpha(kInk, 0.92f));
    uiRT_->FillRectangle(D2D1::RectF(x, y, x + cw, y + ch), uiBrush_.Get());

    drawText(uiRT_.Get(), uiBrush_.Get(), title, w * 0.5f, y + 32.0f, kCream, 26.0f, 0.5f, false, true);

    float lx = x + 24.0f, ly = y + 66.0f;
    drawMedalIcon(lx + 20.0f, ly + 20.0f, 40.0f, g.medal());
    drawText(uiRT_.Get(), uiBrush_.Get(), medalName(g.medal()), lx + 50.0f, ly + 11.0f, medalColor(g.medal()), 18.0f, 0.0f, false, true);
    char buf[64];
    if (won) std::snprintf(buf, sizeof(buf), "RATING %d/100  %s", g.rating(), difficultyName(g.difficulty));
    else std::snprintf(buf, sizeof(buf), "WIN TO EARN A MEDAL");
    drawText(uiRT_.Get(), uiBrush_.Get(), buf, lx + 50.0f, ly + 31.0f, withAlpha(kCream, 0.8f), 11.0f);
    ly += 54.0f;

    auto row = [&](const char* a, const std::string& b) {
        drawText(uiRT_.Get(), uiBrush_.Get(), a, lx, ly, kCream, 13.0f);
        drawText(uiRT_.Get(), uiBrush_.Get(), b, lx + 236.0f, ly, kAccent, 13.0f, 1.0f);
        ly += 22.0f;
    };
    row("TARGETS LEFT", std::to_string(g.targetsLeft()));
    row("MISSILES DEFEATED", std::to_string(g.evaded));
    row("SAMS / GUNS KILLED", std::to_string(g.samsKilled) + " / " + std::to_string(g.gunsKilled));
    row("DAMAGE TAKEN", std::to_string(static_cast<int>(g.damageTaken)) + "%");
    row("TIME / PAR", formatClock(g.time) + " / " + formatClock(g.parTime()));
    row("SCORE", std::to_string(g.score()));

    if (model.newJet) {
        drawLockIcon(lx + 8.0f, ly + 4.0f, medalColor(Medal::Gold), true);
        drawText(uiRT_.Get(), uiBrush_.Get(), "NEW JET: GHOST", lx + 24.0f, ly + 4.0f, medalColor(Medal::Gold), 12.0f);
        ly += 20.0f;
    }
    for (Trophy t : model.newTrophies) {
        drawTrophyIcon(lx + 8.0f, ly + 4.0f, t, medalColor(Medal::Gold));
        drawText(uiRT_.Get(), uiBrush_.Get(), trophyTitle(t), lx + 24.0f, ly + 4.0f, medalColor(Medal::Gold), 12.0f);
        ly += 20.0f;
    }

    float rx = lx + 264.0f, ry = y + 66.0f;
    if (model.canContinue()) {
        drawButton("NEXT MISSION", rx, ry, 228, 44, true, false, [&]() { model.nextSortie(); }, 15.0f, false, MenuItem::Next, cur); ry += 52;
    }
    drawButton(won ? "FLY AGAIN" : "TRY AGAIN", rx, ry, 228, 44, !won || model.campaignDone(), false,
               [&]() { model.start(); }, 15.0f, false, MenuItem::Again, cur); ry += 52;
    drawButton("REPLAY", rx, ry, 228, 44, false, false, [&]() { model.openReplay(); }, 15.0f, false, MenuItem::Replay, cur); ry += 52;
    drawButton("TITLE SCREEN", rx, ry, 228, 44, false, false, [&]() { model.toMenu(); }, 15.0f, false, MenuItem::Quit, cur); ry += 52;
    auto lbl = controlLabels(model.style);
    drawText(uiRT_.Get(), uiBrush_.Get(), std::string(lbl.go) + ": SELECT  " + lbl.map + ": REPLAY  " + lbl.back + ": TITLE",
             rx + 114.0f, ry + 6.0f, withAlpha(kCream, 0.7f), 9.5f, 0.5f);
}

void HudAndUI::drawKillCamPanel(GameModel& model, float w, float h) {
    constexpr float barH = 38.0f;
    uiBrush_->SetColor({0, 0, 0, 1});
    uiRT_->FillRectangle(D2D1::RectF(0, 0, w, barH), uiBrush_.Get());
    uiRT_->FillRectangle(D2D1::RectF(0, h - barH, w, h), uiBrush_.Get());
    drawText(uiRT_.Get(), uiBrush_.Get(), "SHOT DOWN", 18.0f, barH * 0.5f, kCream, 17.0f, 0.0f, false, true);
    auto lbl = controlLabels(model.style);
    drawText(uiRT_.Get(), uiBrush_.Get(), std::string(lbl.go) + ": SKIP", w - 18.0f, h - barH * 0.5f, withAlpha(kCream, 0.8f), 11.0f, 1.0f);
    hits_.push_back({{0, 0, static_cast<float>(backW_), static_cast<float>(backH_)}, [&]() { model.endKillCam(); }, false});
}

void HudAndUI::drawInitialsPanel(GameModel& model, float w, float h) {
    float cw = 300.0f, ch = 310.0f;
    float x = (w - cw) * 0.5f, y = (h - ch) * 0.5f;
    uiBrush_->SetColor(withAlpha(kInk, 0.94f));
    uiRT_->FillRectangle(D2D1::RectF(x, y, x + cw, y + ch), uiBrush_.Get());

    drawText(uiRT_.Get(), uiBrush_.Get(), "NEW HIGH SCORE", w * 0.5f, y + 28.0f, medalColor(Medal::Gold), 22.0f, 0.5f, false, true);
    drawText(uiRT_.Get(), uiBrush_.Get(), std::to_string(model.game->score()), w * 0.5f, y + 56.0f, kCream, 20.0f, 0.5f);

    std::string txt = model.initials.text();
    float slotW = 64.0f, gap = 14.0f;
    float sx0 = w * 0.5f - (3.0f * slotW + 2.0f * gap) * 0.5f;
    float sy = y + 76.0f;
    for (int i = 0; i < 3; ++i) {
        float sx = sx0 + static_cast<float>(i) * (slotW + gap);
        bool on = (model.initials.slot == i);
        drawButton("^", sx, sy, slotW, 30.0f, false, false, [&model, i]() { model.initials.turn(i, 1); }, 16.0f);
        std::string chStr(1, i < static_cast<int>(txt.size()) ? txt[i] : 'A');
        drawButton(chStr, sx, sy + 34.0f, slotW, 64.0f, false, false, [&model, i]() { model.initials.slot = i; }, 44.0f, on);
        drawButton("v", sx, sy + 102.0f, slotW, 30.0f, false, false, [&model, i]() { model.initials.turn(i, -1); }, 14.0f);
    }

    drawButton("DONE", w * 0.5f - 110.0f, y + 226.0f, 220.0f, 44.0f, true, false, [&]() { model.saveRun(); },
               15.0f, false, MenuItem::Done, model.cursor());
    auto lbl = controlLabels(model.style);
    std::string note = (model.style == ControlStyle::Keyboard)
        ? "TYPE YOUR INITIALS   RETURN: DONE"
        : ("UP / DOWN: LETTER   " + std::string(lbl.go) + ": NEXT");
    drawText(uiRT_.Get(), uiBrush_.Get(), note, w * 0.5f, y + 286.0f, withAlpha(kCream, 0.7f), 10.0f, 0.5f);
}

void HudAndUI::drawScorePanel(GameModel& model, float w, float h) {
    MenuItem cur = model.cursor();
    const Game& g = *model.game;
    bool after = g.survival;

    float cw = 620.0f, ch = 304.0f;
    float x = (w - cw) * 0.5f, y = (h - ch) * 0.5f;
    uiBrush_->SetColor(withAlpha(kInk, 0.94f));
    uiRT_->FillRectangle(D2D1::RectF(x, y, x + cw, y + ch), uiBrush_.Get());

    float lx = x + 18.0f, ly = y + 26.0f;
    drawText(uiRT_.Get(), uiBrush_.Get(), "SURVIVAL SCORES", lx, ly, kCream, 20.0f, 0.0f, false, true);
    ly += 24.0f;

    auto drawRow = [&](const std::string& n, const std::string& name, const std::string& score,
                       const std::string& tm, const std::string& dodged, const std::string& jet,
                       const std::string& lvl, D2D1_COLOR_F col) {
        drawText(uiRT_.Get(), uiBrush_.Get(), n,      lx + 0.0f,   ly, col, 11.0f, 0.0f);
        drawText(uiRT_.Get(), uiBrush_.Get(), name,   lx + 24.0f,  ly, col, 11.0f, 0.0f);
        drawText(uiRT_.Get(), uiBrush_.Get(), score,  lx + 136.0f, ly, col, 11.0f, 1.0f);
        drawText(uiRT_.Get(), uiBrush_.Get(), tm,     lx + 192.0f, ly, col, 11.0f, 1.0f);
        drawText(uiRT_.Get(), uiBrush_.Get(), dodged, lx + 254.0f, ly, col, 11.0f, 1.0f);
        drawText(uiRT_.Get(), uiBrush_.Get(), jet,    lx + 326.0f, ly, col, 11.0f, 1.0f);
        drawText(uiRT_.Get(), uiBrush_.Get(), lvl,    lx + 392.0f, ly, col, 11.0f, 1.0f);
        ly += 22.0f;
    };

    drawRow("", "NAME", "SCORE", "TIME", "DODGED", "JET", "LEVEL", withAlpha(kCream, 0.6f));
    for (int i = 0; i < ScoreBoard::kSize; ++i) {
        const ScoreBoard::Entry* e = (i < static_cast<int>(model.board.entries.size())) ? &model.board.entries[i] : nullptr;
        bool mine = after && model.place && (*model.place == i);
        D2D1_COLOR_F col = mine ? medalColor(Medal::Gold) : (e ? kCream : withAlpha(kCream, 0.35f));
        std::string jetName = "-", lvlName = "-";
        if (e) {
            if (e->jet >= 0 && e->jet <= 1) jetName = airframeName(static_cast<Airframe>(e->jet));
            if (e->level >= 0 && e->level <= 3) lvlName = difficultyName(static_cast<Difficulty>(e->level));
        }
        drawRow(std::to_string(i + 1),
                e ? e->name : "---",
                e ? std::to_string(e->score) : "-",
                e ? formatClock(static_cast<float>(e->seconds)) : "-",
                e ? std::to_string(e->dodged) : "-",
                jetName, lvlName, col);
    }

    float rx = x + cw - 188.0f, ry = y + 24.0f;
    if (after) {
        const char* outTitle = g.outcome == Outcome::ShotDown ? "SHOT DOWN"
                             : (g.outcome == Outcome::Crashed ? "CRASHED" : "LEFT THE AREA");
        drawText(uiRT_.Get(), uiBrush_.Get(), outTitle, rx, ry, kCream, 18.0f, 0.0f, false, true);
        drawText(uiRT_.Get(), uiBrush_.Get(), "SCORE " + std::to_string(g.score()), rx, ry + 24.0f, kAccent, 14.0f);
        drawText(uiRT_.Get(), uiBrush_.Get(), "TIME " + formatClock(g.survived()) + "   WAVE " + std::to_string(g.wave),
                 rx, ry + 44.0f, withAlpha(kCream, 0.8f), 11.0f);
        drawText(uiRT_.Get(), uiBrush_.Get(), "MISSILES DODGED " + std::to_string(g.evaded),
                 rx, ry + 62.0f, withAlpha(kCream, 0.8f), 11.0f);
        ry += 84.0f;
        drawButton("TRY AGAIN", rx, ry, 170.0f, 44.0f, true, false, [&]() { model.start(); }, 15.0f, false, MenuItem::Again, cur); ry += 52.0f;
        drawButton("REPLAY", rx, ry, 170.0f, 44.0f, false, false, [&]() { model.openReplay(); }, 15.0f, false, MenuItem::Replay, cur); ry += 52.0f;
        drawButton("MAIN MENU", rx, ry, 170.0f, 44.0f, false, false, [&]() { model.toMenu(); }, 15.0f, false, MenuItem::Quit, cur);
    } else {
        bool jetLocked = model.locked(model.airframe);
        drawButton("START", rx, ry, 170.0f, 44.0f, true, false, [&]() { model.startSurvival(); },
                   15.0f, false, MenuItem::Survival, cur, jetLocked ? 0.45f : 1.0f); ry += 52.0f;
        drawButton("BACK", rx, ry, 170.0f, 44.0f, false, false, [&]() { model.screen = Screen::Menu; },
                   15.0f, false, MenuItem::Quit, cur);
    }
}

void HudAndUI::drawSettings(GameModel& model, float w, float h, bool isFullscreen, std::function<void()> toggleFullscreen) {
    MenuItem cur = model.cursor();
    uiBrush_->SetColor({0, 0, 0, 0.5f});
    uiRT_->FillRectangle(D2D1::RectF(0, 0, w, h), uiBrush_.Get());

    float cw = 622.0f, ch = 294.0f;
    float x = (w - cw) * 0.5f, y = (h - ch) * 0.5f;
    uiBrush_->SetColor(kInk);
    uiRT_->FillRectangle(D2D1::RectF(x, y, x + cw, y + ch), uiBrush_.Get());

    drawText(uiRT_.Get(), uiBrush_.Get(), "SETTINGS", x + 18.0f, y + 24.0f, kCream, 20.0f, 0.0f, false, true);

    float lx = x + 18.0f, rx = lx + 306.0f, ty = y + 52.0f;
    drawToggle("First-person view", "HUD and pitch ladder only.", lx, ty, 280.0f, model.firstPerson, false, [&]() {
        model.firstPerson = !model.firstPerson; model.saveSettings();
    }, MenuItem::FirstPerson, cur);
    drawToggle("Sharper graphics", "Full resolution, no PS1 look.", lx, ty + 46.0f, 280.0f, model.sharp, false, [&]() {
        model.sharp = !model.sharp; model.saveSettings();
    }, MenuItem::Sharp, cur);
    drawToggle("Invert pitch", "Stick forward or W to climb.", lx, ty + 92.0f, 280.0f, model.invert, false, [&]() {
        model.invert = !model.invert; model.saveSettings();
    }, MenuItem::Invert, cur);
    drawToggle("Fullscreen", "Borderless fullscreen (or F11).", lx, ty + 138.0f, 280.0f, isFullscreen, false,
               std::move(toggleFullscreen), MenuItem::Fullscreen, cur);

    drawToggle("PS1 dithering", "15-bit colour, 4x4 dot pattern.", rx, ty, 280.0f, model.dither, model.sharp, [&]() {
        model.dither = !model.dither; model.saveSettings();
    }, MenuItem::Dither, cur);
    drawToggle("Vertex wobble", "PS1-style jittery edges.", rx, ty + 46.0f, 280.0f, model.wobble, model.sharp, [&]() {
        model.wobble = !model.wobble; model.saveSettings();
    }, MenuItem::Wobble, cur);
    drawToggle("Sound", "Engine, missiles and explosions.", rx, ty + 92.0f, 280.0f, model.sound, false, [&]() {
        model.setSound(!model.sound);
    }, MenuItem::Sound, cur);

    drawButton("DONE", x + 18.0f, y + ch - 56.0f, 586.0f, 44.0f, true, false,
               [&]() { model.settingsOpen = false; }, 15.0f, false, MenuItem::Done, cur);
}

void HudAndUI::drawTrophies(GameModel& model, float w, float h) {
    MenuItem cur = model.cursor();
    uiBrush_->SetColor({0, 0, 0, 0.5f});
    uiRT_->FillRectangle(D2D1::RectF(0, 0, w, h), uiBrush_.Get());

    float cw = 636.0f, ch = 310.0f;
    float x = (w - cw) * 0.5f, y = (h - ch) * 0.5f;
    uiBrush_->SetColor(kInk);
    uiRT_->FillRectangle(D2D1::RectF(x, y, x + cw, y + ch), uiBrush_.Get());

    drawText(uiRT_.Get(), uiBrush_.Get(), "TROPHIES", x + 18.0f, y + 32.0f, kCream, 20.0f, 0.0f, false, true);
    drawButton("DONE", x + cw - 108.0f, y + 12.0f, 90.0f, 40.0f, true, false,
               [&]() { model.trophiesOpen = false; }, 15.0f, false, MenuItem::Done, cur);

    float my = y + 82.0f;
    for (int n = 1; n <= Game::finalSortie(); ++n) {
        float cx = x + 36.0f + static_cast<float>(n - 1) * 46.0f;
        drawMedalIcon(cx, my, 32.0f, model.medal(n));
        drawText(uiRT_.Get(), uiBrush_.Get(), std::to_string(n), cx, my + 26.0f, withAlpha(kCream, 0.8f), 11.0f, 0.5f);
    }

    float gy = y + 136.0f;
    for (size_t i = 0; i < kAllTrophies.size(); ++i) {
        Trophy t = kAllTrophies[i];
        bool got = model.trophies.count(trophyRawValue(t)) > 0;
        float gx = x + 22.0f + static_cast<float>(i % 2) * 300.0f;
        float gyi = gy + static_cast<float>(i / 2) * 40.0f;
        drawTrophyIcon(gx + 12.0f, gyi + 12.0f, t, got ? medalColor(Medal::Gold) : withAlpha(kCream, 0.3f));
        drawText(uiRT_.Get(), uiBrush_.Get(), trophyTitle(t), gx + 34.0f, gyi + 6.0f, got ? medalColor(Medal::Gold) : withAlpha(kCream, 0.75f), 13.0f);
        drawText(uiRT_.Get(), uiBrush_.Get(), trophyDetail(t), gx + 34.0f, gyi + 22.0f, withAlpha(kCream, 0.75f), 10.5f);
    }
}

void HudAndUI::drawReplayPanel(GameModel& model, float w, float h) {
    if (!model.replay) return;
    MenuItem cur = model.cursor();
    auto& r = *model.replay;
    const Game& g = *r.game;

    drawText(uiRT_.Get(), uiBrush_.Get(), "MISSION REPLAY", 16.0f, 24.0f, kCream, 20.0f, 0.0f, false, true);
    drawText(uiRT_.Get(), uiBrush_.Get(), g.stage.name, 16.0f, 44.0f, kAccent, 12.0f);

    drawButton(r.follow ? "WHOLE MAP" : "FOLLOW JET", w - 230.0f, 12.0f, 120.0f, 40.0f, false, false, [&]() {
        r.follow = !r.follow; r.zoom = 1.0f;
    }, 13.0f, false, MenuItem::Follow, cur);
    drawButton(g.survival ? "SCORES" : "RESULTS", w - 104.0f, 12.0f, 92.0f, 40.0f, false, false,
               [&]() { model.closeReplay(); }, 13.0f, false, MenuItem::Done, cur);

    // Top-left compact summary card
    int extraLines = (model.newJet ? 1 : 0) + static_cast<int>(model.newTrophies.size());
    float sumH = 44.0f + static_cast<float>(extraLines) * 16.0f;
    float sumW = 246.0f;
    float sx0 = 12.0f, sy0 = 60.0f;
    uiBrush_->SetColor(withAlpha(kInk, 0.75f));
    uiRT_->FillRectangle(D2D1::RectF(sx0, sy0, sx0 + sumW, sy0 + sumH), uiBrush_.Get());
    float tx = sx0 + 10.0f;
    if (!g.survival) {
        drawMedalIcon(sx0 + 24.0f, sy0 + 22.0f, 30.0f, g.medal());
        tx = sx0 + 48.0f;
    }
    std::string head = g.survival
        ? ("SURVIVED " + formatClock(g.survived()))
        : (g.outcome == Outcome::Success ? (model.campaignDone() ? "CAMPAIGN WON" : "MISSION COMPLETE") : "MISSION FAILED");
    drawText(uiRT_.Get(), uiBrush_.Get(), head, tx, sy0 + 14.0f, kCream, 12.0f);
    std::string sub = (g.outcome == Outcome::Success)
        ? (std::string(medalName(g.medal())) + "  " + std::to_string(g.rating()) + "/100  SCORE " + std::to_string(g.score()))
        : ("SCORE " + std::to_string(g.score()));
    drawText(uiRT_.Get(), uiBrush_.Get(), sub, tx, sy0 + 30.0f, kAccent, 11.0f);
    float ey = sy0 + 46.0f;
    if (model.newJet) {
        drawText(uiRT_.Get(), uiBrush_.Get(), "NEW JET: GHOST", tx, ey, medalColor(Medal::Gold), 11.0f);
        ey += 16.0f;
    }
    for (Trophy t : model.newTrophies) {
        drawText(uiRT_.Get(), uiBrush_.Get(), trophyTitle(t), tx, ey, medalColor(Medal::Gold), 11.0f);
        ey += 16.0f;
    }

    // Top-right action buttons
    float bx = w - 162.0f, by = 60.0f;
    if (model.canContinue()) {
        drawButton("NEXT MISSION", bx, by, 150.0f, 40.0f, true, false, [&]() { model.nextSortie(); },
                   13.0f, false, MenuItem::Next, cur);
        by += 48.0f;
    }
    drawButton(g.outcome == Outcome::Success ? "FLY AGAIN" : "TRY AGAIN", bx, by, 150.0f, 40.0f,
               !model.canContinue(), false, [&]() { model.start(); }, 13.0f, false, MenuItem::Again, cur);
    by += 48.0f;
    drawButton("MAIN MENU", bx, by, 150.0f, 40.0f, false, false, [&]() { model.toMenu(); },
               13.0f, false, MenuItem::Quit, cur);

    // Bottom playback bar
    float barY = h - 62.0f;
    uiBrush_->SetColor(withAlpha(kInk, 0.75f));
    uiRT_->FillRectangle(D2D1::RectF(0, barY, w, h), uiBrush_.Get());

    drawButton(r.playing ? "PAUSE" : "PLAY", 12.0f, barY + 9.0f, 80.0f, 44.0f, true, false,
               [&]() { r.toggle(); }, 13.0f, false, MenuItem::Play, cur);
    drawButton("x" + std::to_string(static_cast<int>(r.speed)), 104.0f, barY + 9.0f, 56.0f, 44.0f, false, false,
               [&]() { r.cycleSpeed(); }, 13.0f, false, MenuItem::Speed, cur);

    float sx = 176.0f, sw = std::max(80.0f, w - 310.0f), sy = barY + 31.0f;
    uiBrush_->SetColor(withAlpha(kCream, 0.25f));
    uiRT_->FillRectangle(D2D1::RectF(sx, sy - 2, sx + sw, sy + 2), uiBrush_.Get());
    float prog = clampf(r.time / r.length(), 0.0f, 1.0f);
    uiBrush_->SetColor(kAccent);
    uiRT_->FillRectangle(D2D1::RectF(sx, sy - 2, sx + sw * prog, sy + 2), uiBrush_.Get());
    uiBrush_->SetColor(kCream);
    uiRT_->FillEllipse(D2D1::Ellipse({sx + sw * prog, sy}, 7.0f, 7.0f), uiBrush_.Get());
    drawFocusRing(sx, barY + 14.0f, sw, 34.0f, cur == MenuItem::Scrub);

    replaySliderScreen_ = {sx * uiScale_, (barY + 8.0f) * uiScale_, sw * uiScale_, 46.0f * uiScale_};
    hits_.push_back({replaySliderScreen_, nullptr, true});

    std::string clk = formatClock(r.time) + " / " + formatClock(r.length());
    drawText(uiRT_.Get(), uiBrush_.Get(), clk, w - 16.0f, sy, kCream, 12.0f, 1.0f);
}

void HudAndUI::onMouseMove(float px, float py, bool leftDown, GameModel& model) {
    mouseX_ = px;
    mouseY_ = py;
    if (leftDown && model.screen == Screen::Replay && model.replay) {
        if (scrubbingReplay_) {
            float u = clampf((px - replaySliderScreen_.x) / std::max(1.0f, replaySliderScreen_.w), 0.0f, 1.0f);
            model.replay->time = u * model.replay->length();
            model.replay->playing = false;
        } else if (draggingReplay_) {
            model.replay->touched = true;
            model.replay->yaw -= (px - lastDragX_) * 0.006f;
            model.replay->pitch = clampf(model.replay->pitch + (py - lastDragY_) * 0.006f, 0.12f, 1.45f);
            lastDragX_ = px;
            lastDragY_ = py;
        }
    }
}

void HudAndUI::onMouseDown(float px, float py, GameModel& model, std::function<void()> toggleFullscreen) {
    (void)toggleFullscreen;
    mouseX_ = px;
    mouseY_ = py;

    for (auto it = hits_.rbegin(); it != hits_.rend(); ++it) {
        if (containsPt(px, py, it->rect.x, it->rect.y, it->rect.w, it->rect.h)) {
            if (it->isSlider && model.replay) {
                scrubbingReplay_ = true;
                float u = clampf((px - replaySliderScreen_.x) / std::max(1.0f, replaySliderScreen_.w), 0.0f, 1.0f);
                model.replay->time = u * model.replay->length();
                model.replay->playing = false;
                return;
            }
            if (it->action) {
                it->action();
                return;
            }
        }
    }

    if (model.screen == Screen::Replay && model.replay) {
        draggingReplay_ = true;
        lastDragX_ = px;
        lastDragY_ = py;
        return;
    }

    if (model.screen == Screen::Playing && !model.settingsOpen && !model.trophiesOpen) {
        if (containsPt(px, py, hudPauseScreen_.x - 8, hudPauseScreen_.y - 8, hudPauseScreen_.w + 16, hudPauseScreen_.h + 16)) {
            model.pause();
        } else if (containsPt(px, py, hudViewScreen_.x - 4, hudViewScreen_.y - 8, hudViewScreen_.w + 8, hudViewScreen_.h + 16)) {
            model.firstPerson = !model.firstPerson;
            model.saveSettings();
        } else if (std::hypot(px - hudRadarCenterScreen_.x, py - hudRadarCenterScreen_.y) < hudRadarRadiusScreen_) {
            cycleRange();
        }
    }
}

void HudAndUI::onMouseUp() {
    draggingReplay_ = false;
    scrubbingReplay_ = false;
}

void HudAndUI::onMouseWheel(float delta, GameModel& model) {
    if (model.screen == Screen::Replay && model.replay) {
        model.replay->touched = true;
        float factor = delta > 0.0f ? 1.15f : (1.0f / 1.15f);
        model.replay->zoom = clampf(model.replay->zoom * factor, 0.5f, 8.0f);
    }
}

} // namespace dws

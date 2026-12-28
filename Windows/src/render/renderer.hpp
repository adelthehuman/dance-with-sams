#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d11.h>
#include <dxgi1_3.h>
#include "com_ptr.hpp"
#include <vector>
#include <optional>
#include <string>
#include "../core/math.hpp"
#include "../core/game.hpp"
#include "meshes.hpp"

namespace dws {

struct Camera {
    V3 pos{};
    Quat rot = Quat::identity();
    float tanY = 0.5f;
    float aspect = 2.0f;

    std::optional<V2> ndc(const V3& d) const {
        V3 v = rot.inverse().act(d);
        if (v.z >= -0.01f * std::max(1.0f, length(v))) return std::nullopt;
        return V2{v.x / -v.z / (tanY * aspect), v.y / -v.z / tanY};
    }

    static Quat look(const V3& d) {
        V3 f = normalize(d);
        V3 r = normalize(cross(f, {0.0f, 1.0f, 0.0f}));
        V3 u = cross(r, f);
        return Quat::fromMat3(Mat3{r, u, -f});
    }
};

struct ReplayView {
    const FlightLog* log = nullptr;
    float t = 0.0f;
    float linger = 2.0f;
};

struct GpuMesh {
    ComPtr<ID3D11Buffer> buffer;
    UINT count = 0;
};

struct GpuChunk {
    GpuMesh ground;
    GpuMesh trees;
    GpuMesh city;
    V3 center;
    float radius = 0.0f;
};

class Renderer {
public:
    static constexpr int kLines = 240;
    static constexpr int kSharpLines = 1440;
    static constexpr int kMaxSprites = 12000;

    ~Renderer();

    bool init(HWND hwnd, int width, int height, std::string& errOut);
    void resize(int width, int height);
    void load(const Game& g);
    void waitForNextFrame();

    void beginBackbuffer();
    void drawScene(const Game& g, const Camera& cam, bool firstPerson, bool dither, bool wobble,
                   bool sharp, const ReplayView* replay = nullptr);
    void compositeHud(ID3D11ShaderResourceView* hudSrv, bool sharp);
    void present(bool vsync = true);

    ID3D11Device* device() const { return device_.Get(); }
    ID3D11DeviceContext* context() const { return ctx_.Get(); }
    IDXGISwapChain* swapChain() const { return swapChain_.Get(); }
    ID3D11Texture2D* backBuffer() const { return backBuffer_.Get(); }
    int backWidth() const { return backW_; }
    int backHeight() const { return backH_; }
    bool isFlipModel() const { return flipModel_; }

private:
    struct alignas(16) FrameCB {
        Mat4 vp;
        V4 light;
        V4 fog;
        V4 range;
        V4 camRight;
        V4 camUp;
        V4 camFwd;
        V4 zenith;
        V4 cam;
        V4 sky;
    };

    struct alignas(16) DrawCB {
        Mat4 m;
        V4 tint;
        V4 k;
    };

    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext> ctx_;
    ComPtr<IDXGISwapChain> swapChain_;
    ComPtr<ID3D11Texture2D> backBuffer_;
    ComPtr<ID3D11RenderTargetView> backRTV_;
    UINT swapFlags_ = 0;
    HANDLE frameWaitable_ = nullptr;
    bool flipModel_ = false;
    int backW_ = 1280, backH_ = 720;

    ComPtr<ID3D11VertexShader> worldVS_, screenVS_;
    ComPtr<ID3D11PixelShader> worldPS_, skyPS_, postPS_, hudPS_;
    ComPtr<ID3D11InputLayout> inputLayout_;
    ComPtr<ID3D11Buffer> frameCB_, drawCB_, spriteVB_;
    ComPtr<ID3D11SamplerState> pointSamp_, fineSamp_, cloudFineSamp_;
    ComPtr<ID3D11BlendState> blendOpaque_, blendAlpha_, blendAdd_, blendPremul_;
    ComPtr<ID3D11DepthStencilState> depthOn_, depthRead_, depthOff_;
    ComPtr<ID3D11RasterizerState> rastNormal_, rastDecal_, rastRoad_;

    ComPtr<ID3D11Texture2D> texArray_;
    ComPtr<ID3D11ShaderResourceView> texArraySRV_;

    ComPtr<ID3D11Texture2D> colorTex_, msaaTex_, depthTex_;
    ComPtr<ID3D11RenderTargetView> colorRTV_, msaaRTV_;
    ComPtr<ID3D11ShaderResourceView> colorSRV_;
    ComPtr<ID3D11DepthStencilView> depthDSV_;
    int rtW_ = 0, rtH_ = 0;
    bool rtSharp_ = false;
    UINT msaaQuality_ = 0;

    GpuMesh ghost_, doorL_, doorR_;
    GpuMesh jet_, wingL_, wingR_, bomb_, missile_, samBase_, samDead_, launcher_, dish_;
    GpuMesh shadow_, brakePanel_, gear_, runway_, gunBase_, gunBarrels_, plane_, roads_;
    std::vector<GpuChunk> chunks_;
    std::vector<std::pair<GpuMesh, GpuMesh>> structures_;
    Theme theme_;
    std::vector<Vertex> spriteScratch_;

    GpuMesh uploadMesh(const Builder& b);
    void ensureOffscreen(int w, int h, bool sharp);
    void updateFrameCB(const FrameCB& f);
    void put(const GpuMesh& m, const V3& p, const Camera& cam, const std::optional<Quat>& r = std::nullopt,
             const V4& tint = {1, 1, 1, 1}, const V4& k = {1, 1, 0, 1}, float scale = 1.0f);
    void putJet(const Game& g, const V3& p, const Quat& r, float sweep, const Camera& cam, bool isReplay, float scale = 1.0f);
    void drawSprites(const Game& g, const Camera& cam, const V3& right, const V3& up, bool fp);
    void drawRain(const Camera& cam, const Game& g);
    void drawReplaySprites(const ReplayView& r, const Game& g, const Camera& cam, const V3& right, const V3& up);
};

} // namespace dws

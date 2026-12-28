#include "renderer.hpp"
#include "shaders.hpp"
#include <d3dcompiler.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace dws {

static bool compileShader(const char* entry, const char* target, ComPtr<ID3DBlob>& outBlob, std::string& errOut) {
    ComPtr<ID3DBlob> errs;
    UINT flags = D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3;
    HRESULT hr = D3DCompile(kShaderSource, std::strlen(kShaderSource), "shaders.hlsl", nullptr, nullptr,
                            entry, target, flags, 0, outBlob.GetAddressOf(), errs.GetAddressOf());
    if (FAILED(hr)) {
        errOut = "Shader compile failed (";
        errOut += entry;
        errOut += "): ";
        if (errs) errOut.append(static_cast<const char*>(errs->GetBufferPointer()), errs->GetBufferSize());
        return false;
    }
    return true;
}

GpuMesh Renderer::uploadMesh(const Builder& b) {
    GpuMesh m;
    if (b.v.empty()) return m;
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = static_cast<UINT>(b.v.size() * sizeof(Vertex));
    bd.Usage = D3D11_USAGE_IMMUTABLE;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA sd{};
    sd.pSysMem = b.v.data();
    if (SUCCEEDED(device_->CreateBuffer(&bd, &sd, m.buffer.GetAddressOf()))) {
        m.count = static_cast<UINT>(b.v.size());
    }
    return m;
}

Renderer::~Renderer() {
    if (frameWaitable_) {
        CloseHandle(frameWaitable_);
        frameWaitable_ = nullptr;
    }
}

void Renderer::waitForNextFrame() {
    if (frameWaitable_) {
        WaitForSingleObjectEx(frameWaitable_, 100, TRUE);
    }
}

bool Renderer::init(HWND hwnd, int width, int height, std::string& errOut) {
    backW_ = std::max(1, width);
    backH_ = std::max(1, height);

    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    D3D_FEATURE_LEVEL chosen{};
    HRESULT hr = D3D11CreateDevice(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, levels, 2,
        D3D11_SDK_VERSION, device_.GetAddressOf(), &chosen, ctx_.GetAddressOf());
    if (FAILED(hr)) {
        // Fallback to WARP software rasterizer if no hardware GPU (e.g., headless CI/VM)
        hr = D3D11CreateDevice(
            nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, levels, 2,
            D3D11_SDK_VERSION, device_.GetAddressOf(), &chosen, ctx_.GetAddressOf());
    }
    if (FAILED(hr)) {
        errOut = "Failed to create Direct3D 11 device.";
        return false;
    }

    ComPtr<IDXGIDevice> dxgiDev;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIFactory2> factory2;
    if (FAILED(device_->QueryInterface(IID_PPV_ARGS(dxgiDev.GetAddressOf()))) ||
        FAILED(dxgiDev->GetAdapter(adapter.GetAddressOf())) ||
        FAILED(adapter->GetParent(IID_PPV_ARGS(factory2.GetAddressOf())))) {
        errOut = "Failed to acquire DXGI factory.";
        return false;
    }

    // Prefer modern DXGI Flip-Discard with a frame-latency waitable object for tear-free,
    // low-latency pacing on 60/75/120/144+ Hz displays under DWM.
    DXGI_SWAP_CHAIN_DESC1 scd1{};
    scd1.Width = static_cast<UINT>(backW_);
    scd1.Height = static_cast<UINT>(backH_);
    scd1.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    scd1.SampleDesc.Count = 1;
    scd1.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scd1.BufferCount = 3;
    scd1.Scaling = DXGI_SCALING_STRETCH;
    scd1.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    scd1.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    scd1.Flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;

    ComPtr<IDXGISwapChain1> sc1;
    hr = factory2->CreateSwapChainForHwnd(device_.Get(), hwnd, &scd1, nullptr, nullptr, sc1.GetAddressOf());
    if (SUCCEEDED(hr)) {
        swapFlags_ = scd1.Flags;
        flipModel_ = true;
    } else {
        scd1.Flags = 0;
        hr = factory2->CreateSwapChainForHwnd(device_.Get(), hwnd, &scd1, nullptr, nullptr, sc1.GetAddressOf());
        if (SUCCEEDED(hr)) {
            swapFlags_ = 0;
            flipModel_ = true;
        }
    }

    if (SUCCEEDED(hr) && sc1) {
        sc1->QueryInterface(IID_PPV_ARGS(swapChain_.GetAddressOf()));
        if (swapFlags_ & DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT) {
            ComPtr<IDXGISwapChain2> sc2;
            if (SUCCEEDED(sc1->QueryInterface(IID_PPV_ARGS(sc2.GetAddressOf())))) {
                sc2->SetMaximumFrameLatency(1);
                frameWaitable_ = sc2->GetFrameLatencyWaitableObject();
            }
        }
    } else {
        // Legacy fallback for older Windows/drivers without FLIP_DISCARD
        DXGI_SWAP_CHAIN_DESC scd{};
        scd.BufferCount = 2;
        scd.BufferDesc.Width = static_cast<UINT>(backW_);
        scd.BufferDesc.Height = static_cast<UINT>(backH_);
        scd.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        scd.OutputWindow = hwnd;
        scd.SampleDesc.Count = 1;
        scd.Windowed = TRUE;
        scd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
        hr = factory2->CreateSwapChain(device_.Get(), &scd, swapChain_.GetAddressOf());
        swapFlags_ = 0;
        flipModel_ = false;
    }

    if (FAILED(hr) || !swapChain_) {
        errOut = "Failed to create DXGI swapchain.";
        return false;
    }
    factory2->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);

    device_->CheckMultisampleQualityLevels(DXGI_FORMAT_R8G8B8A8_UNORM, 4, &msaaQuality_);

    if (FAILED(swapChain_->GetBuffer(0, IID_PPV_ARGS(backBuffer_.GetAddressOf())))) {
        errOut = "Failed to acquire swapchain backbuffer.";
        return false;
    }
    if (FAILED(device_->CreateRenderTargetView(backBuffer_.Get(), nullptr, backRTV_.GetAddressOf()))) {
        errOut = "Failed to create backbuffer RTV.";
        return false;
    }

    ComPtr<ID3DBlob> worldVB, worldPB, screenVB, skyPB, postPB, hudPB;
    if (!compileShader("worldV", "vs_5_0", worldVB, errOut)) return false;
    if (!compileShader("worldF", "ps_5_0", worldPB, errOut)) return false;
    if (!compileShader("screenV", "vs_5_0", screenVB, errOut)) return false;
    if (!compileShader("skyF", "ps_5_0", skyPB, errOut)) return false;
    if (!compileShader("postF", "ps_5_0", postPB, errOut)) return false;
    if (!compileShader("hudF", "ps_5_0", hudPB, errOut)) return false;

    device_->CreateVertexShader(worldVB->GetBufferPointer(), worldVB->GetBufferSize(), nullptr, worldVS_.GetAddressOf());
    device_->CreatePixelShader(worldPB->GetBufferPointer(), worldPB->GetBufferSize(), nullptr, worldPS_.GetAddressOf());
    device_->CreateVertexShader(screenVB->GetBufferPointer(), screenVB->GetBufferSize(), nullptr, screenVS_.GetAddressOf());
    device_->CreatePixelShader(skyPB->GetBufferPointer(), skyPB->GetBufferSize(), nullptr, skyPS_.GetAddressOf());
    device_->CreatePixelShader(postPB->GetBufferPointer(), postPB->GetBufferSize(), nullptr, postPS_.GetAddressOf());
    device_->CreatePixelShader(hudPB->GetBufferPointer(), hudPB->GetBufferSize(), nullptr, hudPS_.GetAddressOf());

    D3D11_INPUT_ELEMENT_DESC layout[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT,    0,  0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,       0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 32, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 1, DXGI_FORMAT_R32_FLOAT,          0, 48, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    device_->CreateInputLayout(layout, 5, worldVB->GetBufferPointer(), worldVB->GetBufferSize(), inputLayout_.GetAddressOf());

    auto makeCB = [&](UINT size, ComPtr<ID3D11Buffer>& buf) {
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = (size + 15u) & ~15u;
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        device_->CreateBuffer(&bd, nullptr, buf.GetAddressOf());
    };
    makeCB(sizeof(FrameCB), frameCB_);
    makeCB(sizeof(DrawCB), drawCB_);

    D3D11_BUFFER_DESC sbd{};
    sbd.ByteWidth = kMaxSprites * 6 * sizeof(Vertex);
    sbd.Usage = D3D11_USAGE_DYNAMIC;
    sbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    sbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    device_->CreateBuffer(&sbd, nullptr, spriteVB_.GetAddressOf());
    spriteScratch_.reserve(kMaxSprites * 6);

    D3D11_SAMPLER_DESC sd{};
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    device_->CreateSamplerState(&sd, pointSamp_.GetAddressOf());

    sd.Filter = D3D11_FILTER_ANISOTROPIC;
    sd.MaxAnisotropy = 8;
    device_->CreateSamplerState(&sd, fineSamp_.GetAddressOf());

    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.MaxAnisotropy = 1;
    device_->CreateSamplerState(&sd, cloudFineSamp_.GetAddressOf());

    D3D11_BLEND_DESC bld{};
    bld.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    device_->CreateBlendState(&bld, blendOpaque_.GetAddressOf());

    bld.RenderTarget[0].BlendEnable = TRUE;
    bld.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
    bld.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    bld.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bld.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    bld.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
    bld.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    device_->CreateBlendState(&bld, blendAlpha_.GetAddressOf());

    bld.RenderTarget[0].DestBlend = D3D11_BLEND_ONE;
    device_->CreateBlendState(&bld, blendAdd_.GetAddressOf());

    bld.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
    bld.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    bld.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    bld.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    device_->CreateBlendState(&bld, blendPremul_.GetAddressOf());

    D3D11_DEPTH_STENCIL_DESC dsd{};
    dsd.DepthEnable = TRUE;
    dsd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    dsd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    device_->CreateDepthStencilState(&dsd, depthOn_.GetAddressOf());

    dsd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    device_->CreateDepthStencilState(&dsd, depthRead_.GetAddressOf());

    dsd.DepthEnable = FALSE;
    device_->CreateDepthStencilState(&dsd, depthOff_.GetAddressOf());

    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    rd.MultisampleEnable = TRUE;
    device_->CreateRasterizerState(&rd, rastNormal_.GetAddressOf());

    rd.DepthBias = -48;
    rd.SlopeScaledDepthBias = -2.0f;
    rd.DepthBiasClamp = 0.0f;
    device_->CreateRasterizerState(&rd, rastDecal_.GetAddressOf());

    rd.DepthBias = -24;
    device_->CreateRasterizerState(&rd, rastRoad_.GetAddressOf());

    // Procedural 64x64 texture array with 7 mip levels
    auto layers = generateProceduralTextures();
    D3D11_TEXTURE2D_DESC td{};
    td.Width = 64;
    td.Height = 64;
    td.MipLevels = 7;
    td.ArraySize = static_cast<UINT>(Tex::Count);
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    td.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
    device_->CreateTexture2D(&td, nullptr, texArray_.GetAddressOf());
    for (UINT slice = 0; slice < td.ArraySize; ++slice) {
        UINT sub = D3D11CalcSubresource(0, slice, td.MipLevels);
        ctx_->UpdateSubresource(texArray_.Get(), sub, nullptr, layers[slice].data(), 64 * 4, 64 * 64 * 4);
    }
    D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
    srvd.Format = td.Format;
    srvd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
    srvd.Texture2DArray.MipLevels = td.MipLevels;
    srvd.Texture2DArray.ArraySize = td.ArraySize;
    device_->CreateShaderResourceView(texArray_.Get(), &srvd, texArraySRV_.GetAddressOf());
    ctx_->GenerateMips(texArraySRV_.Get());

    // Static meshes
    ghost_ = uploadMesh(Models::ghost());
    doorL_ = uploadMesh(Models::bayDoor(-1.0f));
    doorR_ = uploadMesh(Models::bayDoor(1.0f));
    jet_ = uploadMesh(Models::jet());
    wingL_ = uploadMesh(Models::wing(-1.0f));
    wingR_ = uploadMesh(Models::wing(1.0f));
    bomb_ = uploadMesh(Models::bomb());
    missile_ = uploadMesh(Models::missile());
    brakePanel_ = uploadMesh(Models::brakePanel());
    samBase_ = uploadMesh(Models::samBase(false));
    samDead_ = uploadMesh(Models::samBase(true));
    launcher_ = uploadMesh(Models::samLauncher());
    dish_ = uploadMesh(Models::samDish());
    gear_ = uploadMesh(Models::gear());
    runway_ = uploadMesh(Models::runway());
    gunBase_ = uploadMesh(Models::gunBase());
    gunBarrels_ = uploadMesh(Models::gunBarrels());
    plane_ = uploadMesh(Models::plane(Tex::Water));

    Builder sh;
    sh.tri({0, 0, -8}, {-5, 0, 4}, {5, 0, 4}, {}, Tex::Plain);
    sh.tri({0, 0, 2}, {-3, 0, 8}, {3, 0, 8}, {}, Tex::Plain);
    shadow_ = uploadMesh(sh);

    return true;
}

void Renderer::resize(int width, int height) {
    if (!swapChain_ || width <= 0 || height <= 0) return;
    if (width == backW_ && height == backH_) return;
    backW_ = width;
    backH_ = height;
    ctx_->OMSetRenderTargets(0, nullptr, nullptr);
    backRTV_.Reset();
    backBuffer_.Reset();
    ctx_->Flush();
    if (SUCCEEDED(swapChain_->ResizeBuffers(0, static_cast<UINT>(backW_), static_cast<UINT>(backH_),
                                            DXGI_FORMAT_B8G8R8A8_UNORM, swapFlags_))) {
        if (SUCCEEDED(swapChain_->GetBuffer(0, IID_PPV_ARGS(backBuffer_.GetAddressOf())))) {
            device_->CreateRenderTargetView(backBuffer_.Get(), nullptr, backRTV_.GetAddressOf());
        }
    }
}

void Renderer::ensureOffscreen(int w, int h, bool sharp) {
    bool useMsaa = sharp && msaaQuality_ > 0;
    if (rtW_ == w && rtH_ == h && rtSharp_ == useMsaa && colorTex_) return;
    rtW_ = w;
    rtH_ = h;
    rtSharp_ = useMsaa;

    colorTex_.Reset(); colorRTV_.Reset(); colorSRV_.Reset();
    msaaTex_.Reset(); msaaRTV_.Reset();
    depthTex_.Reset(); depthDSV_.Reset();

    D3D11_TEXTURE2D_DESC cd{};
    cd.Width = static_cast<UINT>(w);
    cd.Height = static_cast<UINT>(h);
    cd.MipLevels = 1;
    cd.ArraySize = 1;
    cd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    cd.SampleDesc.Count = 1;
    cd.Usage = D3D11_USAGE_DEFAULT;
    cd.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    device_->CreateTexture2D(&cd, nullptr, colorTex_.GetAddressOf());
    device_->CreateRenderTargetView(colorTex_.Get(), nullptr, colorRTV_.GetAddressOf());
    device_->CreateShaderResourceView(colorTex_.Get(), nullptr, colorSRV_.GetAddressOf());

    if (useMsaa) {
        D3D11_TEXTURE2D_DESC md = cd;
        md.SampleDesc.Count = 4;
        md.BindFlags = D3D11_BIND_RENDER_TARGET;
        device_->CreateTexture2D(&md, nullptr, msaaTex_.GetAddressOf());
        device_->CreateRenderTargetView(msaaTex_.Get(), nullptr, msaaRTV_.GetAddressOf());
    }

    D3D11_TEXTURE2D_DESC dd{};
    dd.Width = static_cast<UINT>(w);
    dd.Height = static_cast<UINT>(h);
    dd.MipLevels = 1;
    dd.ArraySize = 1;
    dd.Format = DXGI_FORMAT_D32_FLOAT;
    dd.SampleDesc.Count = useMsaa ? 4 : 1;
    dd.Usage = D3D11_USAGE_DEFAULT;
    dd.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    device_->CreateTexture2D(&dd, nullptr, depthTex_.GetAddressOf());
    device_->CreateDepthStencilView(depthTex_.Get(), nullptr, depthDSV_.GetAddressOf());
}

void Renderer::load(const Game& g) {
    theme_ = Theme::make(g.stage);
    plane_ = uploadMesh(Models::plane(theme_.plane));
    std::vector<V3> samPos, depots;
    std::vector<std::shared_ptr<Lane>> lanes;
    for (const auto& s : g.sams) samPos.push_back(s->pos);
    for (const auto& s : g.structures) {
        if (s.route) {
            depots.push_back(s.route->end);
            if (g.stage.map != MapKind::Ocean && s.primary && s.route->lane) {
                lanes.push_back(s.route->lane);
            }
        }
    }

    V3 baseCenter = g.survival ? V3{1e6f, 0.0f, 0.0f} : g.targetCenter;
    auto built = buildTerrainGeometry(g.terrain, theme_, baseCenter, samPos, depots, lanes);
    chunks_.clear();
    chunks_.reserve(built.size());
    for (const auto& cb : built) {
        GpuChunk gc;
        gc.ground = uploadMesh(cb.ground);
        gc.trees = uploadMesh(cb.trees);
        gc.city = uploadMesh(cb.city);
        gc.center = cb.center;
        gc.radius = cb.radius;
        chunks_.push_back(std::move(gc));
    }

    auto paved = buildRoadsGeometry(g.terrain, theme_, lanes);
    roads_ = uploadMesh(paved);

    structures_.clear();
    structures_.reserve(g.structures.size());
    for (const auto& s : g.structures) {
        structures_.emplace_back(uploadMesh(Models::structure(s)), uploadMesh(Models::rubble(s)));
    }
}

void Renderer::updateFrameCB(const FrameCB& f) {
    D3D11_MAPPED_SUBRESOURCE ms{};
    if (SUCCEEDED(ctx_->Map(frameCB_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) {
        std::memcpy(ms.pData, &f, sizeof(FrameCB));
        ctx_->Unmap(frameCB_.Get(), 0);
    }
}

void Renderer::put(const GpuMesh& m, const V3& p, const Camera& cam, const std::optional<Quat>& r,
                   const V4& tint, const V4& k, float scale) {
    if (m.count == 0 || !m.buffer) return;
    Mat4 mat = r.has_value() ? Mat4::fromQuat(*r) : Mat4::identity();
    for (int c = 0; c < 3; ++c) mat.c[c] *= scale;
    mat.c[3] = V4(p - cam.pos, 1.0f);

    DrawCB d{mat, tint, k};
    D3D11_MAPPED_SUBRESOURCE ms{};
    if (SUCCEEDED(ctx_->Map(drawCB_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) {
        std::memcpy(ms.pData, &d, sizeof(DrawCB));
        ctx_->Unmap(drawCB_.Get(), 0);
    }
    UINT stride = sizeof(Vertex), offset = 0;
    ID3D11Buffer* vb = m.buffer.Get();
    ctx_->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
    ctx_->Draw(m.count, 0);
}

void Renderer::putJet(const Game& g, const V3& p, const Quat& r, float sweep, const Camera& cam, bool isReplay, float scale) {
    if (g.jet.kind != Airframe::Striker) {
        put(ghost_, p, cam, r, {1, 1, 1, 1}, {1, 1, 0, 1}, scale);
        if (g.jet.kind == Airframe::Ghost && !isReplay) {
            put(doorL_, p + r.act({-0.64f, -0.62f, 0.4f}), cam, r * Quat::fromAngleAxis(-g.bay * 1.75f, {0, 0, 1}), {1, 1, 1, 1}, {1, 1, 0, 1}, scale);
            put(doorR_, p + r.act({0.64f, -0.62f, 0.4f}), cam, r * Quat::fromAngleAxis(g.bay * 1.75f, {0, 0, 1}), {1, 1, 1, 1}, {1, 1, 0, 1}, scale);
        }
        return;
    }
    put(jet_, p, cam, r, {1, 1, 1, 1}, {1, 1, 0, 1}, scale);
    put(wingL_, p + r.act(Models::kWingPivot * V3{-1.0f, 1.0f, 1.0f} * scale), cam,
        r * Quat::fromAngleAxis(sweep * 0.84f, {0, 1, 0}), {1, 1, 1, 1}, {1, 1, 0, 1}, scale);
    put(wingR_, p + r.act(Models::kWingPivot * V3{1.0f, 1.0f, 1.0f} * scale), cam,
        r * Quat::fromAngleAxis(-sweep * 0.84f, {0, 1, 0}), {1, 1, 1, 1}, {1, 1, 0, 1}, scale);
}

void Renderer::beginBackbuffer() {
    float clearCol[4] = {0.071f, 0.129f, 0.2f, 1.0f};
    ctx_->ClearRenderTargetView(backRTV_.Get(), clearCol);
}

void Renderer::drawScene(const Game& g, const Camera& cam, bool firstPerson, bool dither, bool wobble,
                         bool sharp, const ReplayView* replay) {
    int h = sharp ? std::min(kSharpLines, std::max(kLines, backH_)) : kLines;
    int w = std::max(1, static_cast<int>(std::round(static_cast<float>(h) * cam.aspect)));
    ensureOffscreen(w, h, sharp);

    float alpha = g.renderAlpha();
    float rTime = g.renderTime();

    float cycle = std::fmod(rTime + 3.0f, 11.3f);
    float bolt = theme_.storm ? (replay == nullptr ? Game::lightning(rTime) : 0.0f)
               : (theme_.rain && replay == nullptr && (cycle < 0.09f || (cycle > 0.16f && cycle < 0.3f)) ? 1.0f : 0.0f);
    float nearP = replay == nullptr ? 1.5f : 20.0f;
    float farP = replay == nullptr ? 16000.0f : 90000.0f;
    float fogStart = replay == nullptr ? theme_.fogStart : 45000.0f;
    float fogEnd = replay == nullptr ? theme_.fogEnd : 90000.0f;

    Mat4 proj(
        {1.0f / (cam.tanY * cam.aspect), 0, 0, 0},
        {0, 1.0f / cam.tanY, 0, 0},
        {0, 0, farP / (nearP - farP), -1.0f},
        {0, 0, nearP * farP / (nearP - farP), 0}
    );
    V3 right = cam.rot.act({1, 0, 0});
    V3 up = cam.rot.act({0, 1, 0});
    V3 fwd = cam.rot.act({0, 0, -1});

    bool useDither = dither && !sharp;
    bool useWobble = wobble && !sharp;

    FrameCB f{};
    f.vp = proj * Mat4::fromQuat(cam.rot.inverse());
    f.light = V4(theme_.sun, useDither ? 1.0f : 0.0f);
    f.fog = V4(theme_.fog + (theme_.storm ? V3{0.4f, 0.44f, 0.58f} : V3::splat(0.35f)) * bolt, useWobble ? 1.0f : 0.0f);
    f.range = {fogStart, fogEnd, static_cast<float>(w), static_cast<float>(h)};
    f.camRight = V4(right, cam.tanY * cam.aspect);
    f.camUp = V4(up, cam.tanY);
    f.camFwd = V4(fwd, rTime);
    f.zenith = V4(theme_.zenith, sharp ? 1.0f : 0.0f);
    float flashVal = (replay == nullptr)
        ? (g.flash > 0.02f ? -std::min(1.0f, g.flash * 1.3f) : g.hitFlash)
        : 0.0f;
    f.cam = V4(cam.pos, flashVal);
    f.sky = {theme_.cover, theme_.stars, theme_.glow, (replay == nullptr ? theme_.light : std::max(theme_.light, 0.95f)) + bolt * 0.9f};
    updateFrameCB(f);

    ID3D11RenderTargetView* sceneRTV = rtSharp_ ? msaaRTV_.Get() : colorRTV_.Get();
    ctx_->OMSetRenderTargets(1, &sceneRTV, depthDSV_.Get());
    ctx_->ClearDepthStencilView(depthDSV_.Get(), D3D11_CLEAR_DEPTH, 1.0f, 0);

    D3D11_VIEWPORT vp{0, 0, static_cast<float>(w), static_cast<float>(h), 0.0f, 1.0f};
    ctx_->RSSetViewports(1, &vp);
    ctx_->RSSetState(rastNormal_.Get());
    ctx_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    ID3D11Buffer* cbs[2] = {frameCB_.Get(), drawCB_.Get()};
    ctx_->VSSetConstantBuffers(0, 2, cbs);
    ctx_->PSSetConstantBuffers(0, 2, cbs);
    ID3D11SamplerState* samps[3] = {pointSamp_.Get(), fineSamp_.Get(), cloudFineSamp_.Get()};
    ctx_->PSSetSamplers(0, 3, samps);
    ID3D11ShaderResourceView* texSRV = texArraySRV_.Get();
    ctx_->PSSetShaderResources(0, 1, &texSRV);

    // Sky pass
    ctx_->IASetInputLayout(nullptr);
    ctx_->VSSetShader(screenVS_.Get(), nullptr, 0);
    ctx_->PSSetShader(skyPS_.Get(), nullptr, 0);
    ctx_->OMSetDepthStencilState(depthOff_.Get(), 0);
    ctx_->OMSetBlendState(blendOpaque_.Get(), nullptr, 0xffffffff);
    ctx_->Draw(3, 0);

    // World pass
    ctx_->IASetInputLayout(inputLayout_.Get());
    ctx_->VSSetShader(worldVS_.Get(), nullptr, 0);
    ctx_->PSSetShader(worldPS_.Get(), nullptr, 0);
    ctx_->OMSetDepthStencilState(depthOn_.Get(), 0);

    float streets = replay == nullptr ? theme_.streets : 1.0f;
    for (const auto& c : chunks_) {
        V3 d = c.center - cam.pos;
        float dist = length(d);
        if (dist - c.radius > fogEnd || dot(d, fwd) < -c.radius) continue;
        put(c.ground, {}, cam, std::nullopt, {streets, streets, streets, 1.0f}, {0.3f, 1.0f, 0.0f, 1.0f});
        if (c.city.count > 0) put(c.city, {}, cam, std::nullopt, {1, 1, 1, 1}, {0.25f, theme_.night ? 0.35f : 1.0f, 0.0f, 1.0f});
        if (c.trees.count > 0 && dist - c.radius < 2600.0f) put(c.trees, {}, cam, std::nullopt, {1, 1, 1, 1}, {1, 1, 0, 1});
    }

    constexpr float snap = 400.0f;
    V3 planePos{std::round(cam.pos.x / snap) * snap, 0.0f, std::round(cam.pos.z / snap) * snap};
    float waterScroll = theme_.plane == Tex::Water ? std::fmod(rTime * 0.02f, 1.0f) : 0.0f;
    put(plane_, planePos, cam, std::nullopt, V4(theme_.water * streets, 1.0f), {0.2f, 1.0f, waterScroll, 1.0f}, replay == nullptr ? 1.0f : 5.0f);

    if (roads_.count > 0) {
        ctx_->OMSetDepthStencilState(depthRead_.Get(), 0);
        ctx_->RSSetState(rastRoad_.Get());
        put(roads_, {}, cam, std::nullopt, {1, 1, 1, 1}, {0.2f, 1.0f, 0.0f, 1.0f});
        ctx_->RSSetState(rastNormal_.Get());
        ctx_->OMSetDepthStencilState(depthOn_.Get(), 0);
    }

    if (!g.survival && flatLength(Airbase::center() - cam.pos) < fogEnd + 2000.0f) {
        ctx_->OMSetDepthStencilState(depthRead_.Get(), 0);
        ctx_->RSSetState(rastDecal_.Get());
        put(runway_, Airbase::center(), cam, std::nullopt, {1, 1, 1, 1}, {0.2f, 1.0f, 0.0f, 1.0f});
        ctx_->RSSetState(rastNormal_.Get());
        ctx_->OMSetDepthStencilState(depthOn_.Get(), 0);
    }

    for (size_t i = 0; i < g.structures.size(); ++i) {
        const auto& s = g.structures[i];
        V3 pos = s.pos;
        float yaw = s.yaw;
        bool alive = s.alive();
        if (replay != nullptr) {
            auto it = replay->log->structureLost.find(static_cast<int>(i));
            float lost = (it != replay->log->structureLost.end()) ? it->second : std::numeric_limits<float>::infinity();
            alive = replay->t < lost;
            if (s.route.has_value()) {
                auto pl = g.place(static_cast<int>(i), std::min(replay->t, lost));
                pos = pl.pos; yaw = pl.yaw;
            }
        } else if (s.route.has_value()) {
            pos = s.prevPos + (s.pos - s.prevPos) * alpha;
            float dyaw = std::fmod(s.yaw - s.prevYaw + 3.0f * kPi, 2.0f * kPi) - kPi;
            yaw = s.prevYaw + dyaw * alpha;
        }
        float big = (replay != nullptr && s.half.z < 12.0f) ? std::max(1.0f, distance(pos, cam.pos) * 0.0016f) : 1.0f;
        std::optional<Quat> q;
        if (s.route.has_value()) {
            V3 fwdDir{std::sin(yaw) * 8.0f, 0.0f, -std::cos(yaw) * 8.0f};
            float rise = (s.kind == Structure::Kind::Ship) ? 0.0f
                : (g.terrain.surface(pos + fwdDir) - g.terrain.surface(pos - fwdDir));
            q = Quat::fromAngleAxis(-yaw, {0, 1, 0}) * Quat::fromAngleAxis(std::atan2(rise, 16.0f), {1, 0, 0});
        }
        put(alive ? structures_[i].first : structures_[i].second, pos, cam, q, {1, 1, 1, 1},
            {1.0f, theme_.storm ? 0.93f : (theme_.night ? 0.55f : 1.0f), 0.0f, 1.0f}, big);
    }

    const V3 yAxis{0, 1, 0}, xAxis{1, 0, 0};
    for (size_t i = 0; i < g.guns.size(); ++i) {
        const auto& s = *g.guns[i];
        if (distance(s.pos, cam.pos) >= 9000.0f) continue;
        bool alive = !s.dead;
        if (replay != nullptr) {
            auto it = replay->log->gunLost.find(static_cast<int>(i));
            float lost = (it != replay->log->gunLost.end()) ? it->second : std::numeric_limits<float>::infinity();
            alive = replay->t < lost;
        }
        if (alive) {
            put(gunBase_, s.pos, cam);
            put(gunBarrels_, s.muzzlePos(), cam, Camera::look(s.aim));
        }
    }

    for (const auto& sp : g.sams) {
        const auto& s = *sp;
        if (distance(s.pos, cam.pos) >= 9000.0f) continue;
        put(s.alive() ? samBase_ : samDead_, s.pos, cam);
        if (!s.alive()) continue;
        Quat yaw = Quat::fromAngleAxis(-s.radarYaw, yAxis);
        put(dish_, s.pos + V3{13, 9, 0}, cam, yaw * Quat::fromAngleAxis(s.elevation * 0.6f, xAxis));
        Quat aim = yaw * Quat::fromAngleAxis(s.elevation, xAxis);
        put(launcher_, s.pos + V3{0, 4, 0}, cam, aim);
        for (int k = 0; k < s.rounds; ++k) {
            put(missile_, s.pos + V3{0, 4, 0} + aim.act({static_cast<float>(k - 1) * 1.1f, 0.35f, 0.0f}), cam, aim);
        }
    }

    if (replay != nullptr) {
        if (auto j = replay->log->sample(replay->t)) {
            putJet(g, j->pos, j->rot, Aircraft::sweepFor(j->speed), cam, true, std::max(1.0f, distance(j->pos, cam.pos) * 0.0042f));
        }
        drawReplaySprites(*replay, g, cam, right, up);
    } else {
        for (const auto& m : g.missiles) {
            V3 mPos = m->prevPos + (m->pos - m->prevPos) * alpha;
            put(missile_, mPos, cam, Quat::fromTo({0, 0, -1}, normalize(m->vel)), {1, 1, 1, 1}, {1, 1, 0, 1}, 1.4f);
        }
        for (const auto& b : g.bombs) {
            V3 bPos = b.prevPos + (b.pos - b.prevPos) * alpha;
            put(b.nuclear ? missile_ : bomb_, bPos, cam, Quat::fromTo({0, 0, -1}, normalize(b.vel)), {1, 1, 1, 1}, {1, 1, 0, 1}, b.nuclear ? 1.6f : 1.5f);
        }
        if (g.jet.alive) {
            V3 jPos = g.renderJetPos();
            Quat jRot = g.renderJetRot();
            V3 jUp = jRot.act({0, 1, 0});
            V3 jFwd = jRot.act({0, 0, -1});
            if (!firstPerson) {
                if (g.jet.gear > 0.02f) {
                    put(gear_, jPos + jUp * ((1.0f - g.jet.gear) * 1.5f), cam, jRot);
                }
                putJet(g, jPos, jRot, g.jet.sweep, cam, false);
                if (g.jet.brake > 0.03f) {
                    Quat hinge = Quat::fromAngleAxis(-0.95f * g.jet.brake, xAxis);
                    for (float s : {-1.0f, 1.0f}) {
                        put(brakePanel_, jPos + jRot.act({s * 0.55f, 0.42f, 4.4f}), cam, jRot * hinge);
                    }
                }
                static const V3 slots[8] = {
                    {2.35f, -0.35f, 1.9f}, {-2.35f, -0.35f, 1.9f}, {2.35f, -0.35f, -0.6f}, {-2.35f, -0.35f, -0.6f},
                    {0.42f, -0.6f, 3.2f}, {-0.42f, -0.6f, 3.2f}, {0.42f, -0.6f, 0.0f}, {-0.42f, -0.6f, 0.0f}
                };
                if (airframeHasBay(g.jet.kind)) {
                    if (g.bay > 0.1f && g.bombsLeft > 0) {
                        put(g.strikeOn() ? missile_ : bomb_, jPos + jRot.act({0.0f, -0.5f - g.bay * 0.35f, 0.4f}), cam, jRot,
                            {1, 1, 1, 1}, {1, 1, 0, 1}, g.strikeOn() ? 0.75f : 1.0f);
                    }
                } else if (g.strikeOn()) {
                    if (g.bombsLeft > 0) {
                        put(missile_, jPos + jRot.act({0.0f, -0.95f, 1.2f}), cam, jRot, {1, 1, 1, 1}, {1, 1, 0, 1}, 1.25f);
                    }
                } else {
                    for (int k = 0; k < std::min(g.bombsLeft, 8); ++k) {
                        put(bomb_, jPos + jRot.act(slots[k]), cam, jRot);
                    }
                }
            }
            float ground = g.terrain.surface(jPos);
            float agl = jPos.y - ground;
            if (agl < 600.0f && !g.attract) {
                ctx_->OMSetBlendState(blendAlpha_.Get(), nullptr, 0xffffffff);
                ctx_->OMSetDepthStencilState(depthRead_.Get(), 0);
                V3 n = g.terrain.normal(jPos.x, jPos.z);
                float jHdg = std::atan2(jFwd.x, -jFwd.z);
                put(shadow_, {jPos.x, ground + 1.0f + agl * 0.004f, jPos.z}, cam,
                    Quat::fromTo(yAxis, n) * Quat::fromAngleAxis(-jHdg, yAxis),
                    {1, 1, 1, 0.5f * (1.0f - agl / 700.0f)}, {0, 0, 0, 0}, 1.0f + agl * 0.002f);
            }
        }
        drawSprites(g, cam, right, up, firstPerson);
    }

    if (rtSharp_) {
        ctx_->ResolveSubresource(colorTex_.Get(), 0, msaaTex_.Get(), 0, DXGI_FORMAT_R8G8B8A8_UNORM);
    }

    // Post pass onto swapchain backbuffer
    ID3D11ShaderResourceView* nullSRV = nullptr;
    ctx_->PSSetShaderResources(0, 1, &nullSRV);
    ID3D11RenderTargetView* bbRTV = backRTV_.Get();
    ctx_->OMSetRenderTargets(1, &bbRTV, nullptr);
    D3D11_VIEWPORT fullVP{0, 0, static_cast<float>(backW_), static_cast<float>(backH_), 0.0f, 1.0f};
    ctx_->RSSetViewports(1, &fullVP);
    ctx_->IASetInputLayout(nullptr);
    ctx_->VSSetShader(screenVS_.Get(), nullptr, 0);
    ctx_->PSSetShader(postPS_.Get(), nullptr, 0);
    ctx_->OMSetDepthStencilState(depthOff_.Get(), 0);
    ctx_->OMSetBlendState(blendOpaque_.Get(), nullptr, 0xffffffff);
    ID3D11ShaderResourceView* colSRV = colorSRV_.Get();
    ctx_->PSSetShaderResources(0, 1, &colSRV);
    ctx_->Draw(3, 0);
    ctx_->PSSetShaderResources(0, 1, &nullSRV);
}

void Renderer::drawRain(const Camera& cam, const Game& g) {
    constexpr float box = 44.0f;
    V3 fall{4.0f, -38.0f, 0.0f};
    V3 motion = fall - (g.jet.alive ? g.jet.vel : V3{});
    V3 streak = normalize(motion) * std::min(5.0f, 1.0f + length(motion) * 0.014f);
    auto wrap = [&](float x) {
        float m = std::fmod(x, box);
        return (m < 0.0f ? m + box : m) - box * 0.5f;
    };
    RNG seed(99);
    const V3 z{0, 1, 0};
    const V2 uv{0, 0};
    const V4 c{0.8f, 0.87f, 0.95f, 0.4f};
    float rTime = g.renderTime();
    for (int k = 0; k < 240; ++k) {
        V3 o = V3{seed.f(0, box), seed.f(0, box), seed.f(0, box)} + fall * rTime - cam.pos;
        V3 p{wrap(o.x), wrap(o.y), wrap(o.z)};
        float d = length(p);
        if (d <= 3.0f || spriteScratch_.size() + 6 > kMaxSprites * 6) continue;
        V3 side = cross(streak, p);
        float l = length(side);
        if (l <= 1e-3f) continue;
        V3 w = side / l * std::max(0.012f, d * 0.0024f);
        Vertex v[4] = {
            Vertex(p - w, z, uv, c, Tex::Plain),
            Vertex(p + w, z, uv, c, Tex::Plain),
            Vertex(p + streak + w, z, uv, c, Tex::Plain),
            Vertex(p + streak - w, z, uv, c, Tex::Plain)
        };
        static const int idx[6] = {0, 1, 2, 0, 2, 3};
        for (int i : idx) spriteScratch_.push_back(v[i]);
    }
}

void Renderer::drawReplaySprites(const ReplayView& r, const Game& g, const Camera& cam, const V3& right, const V3& up) {
    spriteScratch_.clear();
    const V3 z{0, 1, 0};
    const V2 o{0, 0};
    auto four = [&](const V3& a, const V3& b, const V3& c, const V3& d, const V4& k, Tex t = Tex::Plain,
                    bool useUV = false) {
        if (spriteScratch_.size() + 6 > kMaxSprites * 6) return;
        V2 uv0 = useUV ? V2{0, 0} : o, uv1 = useUV ? V2{1, 0} : o, uv2 = useUV ? V2{1, 1} : o, uv3 = useUV ? V2{0, 1} : o;
        Vertex v[4] = {Vertex(a, z, uv0, k, t), Vertex(b, z, uv1, k, t), Vertex(c, z, uv2, k, t), Vertex(d, z, uv3, k, t)};
        static const int idx[6] = {0, 1, 2, 0, 2, 3};
        for (int i : idx) spriteScratch_.push_back(v[i]);
    };
    auto ribbon = [&](const std::vector<V3>& pts, float width, const V4& c) {
        for (size_t i = 1; i < pts.size(); ++i) {
            V3 a = pts[i - 1] - cam.pos, b = pts[i] - cam.pos;
            V3 s = cross(b - a, a);
            float l = length(s);
            if (l <= 1e-3f) continue;
            V3 u = s / l;
            four(a - u * (length(a) * width), a + u * (length(a) * width),
                 b + u * (length(b) * width), b - u * (length(b) * width), c);
        }
    };

    const auto& log = *r.log;
    if (auto fb = log.fireball(r.t, r.linger)) {
        V3 c = fb->pos - cam.pos;
        constexpr int rows = 20, cols = 48;
        float left = 1.0f - fb->fade;
        auto ball = [&](int i, int k) -> std::pair<V3, V4> {
            float a = static_cast<float>(i) / static_cast<float>(rows) * kPi;
            float h = static_cast<float>(k % cols) / static_cast<float>(cols) * 2.0f * kPi;
            V3 u{std::sin(a) * std::cos(h), std::cos(a), std::sin(a) * std::sin(h)};
            V3 p = c + u * fb->radius;
            float rim = 1.0f - std::fabs(dot(u, p / std::max(length(p), 1.0f)));
            return {p, {1.0f, 0.62f + 0.3f * rim, 0.3f + 0.45f * rim, (0.13f + 0.5f * rim * rim * rim) * left}};
        };
        for (int i = 0; i < rows; ++i) {
            for (int k = 0; k < cols; ++k) {
                if (spriteScratch_.size() + 6 > kMaxSprites * 6) break;
                auto q0 = ball(i, k), q1 = ball(i, k + 1), q2 = ball(i + 1, k + 1), q3 = ball(i + 1, k);
                Vertex v[4] = {Vertex(q0.first, z, o, q0.second, Tex::Plain), Vertex(q1.first, z, o, q1.second, Tex::Plain),
                               Vertex(q2.first, z, o, q2.second, Tex::Plain), Vertex(q3.first, z, o, q3.second, Tex::Plain)};
                static const int idx[6] = {0, 1, 2, 0, 2, 3};
                for (int j : idx) spriteScratch_.push_back(v[j]);
            }
        }
        std::vector<V3> ring;
        ring.reserve(97);
        for (int k = 0; k <= 96; ++k) {
            float h = static_cast<float>(k) / 96.0f * 2.0f * kPi;
            float x = fb->pos.x + std::cos(h) * fb->radius;
            float w = fb->pos.z + std::sin(h) * fb->radius;
            ring.push_back({x, g.terrain.surface(x, w) + 40.0f, w});
        }
        ribbon(ring, 0.0022f, {1.0f, 0.95f, 0.8f, 0.9f * left});
    }
    int last = std::min(static_cast<int>(r.t / FlightLog::kJetStep), static_cast<int>(log.jet.size()) - 1);
    if (last > 0) {
        int step = std::max(2, last / 1300);
        std::vector<V3> path;
        for (int i = 0; i < last; i += step) path.push_back(log.jet[i].pos);
        if (auto j = log.sample(r.t)) path.push_back(j->pos);
        for (size_t i = 1; i < path.size(); ++i) {
            V3 a = path[i - 1] - cam.pos, b = path[i] - cam.pos;
            four(a, b, {b.x, -cam.pos.y, b.z}, {a.x, -cam.pos.y, a.z}, {0.35f, 0.8f, 1.0f, 0.13f});
        }
        ribbon(path, 0.0026f, {0.45f, 0.9f, 1.0f, 1.0f});
    }

    int totalTrackPts = 0;
    for (const auto& tr : log.tracks) if (tr->born <= r.t) totalTrackPts += static_cast<int>(tr->points.size());
    int thin = std::max(1, totalTrackPts / 4500 + 1);
    for (const auto& k : log.tracks) {
        if (k->born > r.t) continue;
        int count = std::min(static_cast<int>(k->points.size()), static_cast<int>((r.t - k->born) / FlightLog::kTrackStep) + 1);
        std::vector<V3> pts;
        for (int i = 0; i < count; i += thin) pts.push_back(k->points[i]);
        if (k->end.has_value() && *k->end <= r.t && !k->points.empty()) pts.push_back(k->points.back());
        else if (auto p = k->pos(r.t)) pts.push_back(*p);
        bool flying = !k->end.has_value() || r.t <= *k->end;
        V4 c = (k->kind == FlightLog::Track::Kind::Bomb)
             ? V4{1.0f, 0.9f, 0.2f, flying ? 1.0f : 0.7f}
             : ((flying || k->hit) ? V4{1.0f, 0.25f, 0.15f, 1.0f} : V4{1.0f, 0.75f, 0.65f, 0.5f});
        ribbon(pts, (flying || k->hit) ? 0.002f : 0.0014f, c);
    }

    size_t split = spriteScratch_.size();
    for (const auto& b : log.blasts) {
        if (b.t > r.t || r.t - b.t >= r.linger) continue;
        V3 q = b.pos - cam.pos;
        float f = (r.t - b.t) / r.linger;
        float big = b.size > 20.0f ? 0.03f : (b.size > 8.0f ? 0.013f : 0.007f);
        float s = std::max(b.size, length(q) * big) * (0.5f + f);
        V3 a = right * s, u = up * s;
        four(q - a + u, q + a + u, q + a - u, q - a - u, {1.0f, 0.75f, 0.4f, 1.0f - f}, Tex::Fire, true);
    }
    for (const auto& s : log.gunfire(r.t)) {
        if (spriteScratch_.size() + 6 > kMaxSprites * 6) break;
        if (s.pos.y <= g.terrain.surface(s.pos)) continue;
        V3 q = s.pos - cam.pos;
        V3 back = q - s.vel * std::min(s.age, 0.045f * r.linger);
        V3 side = cross(back - q, q);
        float l = length(side);
        if (l <= 1e-3f) continue;
        V3 w = side / l * 0.0011f;
        four(q - w * length(q), q + w * length(q), back + w * length(back), back - w * length(back),
             s.orange ? V4{1.0f, 0.55f, 0.12f, 1.0f} : V4{1.0f, 0.9f, 0.35f, 1.0f});
    }

    if (spriteScratch_.empty()) return;
    D3D11_MAPPED_SUBRESOURCE ms{};
    if (SUCCEEDED(ctx_->Map(spriteVB_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) {
        std::memcpy(ms.pData, spriteScratch_.data(), spriteScratch_.size() * sizeof(Vertex));
        ctx_->Unmap(spriteVB_.Get(), 0);
    }
    DrawCB d{Mat4::identity(), {1, 1, 1, 1}, {0, 0, 0, 0}};
    if (SUCCEEDED(ctx_->Map(drawCB_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) {
        std::memcpy(ms.pData, &d, sizeof(DrawCB));
        ctx_->Unmap(drawCB_.Get(), 0);
    }
    UINT stride = sizeof(Vertex), offset = 0;
    ID3D11Buffer* vb = spriteVB_.Get();
    ctx_->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
    ctx_->OMSetDepthStencilState(depthRead_.Get(), 0);
    if (split > 0) {
        ctx_->OMSetBlendState(blendAlpha_.Get(), nullptr, 0xffffffff);
        ctx_->Draw(static_cast<UINT>(split), 0);
    }
    if (spriteScratch_.size() > split) {
        ctx_->OMSetBlendState(blendAdd_.Get(), nullptr, 0xffffffff);
        ctx_->Draw(static_cast<UINT>(spriteScratch_.size() - split), static_cast<UINT>(split));
    }
}

void Renderer::drawSprites(const Game& g, const Camera& cam, const V3& r, const V3& u, bool fp) {
    struct SmokeItem { float dist; V3 pos; float size; V4 col; };
    struct FireItem { V3 pos; float size; V4 col; Tex tex; };
    struct TracerItem { V3 a, b, w; V4 col; };

    std::vector<SmokeItem> smoke;
    std::vector<FireItem> fire;
    std::vector<TracerItem> tracers;

    float alpha = g.renderAlpha();
    float rTime = g.renderTime();
    float backDt = (1.0f - alpha) * (1.0f / 120.0f);

    for (const auto& p : g.particles) {
        float f = p.life / p.maxLife;
        V4 c = p.color;
        V3 pPos = p.pos - p.vel * std::min(std::max(0.0f, p.maxLife - p.life), backDt);
        switch (p.look) {
            case Particle::Look::Smoke: {
                float d = distance(pPos, cam.pos);
                c.w *= std::min(1.0f, f * 1.6f);
                smoke.push_back({d, pPos, std::max(p.size, d * 0.0042f), c});
                break;
            }
            case Particle::Look::Fire:
                c.w = std::min(1.0f, f * 1.5f);
                fire.push_back({pPos, p.size, c, Tex::Fire});
                break;
            case Particle::Look::Spark:
                c.w = f;
                fire.push_back({pPos, p.size, c, Tex::Plain});
                break;
        }
    }

    float flick = 0.85f + 0.3f * std::fabs(std::sin(rTime * 47.0f));
    for (const auto& m : g.missiles) {
        if (!m->burning()) continue;
        V3 mPos = m->prevPos + (m->pos - m->prevPos) * alpha;
        float s = std::max(2.4f, distance(mPos, cam.pos) * 0.007f) * flick;
        fire.push_back({mPos - normalize(m->vel) * 4.5f, s, {1.0f, 0.8f, 0.45f, 1.0f}, Tex::Fire});
    }
    for (const auto& b : g.bombs) {
        if (!b.nuclear || b.age <= 0.45f) continue;
        V3 bPos = b.prevPos + (b.pos - b.prevPos) * alpha;
        fire.push_back({bPos - normalize(b.vel) * 5.5f, std::max(3.4f, distance(bPos, cam.pos) * 0.009f) * flick,
                        {1.0f, 0.85f, 0.55f, 1.0f}, Tex::Fire});
    }
    if (g.jet.alive && !fp) {
        bool ab = g.jet.afterburner();
        bool isGhost = (g.jet.kind == Airframe::Ghost);
        V3 jPos = g.renderJetPos();
        Quat jRot = g.renderJetRot();
        V3 back = -jRot.act({0, 0, -1});
        V3 jRight = jRot.act({1, 0, 0});
        V3 jUp = jRot.act({0, 1, 0});
        V3 tail = jPos + back * (isGhost ? 8.5f : 8.1f);
        for (float s : {-1.0f, 1.0f}) {
            V3 noz = tail + jRight * (s * (isGhost ? 0.75f : 1.45f)) + jUp * (isGhost ? 0.04f : -0.16f);
            if (ab) {
                for (int k = 0; k < 5; ++k) {
                    fire.push_back({noz + back * (static_cast<float>(k) * 0.95f),
                                    (0.68f - static_cast<float>(k) * 0.1f) * flick, {1.0f, 0.62f, 0.35f, 1.0f}, Tex::Fire});
                }
            } else {
                fire.push_back({noz, 0.4f, {1.0f, 0.35f, 0.15f, 0.3f + g.jet.engine * 0.6f}, Tex::Fire});
            }
        }
    }
    for (const auto& t : g.rounds) {
        V3 tPos = t.pos - t.vel * std::min(t.age, backDt);
        V3 q = tPos - cam.pos;
        V3 back = q - t.vel * std::min(t.age, 0.05f);
        V3 side = cross(back - q, q);
        float l = length(side);
        if (l <= 1e-3f) continue;
        tracers.push_back({q, back, side / l * 0.0019f, t.orange ? V4{1, 0.5f, 0.1f, 1} : V4{1, 0.9f, 0.3f, 1}});
    }
    if (theme_.storm && g.bolt.has_value() && Game::lightning(rTime) > 0.1f) {
        const auto& s = *g.bolt;
        RNG k(s.id * 977 + 3);
        for (int i = 0; i < 6; ++i) (void)k.next();
        V3 p = s.top;
        float ground = g.terrain.surface(p);
        V4 c{0.8f, 0.86f, 1.0f, Game::lightning(rTime)};
        auto seg = [&](const V3& from, const V3& to, float w) {
            V3 x = from - cam.pos, y = to - cam.pos;
            V3 side = cross(y - x, x);
            float l = length(side);
            if (l > 1e-3f) tracers.push_back({x, y, side / l * w, c});
        };
        while (p.y > ground) {
            V3 q{p.x + k.f(-150, 150), p.y - k.f(90, 220), p.z + k.f(-150, 150)};
            seg(p, q, 0.0045f);
            if (k.f() < 0.35f) {
                V3 m = q;
                for (int b = 0; b < 3; ++b) {
                    V3 e = m + V3{k.f(-220, 220), -k.f(60, 160), k.f(-220, 220)};
                    seg(m, e, 0.0022f);
                    m = e;
                }
            }
            p = q;
        }
    }

    float toBase = flatLength(Airbase::center() - cam.pos);
    if (!g.survival && toBase < std::min(9000.0f, theme_.fogEnd)) {
        auto lamp = [&](float x, float z, const V4& c) {
            V3 p = Airbase::center() + V3{x, 1.4f, z};
            fire.push_back({p, std::max(0.5f, distance(p, cam.pos) * 0.0016f), c, Tex::Plain});
        };
        for (int k = 0; k <= 20; ++k) {
            for (float s : {-1.0f, 1.0f}) {
                lamp(s * (Airbase::kRunwayHalfWidth + 3.0f), -Airbase::kHalfLength + static_cast<float>(k) * 140.0f, {1.0f, 0.8f, 0.4f, 0.9f});
            }
        }
        for (float e : {-1.0f, 1.0f}) {
            for (int k = 0; k < 5; ++k) {
                lamp(static_cast<float>(k - 2) * 12.0f, e * (Airbase::kHalfLength + 6.0f), {0.3f, 1.0f, 0.45f, 0.95f});
            }
        }
    }

    // Nuclear mushroom cloud
    for (const auto& s : g.shocks) {
        if (!s.nuclear) continue;
        float t = rTime - s.born;
        float fade = clampf(1.0f - (t - 70.0f) / 40.0f, 0.0f, 1.0f);
        if (fade <= 0.0f) continue;
        float rise = 1.0f - std::exp(-t / 11.0f);
        float top = 160.0f + 1900.0f * rise;
        float cap = 260.0f + 620.0f * rise;
        float heat = std::exp(-t / 5.0f);
        RNG mr(4711);
        auto addPuff = [&](const V3& o, float size, float hot) {
            V3 p = s.pos + o;
            float glow = clampf(hot * heat * 1.6f, 0.0f, 1.0f);
            float shade = 0.5f + 0.25f * clampf(o.y / std::max(top, 1.0f), 0.0f, 1.0f) + mr.f(-0.06f, 0.06f);
            V3 col = mix({shade, shade * 0.93f, shade * 0.86f}, {1.0f, 0.55f, 0.2f}, glow);
            smoke.push_back({distance(p, cam.pos), p, size, V4(col, 0.9f * fade)});
            if (glow > 0.04f) fire.push_back({p, size * 1.05f, {1.0f, 0.62f, 0.28f, glow * 0.75f}, Tex::Fire});
        };
        for (int k = 0; k < 46; ++k) {
            float a = mr.f(0.0f, 2.0f * kPi);
            float roll = mr.f(0.0f, 2.0f * kPi) + t * 0.35f;
            float ring = cap * 0.62f;
            float out = ring * (k < 14 ? mr.f(0.0f, 0.7f) : 1.0f) + std::cos(roll) * cap * 0.3f;
            addPuff({std::cos(a) * out, top + std::sin(roll) * cap * 0.3f + (k < 14 ? cap * 0.2f : 0.0f), std::sin(a) * out},
                    cap * mr.f(0.3f, 0.44f), 1.0f);
        }
        for (int k = 0; k < 22; ++k) {
            float f = static_cast<float>(k) / 22.0f;
            float a = mr.f(0.0f, 2.0f * kPi);
            float omf = 1.0f - f;
            float w = cap * (0.16f + 0.12f * omf * omf * omf);
            addPuff({std::cos(a) * w * 0.5f, top * f, std::sin(a) * w * 0.5f}, w * mr.f(1.0f, 1.4f), 0.7f);
        }
        for (int k = 0; k < 20; ++k) {
            float a = mr.f(0.0f, 2.0f * kPi);
            float d = (300.0f + 900.0f * rise) * mr.f(0.4f, 1.0f);
            addPuff({std::cos(a) * d, 60.0f + 40.0f * rise, std::sin(a) * d}, 170.0f + 130.0f * rise, 0.4f);
        }
        if (t < 6.0f) {
            fire.push_back({s.pos + V3{0.0f, top * 0.7f, 0.0f}, 1500.0f * std::exp(-t / 1.6f), {1.0f, 0.9f, 0.7f, 1.0f}, Tex::Fire});
        }
    }

    std::sort(smoke.begin(), smoke.end(), [](const SmokeItem& a, const SmokeItem& b) { return a.dist > b.dist; });

    spriteScratch_.clear();
    auto quad = [&](const V3& p, float s, const V4& c, Tex t) {
        if (spriteScratch_.size() + 6 > kMaxSprites * 6) return;
        V3 q = p - cam.pos, a = r * s, b = u * s, z{0, 1, 0};
        Vertex v[4] = {
            Vertex(q - a + b, z, {0, 0}, c, t),
            Vertex(q + a + b, z, {1, 0}, c, t),
            Vertex(q + a - b, z, {1, 1}, c, t),
            Vertex(q - a - b, z, {0, 1}, c, t)
        };
        static const int idx[6] = {0, 1, 2, 0, 2, 3};
        for (int i : idx) spriteScratch_.push_back(v[i]);
    };

    // Shockwaves: dust racing outward over the ground
    for (const auto& s : g.shocks) {
        if (rTime - s.born >= s.life()) continue;
        float age = std::max(0.0f, rTime - s.born) / s.life();
        float R = s.radius(rTime);
        float fade = std::pow(std::max(0.0f, 1.0f - age), s.nuclear ? 0.5f : 1.2f);
        int parts = s.nuclear ? 96 : 40;
        float wide = s.nuclear ? std::min(R * 0.35f, 900.0f) : std::max(6.0f, R * 0.4f);
        float wall = s.nuclear ? 190.0f : 9.0f;
        V4 dust{0.93f, 0.88f, 0.78f, (s.nuclear ? 0.95f : 0.85f) * fade};
        V4 none{dust.x, dust.y, dust.z, 0.0f};
        auto mix4 = [](const V4& a, const V4& b, float t) -> V4 {
            return {lerpf(a.x, b.x, t), lerpf(a.y, b.y, t), lerpf(a.z, b.z, t), lerpf(a.w, b.w, t)};
        };
        auto at = [&](int k, float rad, float upOff) -> V3 {
            float a = static_cast<float>(k % parts) / static_cast<float>(parts) * 2.0f * kPi;
            float x = s.pos.x + std::cos(a) * rad;
            float z = s.pos.z + std::sin(a) * rad;
            return V3{x, g.terrain.surface(x, z) + 1.5f + upOff, z} - cam.pos;
        };
        auto strip = [&](float r0, float u0, const V4& c0, float r1, float u1, const V4& c1) {
            const V3 zn{0, 1, 0};
            const V2 uv0{0, 0};
            V3 a = at(0, r0, u0), b = at(0, r1, u1);
            for (int k = 1; k <= parts; ++k) {
                if (spriteScratch_.size() + 6 > kMaxSprites * 6) break;
                V3 c = at(k, r0, u0), d = at(k, r1, u1);
                Vertex v[4] = {Vertex(a, zn, uv0, c0, Tex::Plain), Vertex(b, zn, uv0, c1, Tex::Plain),
                               Vertex(d, zn, uv0, c1, Tex::Plain), Vertex(c, zn, uv0, c0, Tex::Plain)};
                static const int idx[6] = {0, 1, 2, 0, 2, 3};
                for (int i : idx) spriteScratch_.push_back(v[i]);
                a = c; b = d;
            }
        };
        for (int k = 0; k < 3; ++k) {
            float f = static_cast<float>(k) / 3.0f;
            float h = static_cast<float>(k + 1) / 3.0f;
            strip(R - wide * (1.0f - f), 0.0f, mix4(none, dust, f), R - wide * (1.0f - h), 0.0f, mix4(none, dust, h));
        }
        strip(R, 0.0f, dust, R + wall * 0.3f, wall, none);
    }

    for (const auto& tr : g.trails) {
        std::vector<Trail::Point> pts = tr->points;
        if (tr->head.has_value()) pts.push_back(*tr->head);
        if (pts.size() <= 1) continue;
        bool hasPrev = false;
        V3 prevA{}, prevB{};
        V4 prevC{};
        for (size_t i = 0; i < pts.size(); ++i) {
            const auto& p = pts[i];
            V3 q = p.pos - cam.pos;
            V3 side = cross(pts[std::min(i + 1, pts.size() - 1)].pos - pts[i > 0 ? i - 1 : 0].pos, q);
            float l = length(side);
            if (l <= 1e-3f) continue;
            float age = std::max(0.0f, rTime - p.born);
            float f = clampf(1.0f - age / Trail::kLife, 0.0f, 1.0f);
            V3 w = side / l * std::max(0.9f + age * 0.22f, length(q) * 0.0026f);
            V4 c{1.0f, 1.0f, 1.0f, std::min(1.0f, f * 1.5f) * 0.92f * p.strength};
            if (hasPrev && spriteScratch_.size() + 6 <= kMaxSprites * 6) {
                V3 z{0, 1, 0}; V2 o{0, 0};
                Vertex v[4] = {
                    Vertex(prevA, z, o, prevC, Tex::Plain),
                    Vertex(prevB, z, o, prevC, Tex::Plain),
                    Vertex(q + w, z, o, c, Tex::Plain),
                    Vertex(q - w, z, o, c, Tex::Plain)
                };
                static const int idx[6] = {0, 1, 2, 1, 2, 3};
                for (int j : idx) spriteScratch_.push_back(v[j]);
            }
            prevA = q + w; prevB = q - w; prevC = c; hasPrev = true;
        }
    }

    for (const auto& s : smoke) quad(s.pos, s.size, s.col, Tex::Smoke);
    if (theme_.rain) drawRain(cam, g);
    size_t split = spriteScratch_.size();

    for (const auto& s : fire) quad(s.pos, s.size, s.col, s.tex);
    for (const auto& tr : tracers) {
        if (spriteScratch_.size() + 6 > kMaxSprites * 6) break;
        V3 wa = tr.w * length(tr.a), wb = tr.w * length(tr.b);
        V3 z{0, 1, 0}; V2 o{0, 0};
        Vertex v[4] = {
            Vertex(tr.a - wa, z, o, tr.col, Tex::Plain),
            Vertex(tr.a + wa, z, o, tr.col, Tex::Plain),
            Vertex(tr.b + wb, z, o, tr.col, Tex::Plain),
            Vertex(tr.b - wb, z, o, tr.col, Tex::Plain)
        };
        static const int idx[6] = {0, 1, 2, 0, 2, 3};
        for (int i : idx) spriteScratch_.push_back(v[i]);
    }

    if (spriteScratch_.empty()) return;
    D3D11_MAPPED_SUBRESOURCE ms{};
    if (SUCCEEDED(ctx_->Map(spriteVB_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) {
        std::memcpy(ms.pData, spriteScratch_.data(), spriteScratch_.size() * sizeof(Vertex));
        ctx_->Unmap(spriteVB_.Get(), 0);
    }

    float shade = theme_.storm ? (0.13f + 0.85f * Game::lightning(rTime)) : (theme_.night ? 0.5f : (theme_.rain ? 0.85f : 1.0f));
    DrawCB d{Mat4::identity(), {shade, shade, shade, 1.0f}, {0.0f, 0.0f, 0.0f, theme_.fogEnd < 7000.0f ? 0.7f : 0.3f}};
    UINT stride = sizeof(Vertex), offset = 0;
    ID3D11Buffer* vb = spriteVB_.Get();
    ctx_->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
    ctx_->OMSetDepthStencilState(depthRead_.Get(), 0);

    if (split > 0) {
        if (SUCCEEDED(ctx_->Map(drawCB_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) {
            std::memcpy(ms.pData, &d, sizeof(DrawCB));
            ctx_->Unmap(drawCB_.Get(), 0);
        }
        ctx_->OMSetBlendState(blendAlpha_.Get(), nullptr, 0xffffffff);
        ctx_->Draw(static_cast<UINT>(split), 0);
    }
    if (spriteScratch_.size() > split) {
        d.k.w = 0.0f;
        d.tint = {1, 1, 1, 1};
        if (SUCCEEDED(ctx_->Map(drawCB_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) {
            std::memcpy(ms.pData, &d, sizeof(DrawCB));
            ctx_->Unmap(drawCB_.Get(), 0);
        }
        ctx_->OMSetBlendState(blendAdd_.Get(), nullptr, 0xffffffff);
        ctx_->Draw(static_cast<UINT>(spriteScratch_.size() - split), static_cast<UINT>(split));
    }
}

void Renderer::compositeHud(ID3D11ShaderResourceView* hudSrv, bool sharp) {
    if (!hudSrv) return;
    FrameCB f{};
    f.zenith = {0, 0, 0, sharp ? 1.0f : 0.0f};
    updateFrameCB(f);

    ID3D11RenderTargetView* bbRTV = backRTV_.Get();
    ctx_->OMSetRenderTargets(1, &bbRTV, nullptr);
    D3D11_VIEWPORT fullVP{0, 0, static_cast<float>(backW_), static_cast<float>(backH_), 0.0f, 1.0f};
    ctx_->RSSetViewports(1, &fullVP);
    ctx_->IASetInputLayout(nullptr);
    ctx_->VSSetShader(screenVS_.Get(), nullptr, 0);
    ctx_->PSSetShader(hudPS_.Get(), nullptr, 0);
    ctx_->OMSetDepthStencilState(depthOff_.Get(), 0);
    ctx_->OMSetBlendState(blendPremul_.Get(), nullptr, 0xffffffff);
    ID3D11SamplerState* samps[3] = {pointSamp_.Get(), fineSamp_.Get(), cloudFineSamp_.Get()};
    ctx_->PSSetSamplers(0, 3, samps);
    ctx_->PSSetShaderResources(0, 1, &hudSrv);
    ctx_->Draw(3, 0);
    ID3D11ShaderResourceView* nullSRV = nullptr;
    ctx_->PSSetShaderResources(0, 1, &nullSRV);
}

void Renderer::present(bool vsync) {
    swapChain_->Present(vsync ? 1 : 0, 0);
}

} // namespace dws

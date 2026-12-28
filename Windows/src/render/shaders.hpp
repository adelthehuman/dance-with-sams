#pragma once

namespace dws {

inline constexpr const char* kShaderSource = R"HLSL(
cbuffer FrameCB : register(b0) {
    column_major float4x4 vp;
    float4 light;    // xyz direction to sun, w = dithering on
    float4 fog;      // rgb, w = vertex wobble on
    float4 range;    // fog start, fog end, low-res width, low-res height
    float4 camRight; // xyz, w = tan(fovx/2)
    float4 camUp;    // xyz, w = tan(fovy/2)
    float4 camFwd;   // xyz, w = time
    float4 zenith;   // rgb, w = sharp look
    float4 cam;      // camera world position, flash in w
    float4 sky;      // cloud cover, stars, sun glow, light level
};

cbuffer DrawCB : register(b1) {
    column_major float4x4 m;
    float4 tint;
    float4 k;        // affine amount, lit, uv scroll, fog amount
};

Texture2DArray<float4> texArr : register(t0);
Texture2D<float4> postTex : register(t0);
SamplerState sPoint : register(s0);
SamplerState sFine : register(s1);
SamplerState sCloudFine : register(s2);

struct VIn {
    float3 p     : POSITION;
    float3 n     : NORMAL;
    float2 uv    : TEXCOORD0;
    float4 c     : COLOR0;
    float  layer : TEXCOORD1;
};

struct VOut {
    float4 pos   : SV_Position;
    float4 col   : COLOR0;
    float2 uv    : TEXCOORD0;
    noperspective float2 uva : TEXCOORD1;
    float  dist  : TEXCOORD2;
    nointerpolation float layer  : TEXCOORD3;
    nointerpolation float affine : TEXCOORD4;
    nointerpolation float fogk   : TEXCOORD5;
};

VOut worldV(VIn i) {
    float4 rel = mul(m, float4(i.p, 1.0));
    float4 p = mul(vp, rel);
    bool still = k.x < 0.5 && (rel.y + cam.y) < 30.0;
    if (p.w > 0.5 && fog.w > 0.5 && !still) {
        float2 g = range.zw * 0.5;
        p.xy = round(p.xy / p.w * g) / g * p.w;
    }
    VOut o;
    o.pos = p;
    float3 n = normalize(mul(m, float4(i.n, 0.0)).xyz);
    float l = lerp(1.0, 0.42 + 0.68 * max(0.0, dot(n, light.xyz)), k.y);
    float4 c = i.c * tint;
    o.col = float4(c.rgb * l * lerp(1.0, sky.w, k.y), c.a);
    o.uv = i.uv + k.z;
    o.uva = o.uv;
    o.dist = length(rel.xyz);
    o.layer = i.layer;
    o.affine = k.x;
    o.fogk = k.w;
    return o;
}

float4 worldF(VOut i) : SV_Target {
    bool sharp = zenith.w > 0.5;
    float layer = floor(i.layer + 0.5);
    float2 uv = lerp(i.uv, i.uva, sharp ? 0.0 : i.affine);
    float4 x = sharp ? texArr.Sample(sFine, float3(uv, layer)) : texArr.Sample(sPoint, float3(uv, layer));
    float soft = 1.0;
    if (sharp && (layer > 10.5 && layer < 12.5)) {
        soft = 1.0 - smoothstep(0.2, 0.5, length(frac(uv) - 0.5));
    } else if (x.a < 0.5) {
        discard;
    }
    float3 tex = lerp(x.rgb, float3(0.5, 0.5, 0.5),
                      smoothstep(sharp ? 4000.0 : 1200.0, sharp ? 11000.0 : 4500.0, i.dist)
                      * i.fogk * (i.layer > 15.5 ? 0.0 : 1.0));
    float3 c = min(i.col.rgb * tex * 2.0, 1.0);
    c = lerp(c, fog.rgb, smoothstep(range.x, range.y, i.dist) * i.fogk);
    return float4(c, i.col.a * soft);
}

struct SOut {
    float4 pos : SV_Position;
    float2 ndc : TEXCOORD0;
};

SOut screenV(uint id : SV_VertexID) {
    float2 p = float2(float((id << 1) & 2), float(id & 2)) * 2.0 - 1.0;
    SOut o;
    o.pos = float4(p, 1.0, 1.0);
    o.ndc = p;
    return o;
}

float4 skyF(SOut i) : SV_Target {
    float3 d = normalize(camFwd.xyz + camRight.xyz * i.ndc.x * camRight.w + camUp.xyz * i.ndc.y * camUp.w);
    float h = clamp(d.y, 0.0, 1.0);
    float3 c = lerp(fog.rgb, zenith.rgb, pow(h, 0.55));
    c += float3(0.07, 0.085, 0.13) * max(-sky.z, 0.0) * smoothstep(-0.01, 0.01, d.y) * (1.0 - 0.5 * h);
    if (d.y > 0.03) {
        float2 uv = d.xz / (d.y + 0.12) * 0.55 + cam.xz * 0.00001 + camFwd.w * 0.0008;
        bool sharp = zenith.w > 0.5;
        float a = (sharp ? texArr.Sample(sCloudFine, float3(uv, 7.0)).r : texArr.Sample(sPoint, float3(uv, 7.0)).r) - sky.x;
        c = lerp(c, lerp(fog.rgb, float3(1.0, 1.0, 1.0), 0.5 * sky.w),
                 (sharp ? smoothstep(0.42, 0.72, a) : step(0.55, a)) * 0.55 * smoothstep(0.03, 0.25, d.y));
    }
    if (sky.y > 0.0 && d.y > 0.02) {
        float2 g = floor(d.xz / (d.y + 0.35) * 85.0);
        float r = frac(sin(dot(g, float2(12.9898, 78.233))) * 43758.5453);
        c += step(0.993, r) * sky.y * smoothstep(0.02, 0.3, d.y) * (0.35 + 0.65 * frac(r * 971.0));
    }
    float sun = dot(d, light.xyz);
    c = lerp(c, float3(1.0, 0.96, 0.8), step(0.9988, sun) * step(0.05, sky.z));
    c += float3(0.35, 0.25, 0.12) * pow(max(sun, 0.0), 40.0) * max(sky.z, 0.0);
    return float4(c, 1.0);
}

float4 postF(SOut i) : SV_Target {
    static const float bayer[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };
    uint tw, th;
    postTex.GetDimensions(tw, th);
    float2 size = float2(tw, th);
    uint2 p = uint2(clamp((float2(i.ndc.x, -i.ndc.y) * 0.5 + 0.5) * size, float2(0.0, 0.0), size - 1.0));
    float3 c = postTex.Load(int3(p, 0)).rgb;
    c = lerp(c, float3(0.9, 0.12, 0.05), max(cam.w, 0.0) * 0.55);
    c = lerp(c, float3(1.0, 0.98, 0.93), max(-cam.w, 0.0));
    if (light.w > 0.5) {
        float d = (bayer[(p.y & 3) * 4 + (p.x & 3)] + 0.5) / 16.0 - 0.5;
        c = floor(clamp(c, 0.0, 1.0) * 31.0 + 0.5 + d) / 31.0;
    }
    return float4(c, 1.0);
}

float4 hudF(SOut i) : SV_Target {
    float2 uv = float2(i.ndc.x, -i.ndc.y) * 0.5 + 0.5;
    bool sharp = zenith.w > 0.5;
    return sharp ? postTex.Sample(sCloudFine, uv) : postTex.Sample(sPoint, uv);
}
)HLSL";

} // namespace dws

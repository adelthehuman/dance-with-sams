/// Compiled at launch. PS1 traits: vertices snap to the low-res pixel grid, texture coordinates are
/// interpolated without perspective, lighting is per vertex, and the output is dithered to 15-bit colour.
let shaderSource = """
#include <metal_stdlib>
using namespace metal;

struct VIn { packed_float3 p; packed_float3 n; packed_float2 uv; packed_float4 c; float layer; };
struct Frame {
    float4x4 vp;
    float4 light;      // xyz direction to sun, w = dithering on
    float4 fog;        // rgb, w = vertex wobble on
    float4 range;      // fog start, fog end, low-res width, low-res height
    float4 right, up, fwd;   // camera basis; right.w = tan(fovx/2), up.w = tan(fovy/2), fwd.w = time
    float4 zenith;     // colour, sharp look
    float4 cam;        // camera world position, flash in w
    float4 sky;        // cloud cover, stars, sun glow, light level
};
struct Draw { float4x4 m; float4 tint; float4 k; };  // k: affine amount, lit, uv scroll, fog amount

struct VOut {
    float4 pos [[position]];
    float4 col;
    float2 uv;
    float2 uva [[center_no_perspective]];
    float dist;
    float layer [[flat]];
    float affine [[flat]];
    float fogk [[flat]];
};

vertex VOut worldV(uint id [[vertex_id]], const device VIn* v [[buffer(0)]],
                   constant Frame& f [[buffer(1)]], constant Draw& d [[buffer(2)]]) {
    VIn i = v[id];
    float4 rel = d.m * float4(float3(i.p), 1);       // relative to the camera
    float4 p = f.vp * rel;
    // PS1 vertex wobble. Land near the waterline, and the water itself, hold still: rounding those
    // corners would drag the shoreline back and forth. Models (affine 1) always wobble.
    bool still = d.k.x < 0.5 && rel.y + f.cam.y < 30.0;
    if (p.w > 0.5 && f.fog.w > 0.5 && !still) {
        float2 g = f.range.zw * 0.5;
        p.xy = round(p.xy / p.w * g) / g * p.w;
    }
    VOut o;
    o.pos = p;
    float3 n = normalize((d.m * float4(float3(i.n), 0)).xyz);
    float l = mix(1.0, 0.42 + 0.68 * max(0.0, dot(n, f.light.xyz)), d.k.y);
    float4 c = float4(i.c) * d.tint;
    o.col = float4(c.rgb * l * mix(1.0, f.sky.w, d.k.y), c.a);
    o.uv = float2(i.uv) + d.k.z;
    o.uva = o.uv;
    o.dist = length(rel.xyz);
    o.layer = i.layer; o.affine = d.k.x; o.fogk = d.k.w;
    return o;
}

fragment float4 worldF(VOut i [[stage_in]], constant Frame& f [[buffer(1)]], texture2d_array<float> t [[texture(0)]]) {
    constexpr sampler s(address::repeat, filter::nearest);
    constexpr sampler fine(address::repeat, filter::linear, mip_filter::linear, max_anisotropy(8));
    bool sharp = f.zenith.w > 0.5;
    uint layer = uint(i.layer + 0.5);
    float2 uv = mix(i.uv, i.uva, sharp ? 0.0 : i.affine);
    float4 x = sharp ? t.sample(fine, uv, layer) : t.sample(s, uv, layer);
    float soft = 1.0;
    if (sharp && (layer == 11 || layer == 12)) soft = 1.0 - smoothstep(0.2, 0.5, length(fract(uv) - 0.5));   // smoke and fire fade at the rim
    else if (x.a < 0.5) discard_fragment();
    float3 tex = mix(x.rgb, float3(0.5), smoothstep(sharp ? 4000.0 : 1200.0, sharp ? 11000.0 : 4500.0, i.dist) * i.fogk * (i.layer > 15.5 ? 0.0 : 1.0));   // lit windows never blur out
    float3 c = min(i.col.rgb * tex * 2.0, 1.0);
    c = mix(c, f.fog.rgb, smoothstep(f.range.x, f.range.y, i.dist) * i.fogk);
    return float4(c, i.col.a * soft);
}

struct SOut { float4 pos [[position]]; float2 ndc; };
vertex SOut screenV(uint id [[vertex_id]]) {
    float2 p = float2(float((id << 1) & 2), float(id & 2)) * 2.0 - 1.0;
    SOut o; o.pos = float4(p, 1, 1); o.ndc = p; return o;
}
fragment float4 skyF(SOut i [[stage_in]], constant Frame& f [[buffer(1)]], texture2d_array<float> t [[texture(0)]]) {
    constexpr sampler s(address::repeat, filter::nearest);
    float3 d = normalize(f.fwd.xyz + f.right.xyz * i.ndc.x * f.right.w + f.up.xyz * i.ndc.y * f.up.w);
    float h = clamp(d.y, 0.0, 1.0);
    float3 c = mix(f.fog.rgb, f.zenith.rgb, pow(h, 0.55));
    // A faint lift for the sky alone, strongest at the horizon, so the ground stays black against it.
    c += float3(0.07, 0.085, 0.13) * max(-f.sky.z, 0.0) * smoothstep(-0.01, 0.01, d.y) * (1.0 - 0.5 * h);
    if (d.y > 0.03) {
        float2 uv = d.xz / (d.y + 0.12) * 0.55 + f.cam.xz * 0.00001 + f.fwd.w * 0.0008;
        constexpr sampler fine(address::repeat, filter::linear);
        bool sharp = f.zenith.w > 0.5;
        float a = (sharp ? t.sample(fine, uv, 7).r : t.sample(s, uv, 7).r) - f.sky.x;
        c = mix(c, mix(f.fog.rgb, float3(1.0), 0.5 * f.sky.w), (sharp ? smoothstep(0.42, 0.72, a) : step(0.55, a)) * 0.55 * smoothstep(0.03, 0.25, d.y));
    }
    if (f.sky.y > 0.0 && d.y > 0.02) {
        float2 g = floor(d.xz / (d.y + 0.35) * 85.0);
        float r = fract(sin(dot(g, float2(12.9898, 78.233))) * 43758.5453);
        c += step(0.993, r) * f.sky.y * smoothstep(0.02, 0.3, d.y) * (0.35 + 0.65 * fract(r * 971.0));
    }
    float sun = dot(d, f.light.xyz);
    c = mix(c, float3(1.0, 0.96, 0.8), step(0.9988, sun) * step(0.05, f.sky.z));
    c += float3(0.35, 0.25, 0.12) * pow(max(sun, 0.0), 40.0) * max(f.sky.z, 0.0);
    return float4(c, 1);
}

fragment float4 postF(SOut i [[stage_in]], constant Frame& f [[buffer(1)]], texture2d<float> t [[texture(0)]]) {
    const float bayer[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };
    float2 size = float2(t.get_width(), t.get_height());
    uint2 p = uint2(clamp((float2(i.ndc.x, -i.ndc.y) * 0.5 + 0.5) * size, float2(0), size - 1));
    float3 c = t.read(p).rgb;
    c = mix(c, float3(0.9, 0.12, 0.05), max(f.cam.w, 0.0) * 0.55);
    c = mix(c, float3(1.0, 0.98, 0.93), max(-f.cam.w, 0.0));     // the big one lights up everything
    // The PS1 GPU added a 4x4 ordered pattern before truncating each channel to 5 bits.
    if (f.light.w > 0.5) {
        float d = (bayer[(p.y & 3) * 4 + (p.x & 3)] + 0.5) / 16.0 - 0.5;
        c = floor(clamp(c, 0.0, 1.0) * 31.0 + 0.5 + d) / 31.0;
    }
    return float4(c, 1);
}
"""

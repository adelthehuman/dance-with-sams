#include "gles_renderer.hpp"
#include "render/textures.hpp"
#include <android/log.h>
#include <algorithm>
#include <cmath>
#include <cstring>

#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "DanceWithSams", __VA_ARGS__)

namespace dws {

namespace {

const char* kWorldVS = R"GLSL(#version 300 es
precision highp float;
layout(location = 0) in vec3 a_p;
layout(location = 1) in vec3 a_n;
layout(location = 2) in vec2 a_uv;
layout(location = 3) in vec4 a_c;
layout(location = 4) in float a_layer;

uniform mat4 u_vp;
uniform vec4 u_light;
uniform vec4 u_fog;
uniform vec4 u_range;
uniform vec4 u_cam;
uniform vec4 u_sky;
uniform mat4 u_m;
uniform vec4 u_tint;
uniform vec4 u_k;

out vec4 v_col;
out vec2 v_uv;
out vec2 v_uva;
out float v_w;
out float v_dist;
flat out float v_layer;
flat out float v_affine;
flat out float v_fogk;

void main() {
    vec4 rel = u_m * vec4(a_p, 1.0);
    vec4 p = u_vp * rel;
    bool still = u_k.x < 0.5 && (rel.y + u_cam.y) < 30.0;
    if (p.w > 0.5 && u_fog.w > 0.5 && !still) {
        vec2 g = u_range.zw * 0.5;
        p.xy = floor(p.xy / p.w * g + 0.5) / g * p.w;
    }
    gl_Position = p;
    vec3 n = normalize((u_m * vec4(a_n, 0.0)).xyz);
    float l = mix(1.0, 0.42 + 0.68 * max(0.0, dot(n, u_light.xyz)), u_k.y);
    vec4 c = a_c * u_tint;
    v_col = vec4(c.rgb * l * mix(1.0, u_sky.w, u_k.y), c.a);
    v_uv = a_uv + u_k.z;
    float w = max(p.w, 0.001);
    v_uva = v_uv * w;
    v_w = w;
    v_dist = length(rel.xyz);
    v_layer = a_layer;
    v_affine = u_k.x;
    v_fogk = u_k.w;
}
)GLSL";

const char* kWorldFS = R"GLSL(#version 300 es
precision highp float;
precision highp sampler2DArray;

in vec4 v_col;
in vec2 v_uv;
in vec2 v_uva;
in float v_w;
in float v_dist;
flat in float v_layer;
flat in float v_affine;
flat in float v_fogk;

uniform vec4 u_fog;
uniform vec4 u_range;
uniform vec4 u_zenith;
uniform sampler2DArray u_texPoint;
uniform sampler2DArray u_texFine;

out vec4 o_col;

void main() {
    bool sharp = u_zenith.w > 0.5;
    float layer = floor(v_layer + 0.5);
    vec2 uva = v_uva / max(v_w, 0.0001);
    vec2 uv = mix(v_uv, uva, sharp ? 0.0 : v_affine);
    vec4 x = sharp ? texture(u_texFine, vec3(uv, layer)) : texture(u_texPoint, vec3(uv, layer));
    float soft = 1.0;
    if (sharp && (layer > 10.5 && layer < 12.5)) {
        soft = 1.0 - smoothstep(0.2, 0.5, length(fract(uv) - 0.5));
    } else if (x.a < 0.5) {
        discard;
    }
    vec3 tex = mix(x.rgb, vec3(0.5),
                   smoothstep(sharp ? 4000.0 : 1200.0, sharp ? 11000.0 : 4500.0, v_dist)
                   * v_fogk * (v_layer > 15.5 ? 0.0 : 1.0));
    vec3 c = min(v_col.rgb * tex * 2.0, 1.0);
    c = mix(c, u_fog.rgb, smoothstep(u_range.x, u_range.y, v_dist) * v_fogk);
    o_col = vec4(c, v_col.a * soft);
}
)GLSL";

const char* kScreenVS = R"GLSL(#version 300 es
precision highp float;
out vec2 v_ndc;
void main() {
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2)) * 2.0 - 1.0;
    gl_Position = vec4(p, 0.9999, 1.0);
    v_ndc = p;
}
)GLSL";

const char* kSkyFS = R"GLSL(#version 300 es
precision highp float;
precision highp sampler2DArray;

in vec2 v_ndc;
uniform vec4 u_light;
uniform vec4 u_fog;
uniform vec4 u_camRight;
uniform vec4 u_camUp;
uniform vec4 u_camFwd;
uniform vec4 u_zenith;
uniform vec4 u_cam;
uniform vec4 u_sky;
uniform sampler2DArray u_texPoint;
uniform sampler2DArray u_texCloud;

out vec4 o_col;

void main() {
    vec3 d = normalize(u_camFwd.xyz + u_camRight.xyz * v_ndc.x * u_camRight.w + u_camUp.xyz * v_ndc.y * u_camUp.w);
    float h = clamp(d.y, 0.0, 1.0);
    vec3 c = mix(u_fog.rgb, u_zenith.rgb, pow(h, 0.55));
    c += vec3(0.07, 0.085, 0.13) * max(-u_sky.z, 0.0) * smoothstep(-0.01, 0.01, d.y) * (1.0 - 0.5 * h);
    if (d.y > 0.03) {
        vec2 uv = d.xz / (d.y + 0.12) * 0.55 + u_cam.xz * 0.00001 + u_camFwd.w * 0.0008;
        bool sharp = u_zenith.w > 0.5;
        float a = (sharp ? texture(u_texCloud, vec3(uv, 7.0)).r : texture(u_texPoint, vec3(uv, 7.0)).r) - u_sky.x;
        c = mix(c, mix(u_fog.rgb, vec3(1.0), 0.5 * u_sky.w),
                (sharp ? smoothstep(0.42, 0.72, a) : step(0.55, a)) * 0.55 * smoothstep(0.03, 0.25, d.y));
    }
    if (u_sky.y > 0.0 && d.y > 0.02) {
        vec2 g = floor(d.xz / (d.y + 0.35) * 85.0);
        float r = fract(sin(dot(g, vec2(12.9898, 78.233))) * 43758.5453);
        c += step(0.993, r) * u_sky.y * smoothstep(0.02, 0.3, d.y) * (0.35 + 0.65 * fract(r * 971.0));
    }
    float sun = dot(d, u_light.xyz);
    c = mix(c, vec3(1.0, 0.96, 0.8), step(0.9988, sun) * step(0.05, u_sky.z));
    c += vec3(0.35, 0.25, 0.12) * pow(max(sun, 0.0), 40.0) * max(u_sky.z, 0.0);
    o_col = vec4(c, 1.0);
}
)GLSL";

const char* kPostFS = R"GLSL(#version 300 es
precision highp float;
in vec2 v_ndc;
uniform vec4 u_light;
uniform vec4 u_cam;
uniform sampler2D u_postTex;
out vec4 o_col;

void main() {
    const float bayer[16] = float[16](
        0.0, 8.0, 2.0, 10.0,
        12.0, 4.0, 14.0, 6.0,
        3.0, 11.0, 1.0, 9.0,
        15.0, 7.0, 13.0, 5.0
    );
    ivec2 sz = textureSize(u_postTex, 0);
    vec2 fsz = vec2(sz);
    ivec2 p = ivec2(clamp((v_ndc * 0.5 + 0.5) * fsz, vec2(0.0), fsz - 1.0));
    vec3 c = texelFetch(u_postTex, p, 0).rgb;
    c = mix(c, vec3(0.9, 0.12, 0.05), max(u_cam.w, 0.0) * 0.55);
    c = mix(c, vec3(1.0), max(-u_cam.w, 0.0));
    if (u_light.w > 0.5) {
        int idx = ((sz.y - 1 - p.y) & 3) * 4 + (p.x & 3);
        float d = (bayer[idx] + 0.5) / 16.0 - 0.5;
        c = floor(clamp(c, 0.0, 1.0) * 31.0 + 0.5 + d) / 31.0;
    }
    o_col = vec4(c, 1.0);
}
)GLSL";

GLuint compileShader(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetShaderInfoLog(s, sizeof(log), nullptr, log);
        LOGE("Shader compile error: %s", log);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

GLuint linkProgram(const char* vs, const char* fs) {
    GLuint v = compileShader(GL_VERTEX_SHADER, vs);
    GLuint f = compileShader(GL_FRAGMENT_SHADER, fs);
    if (!v || !f) return 0;
    GLuint p = glCreateProgram();
    glAttachShader(p, v);
    glAttachShader(p, f);
    glLinkProgram(p);
    glDeleteShader(v);
    glDeleteShader(f);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetProgramInfoLog(p, sizeof(log), nullptr, log);
        LOGE("Program link error: %s", log);
        glDeleteProgram(p);
        return 0;
    }
    return p;
}

void setupVertexAttribs() {
    GLsizei stride = sizeof(Vertex);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(12));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(24));
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(32));
    glEnableVertexAttribArray(4);
    glVertexAttribPointer(4, 1, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(48));
}

} // namespace

GlMesh GlesRenderer::uploadMesh(const Builder& b) {
    GlMesh m;
    if (b.v.empty()) return m;
    glGenVertexArrays(1, &m.vao);
    glGenBuffers(1, &m.vbo);
    glBindVertexArray(m.vao);
    glBindBuffer(GL_ARRAY_BUFFER, m.vbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(b.v.size() * sizeof(Vertex)), b.v.data(), GL_STATIC_DRAW);
    setupVertexAttribs();
    glBindVertexArray(0);
    m.count = static_cast<GLsizei>(b.v.size());
    return m;
}

void GlesRenderer::freeMesh(GlMesh& m) {
    if (m.vbo) glDeleteBuffers(1, &m.vbo);
    if (m.vao) glDeleteVertexArrays(1, &m.vao);
    m = {};
}

void GlesRenderer::freeLevelMeshes() {
    for (auto& c : chunks_) {
        freeMesh(c.ground);
        freeMesh(c.trees);
        freeMesh(c.city);
    }
    chunks_.clear();
    freeMesh(roads_);
    for (auto& p : structures_) {
        freeMesh(p.first);
        freeMesh(p.second);
    }
    structures_.clear();
}

bool GlesRenderer::init() {
    worldProg_ = linkProgram(kWorldVS, kWorldFS);
    skyProg_ = linkProgram(kScreenVS, kSkyFS);
    postProg_ = linkProgram(kScreenVS, kPostFS);
    if (!worldProg_ || !skyProg_ || !postProg_) return false;

    wLoc_.vp       = glGetUniformLocation(worldProg_, "u_vp");
    wLoc_.light    = glGetUniformLocation(worldProg_, "u_light");
    wLoc_.fog      = glGetUniformLocation(worldProg_, "u_fog");
    wLoc_.range    = glGetUniformLocation(worldProg_, "u_range");
    wLoc_.zenith   = glGetUniformLocation(worldProg_, "u_zenith");
    wLoc_.cam      = glGetUniformLocation(worldProg_, "u_cam");
    wLoc_.sky      = glGetUniformLocation(worldProg_, "u_sky");
    wLoc_.m        = glGetUniformLocation(worldProg_, "u_m");
    wLoc_.tint     = glGetUniformLocation(worldProg_, "u_tint");
    wLoc_.k        = glGetUniformLocation(worldProg_, "u_k");
    wLoc_.texPoint = glGetUniformLocation(worldProg_, "u_texPoint");
    wLoc_.texFine  = glGetUniformLocation(worldProg_, "u_texFine");

    sLoc_.light    = glGetUniformLocation(skyProg_, "u_light");
    sLoc_.fog      = glGetUniformLocation(skyProg_, "u_fog");
    sLoc_.camRight = glGetUniformLocation(skyProg_, "u_camRight");
    sLoc_.camUp    = glGetUniformLocation(skyProg_, "u_camUp");
    sLoc_.camFwd   = glGetUniformLocation(skyProg_, "u_camFwd");
    sLoc_.zenith   = glGetUniformLocation(skyProg_, "u_zenith");
    sLoc_.cam      = glGetUniformLocation(skyProg_, "u_cam");
    sLoc_.sky      = glGetUniformLocation(skyProg_, "u_sky");
    sLoc_.texPoint = glGetUniformLocation(skyProg_, "u_texPoint");
    sLoc_.texCloud = glGetUniformLocation(skyProg_, "u_texCloud");

    pLoc_.light    = glGetUniformLocation(postProg_, "u_light");
    pLoc_.cam      = glGetUniformLocation(postProg_, "u_cam");
    pLoc_.postTex  = glGetUniformLocation(postProg_, "u_postTex");

    glGenVertexArrays(1, &emptyVao_);

    auto layers = generateProceduralTextures();
    glGenTextures(1, &texArray_);
    glBindTexture(GL_TEXTURE_2D_ARRAY, texArray_);
    glTexStorage3D(GL_TEXTURE_2D_ARRAY, 7, GL_RGBA8, 64, 64, static_cast<GLsizei>(Tex::Count));
    for (int i = 0; i < static_cast<int>(Tex::Count); ++i) {
        glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, 0, 0, i, 64, 64, 1, GL_RGBA, GL_UNSIGNED_BYTE, layers[i].data());
    }
    glGenerateMipmap(GL_TEXTURE_2D_ARRAY);
    glBindTexture(GL_TEXTURE_2D_ARRAY, 0);

    glGenSamplers(1, &sampPoint_);
    glSamplerParameteri(sampPoint_, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glSamplerParameteri(sampPoint_, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glSamplerParameteri(sampPoint_, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glSamplerParameteri(sampPoint_, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

    glGenSamplers(1, &sampFine_);
    glSamplerParameteri(sampFine_, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glSamplerParameteri(sampFine_, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glSamplerParameteri(sampFine_, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glSamplerParameteri(sampFine_, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

    glGenSamplers(1, &sampCloudFine_);
    glSamplerParameteri(sampCloudFine_, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glSamplerParameteri(sampCloudFine_, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glSamplerParameteri(sampCloudFine_, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glSamplerParameteri(sampCloudFine_, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

    glGenVertexArrays(1, &spriteVao_);
    glGenBuffers(1, &spriteVbo_);
    glBindVertexArray(spriteVao_);
    glBindBuffer(GL_ARRAY_BUFFER, spriteVbo_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(kMaxSprites * 6 * sizeof(Vertex)), nullptr, GL_DYNAMIC_DRAW);
    setupVertexAttribs();
    glBindVertexArray(0);
    spriteScratch_.reserve(kMaxSprites * 6);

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

    glDisable(GL_CULL_FACE);
    glDepthFunc(GL_LEQUAL);
    return true;
}

void GlesRenderer::destroy() {
    freeLevelMeshes();
    freeMesh(ghost_); freeMesh(doorL_); freeMesh(doorR_);
    freeMesh(jet_); freeMesh(wingL_); freeMesh(wingR_); freeMesh(bomb_); freeMesh(missile_);
    freeMesh(samBase_); freeMesh(samDead_); freeMesh(launcher_); freeMesh(dish_);
    freeMesh(shadow_); freeMesh(brakePanel_); freeMesh(gear_); freeMesh(runway_);
    freeMesh(gunBase_); freeMesh(gunBarrels_); freeMesh(plane_);
    if (spriteVbo_) glDeleteBuffers(1, &spriteVbo_);
    if (spriteVao_) glDeleteVertexArrays(1, &spriteVao_);
    if (emptyVao_) glDeleteVertexArrays(1, &emptyVao_);
    if (texArray_) glDeleteTextures(1, &texArray_);
    if (sampPoint_) glDeleteSamplers(1, &sampPoint_);
    if (sampFine_) glDeleteSamplers(1, &sampFine_);
    if (sampCloudFine_) glDeleteSamplers(1, &sampCloudFine_);
    if (colorFbo_) glDeleteFramebuffers(1, &colorFbo_);
    if (colorTex_) glDeleteTextures(1, &colorTex_);
    if (colorDepthRb_) glDeleteRenderbuffers(1, &colorDepthRb_);
    if (msaaFbo_) glDeleteFramebuffers(1, &msaaFbo_);
    if (msaaColorRb_) glDeleteRenderbuffers(1, &msaaColorRb_);
    if (msaaDepthRb_) glDeleteRenderbuffers(1, &msaaDepthRb_);
    if (worldProg_) glDeleteProgram(worldProg_);
    if (skyProg_) glDeleteProgram(skyProg_);
    if (postProg_) glDeleteProgram(postProg_);
    spriteVbo_ = spriteVao_ = emptyVao_ = texArray_ = 0;
    sampPoint_ = sampFine_ = sampCloudFine_ = 0;
    colorFbo_ = colorTex_ = colorDepthRb_ = msaaFbo_ = msaaColorRb_ = msaaDepthRb_ = 0;
    worldProg_ = skyProg_ = postProg_ = 0;
    rtW_ = rtH_ = 0;
}

void GlesRenderer::resize(int width, int height) {
    viewW_ = std::max(1, width);
    viewH_ = std::max(1, height);
}

void GlesRenderer::ensureOffscreen(int w, int h, bool sharp) {
    if (rtW_ == w && rtH_ == h && rtSharp_ == sharp && colorFbo_ != 0) return;
    rtW_ = w; rtH_ = h; rtSharp_ = sharp;

    if (colorFbo_) { glDeleteFramebuffers(1, &colorFbo_); colorFbo_ = 0; }
    if (colorTex_) { glDeleteTextures(1, &colorTex_); colorTex_ = 0; }
    if (colorDepthRb_) { glDeleteRenderbuffers(1, &colorDepthRb_); colorDepthRb_ = 0; }
    if (msaaFbo_) { glDeleteFramebuffers(1, &msaaFbo_); msaaFbo_ = 0; }
    if (msaaColorRb_) { glDeleteRenderbuffers(1, &msaaColorRb_); msaaColorRb_ = 0; }
    if (msaaDepthRb_) { glDeleteRenderbuffers(1, &msaaDepthRb_); msaaDepthRb_ = 0; }

    glGenTextures(1, &colorTex_);
    glBindTexture(GL_TEXTURE_2D, colorTex_);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, w, h);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glGenFramebuffers(1, &colorFbo_);
    glBindFramebuffer(GL_FRAMEBUFFER, colorFbo_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, colorTex_, 0);
    if (!sharp) {
        glGenRenderbuffers(1, &colorDepthRb_);
        glBindRenderbuffer(GL_RENDERBUFFER, colorDepthRb_);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, w, h);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, colorDepthRb_);
    }

    if (sharp) {
        GLint maxSamples = 1;
        glGetIntegerv(GL_MAX_SAMPLES, &maxSamples);
        GLsizei samples = std::min(4, maxSamples);
        glGenFramebuffers(1, &msaaFbo_);
        glBindFramebuffer(GL_FRAMEBUFFER, msaaFbo_);
        glGenRenderbuffers(1, &msaaColorRb_);
        glBindRenderbuffer(GL_RENDERBUFFER, msaaColorRb_);
        glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_RGBA8, w, h);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, msaaColorRb_);
        glGenRenderbuffers(1, &msaaDepthRb_);
        glBindRenderbuffer(GL_RENDERBUFFER, msaaDepthRb_);
        glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_DEPTH_COMPONENT24, w, h);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, msaaDepthRb_);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void GlesRenderer::load(const Game& g) {
    freeLevelMeshes();
    theme_ = Theme::make(g.stage);
    freeMesh(plane_);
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
    chunks_.reserve(built.size());
    for (const auto& cb : built) {
        GlChunk gc;
        gc.ground = uploadMesh(cb.ground);
        gc.trees = uploadMesh(cb.trees);
        gc.city = uploadMesh(cb.city);
        gc.center = cb.center;
        gc.radius = cb.radius;
        chunks_.push_back(gc);
    }
    roads_ = uploadMesh(buildRoadsGeometry(g.terrain, theme_, lanes));

    structures_.reserve(g.structures.size());
    for (const auto& s : g.structures) {
        structures_.emplace_back(uploadMesh(Models::structure(s)), uploadMesh(Models::rubble(s)));
    }
}

void GlesRenderer::put(const GlMesh& m, const V3& p, const Camera& cam, const std::optional<Quat>& r,
                       const V4& tint, const V4& k, float scale) {
    if (m.count == 0 || m.vao == 0) return;
    Mat4 mat = r.has_value() ? Mat4::fromQuat(*r) : Mat4::identity();
    for (int c = 0; c < 3; ++c) mat.c[c] *= scale;
    mat.c[3] = V4(p - cam.pos, 1.0f);
    glUniformMatrix4fv(wLoc_.m, 1, GL_FALSE, &mat.c[0].x);
    glUniform4f(wLoc_.tint, tint.x, tint.y, tint.z, tint.w);
    glUniform4f(wLoc_.k, k.x, k.y, k.z, k.w);
    glBindVertexArray(m.vao);
    glDrawArrays(GL_TRIANGLES, 0, m.count);
}

void GlesRenderer::putJet(const Game& g, const V3& p, const Quat& r, float sweep, const Camera& cam, bool isReplay, float scale) {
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

void GlesRenderer::draw(const Game& g, const Camera& cam, bool firstPerson, bool dither, bool wobble,
                        bool sharp, const ReplayView* replay) {
    int h = sharp ? std::min(kSharpLines, std::max(kLines, viewH_)) : kLines;
    int w = std::max(1, static_cast<int>(std::round(static_cast<float>(h) * cam.aspect)));
    ensureOffscreen(w, h, sharp);

    float cycle = std::fmod(g.time + 3.0f, 11.3f);
    float bolt = theme_.storm ? (replay == nullptr ? Game::lightning(g.time) : 0.0f)
               : (theme_.rain && replay == nullptr && (cycle < 0.09f || (cycle > 0.16f && cycle < 0.3f)) ? 1.0f : 0.0f);
    float nearP = replay == nullptr ? 1.5f : 20.0f;
    float farP = replay == nullptr ? 16000.0f : 90000.0f;
    float fogStart = replay == nullptr ? theme_.fogStart : 45000.0f;
    float fogEnd = replay == nullptr ? theme_.fogEnd : 90000.0f;

    Mat4 proj(
        {1.0f / (cam.tanY * cam.aspect), 0, 0, 0},
        {0, 1.0f / cam.tanY, 0, 0},
        {0, 0, (farP + nearP) / (nearP - farP), -1.0f},
        {0, 0, (2.0f * nearP * farP) / (nearP - farP), 0}
    );
    Mat4 vp = proj * Mat4::fromQuat(cam.rot.inverse());
    V3 right = cam.rot.act({1, 0, 0});
    V3 up = cam.rot.act({0, 1, 0});
    V3 fwd = cam.rot.act({0, 0, -1});

    bool useDither = dither && !sharp;
    bool useWobble = wobble && !sharp;
    V3 fogCol = theme_.fog + (theme_.storm ? V3{0.4f, 0.44f, 0.58f} : V3::splat(0.35f)) * bolt;
    float lightLvl = (replay == nullptr ? theme_.light : std::max(theme_.light, 0.95f)) + bolt * 0.9f;
    float flashVal = (replay == nullptr)
        ? (g.flash > 0.02f ? -std::min(1.0f, g.flash * 1.3f) : g.hitFlash)
        : 0.0f;

    glBindFramebuffer(GL_FRAMEBUFFER, sharp ? msaaFbo_ : colorFbo_);
    glViewport(0, 0, w, h);
    glDepthMask(GL_TRUE);
    glClearDepthf(1.0f);
    glClear(GL_DEPTH_BUFFER_BIT);

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D_ARRAY, texArray_);
    glBindSampler(0, sampPoint_);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D_ARRAY, texArray_);
    glBindSampler(1, sampFine_);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D_ARRAY, texArray_);
    glBindSampler(2, sampCloudFine_);

    // Sky pass
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glUseProgram(skyProg_);
    glUniform4f(sLoc_.light, theme_.sun.x, theme_.sun.y, theme_.sun.z, useDither ? 1.0f : 0.0f);
    glUniform4f(sLoc_.fog, fogCol.x, fogCol.y, fogCol.z, useWobble ? 1.0f : 0.0f);
    glUniform4f(sLoc_.camRight, right.x, right.y, right.z, cam.tanY * cam.aspect);
    glUniform4f(sLoc_.camUp, up.x, up.y, up.z, cam.tanY);
    glUniform4f(sLoc_.camFwd, fwd.x, fwd.y, fwd.z, g.time);
    glUniform4f(sLoc_.zenith, theme_.zenith.x, theme_.zenith.y, theme_.zenith.z, sharp ? 1.0f : 0.0f);
    glUniform4f(sLoc_.cam, cam.pos.x, cam.pos.y, cam.pos.z, flashVal);
    glUniform4f(sLoc_.sky, theme_.cover, theme_.stars, theme_.glow, lightLvl);
    glUniform1i(sLoc_.texPoint, 0);
    glUniform1i(sLoc_.texCloud, 2);
    glBindVertexArray(emptyVao_);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    // World pass
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glUseProgram(worldProg_);
    glUniformMatrix4fv(wLoc_.vp, 1, GL_FALSE, &vp.c[0].x);
    glUniform4f(wLoc_.light, theme_.sun.x, theme_.sun.y, theme_.sun.z, useDither ? 1.0f : 0.0f);
    glUniform4f(wLoc_.fog, fogCol.x, fogCol.y, fogCol.z, useWobble ? 1.0f : 0.0f);
    glUniform4f(wLoc_.range, fogStart, fogEnd, static_cast<float>(w), static_cast<float>(h));
    glUniform4f(wLoc_.zenith, theme_.zenith.x, theme_.zenith.y, theme_.zenith.z, sharp ? 1.0f : 0.0f);
    glUniform4f(wLoc_.cam, cam.pos.x, cam.pos.y, cam.pos.z, flashVal);
    glUniform4f(wLoc_.sky, theme_.cover, theme_.stars, theme_.glow, lightLvl);
    glUniform1i(wLoc_.texPoint, 0);
    glUniform1i(wLoc_.texFine, 1);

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
    float waterScroll = theme_.plane == Tex::Water ? std::fmod(g.time * 0.02f, 1.0f) : 0.0f;
    put(plane_, planePos, cam, std::nullopt, V4(theme_.water * streets, 1.0f), {0.2f, 1.0f, waterScroll, 1.0f}, replay == nullptr ? 1.0f : 5.0f);

    if (roads_.count > 0) {
        glDepthMask(GL_FALSE);
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(-2.0f, -24.0f);
        put(roads_, {}, cam, std::nullopt, {1, 1, 1, 1}, {0.2f, 1.0f, 0.0f, 1.0f});
        glDisable(GL_POLYGON_OFFSET_FILL);
        glDepthMask(GL_TRUE);
    }

    if (!g.survival && flatLength(Airbase::center() - cam.pos) < fogEnd + 2000.0f) {
        glDepthMask(GL_FALSE);
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(-2.0f, -48.0f);
        put(runway_, Airbase::center(), cam, std::nullopt, {1, 1, 1, 1}, {0.2f, 1.0f, 0.0f, 1.0f});
        glDisable(GL_POLYGON_OFFSET_FILL);
        glDepthMask(GL_TRUE);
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
            put(missile_, m->pos, cam, Quat::fromTo({0, 0, -1}, normalize(m->vel)), {1, 1, 1, 1}, {1, 1, 0, 1}, 1.4f);
        }
        for (const auto& b : g.bombs) {
            put(b.nuclear ? missile_ : bomb_, b.pos, cam, Quat::fromTo({0, 0, -1}, normalize(b.vel)), {1, 1, 1, 1}, {1, 1, 0, 1}, b.nuclear ? 1.6f : 1.5f);
        }
        if (g.jet.alive) {
            if (!firstPerson) {
                if (g.jet.gear > 0.02f) {
                    put(gear_, g.jet.pos + g.jet.up() * ((1.0f - g.jet.gear) * 1.5f), cam, g.jet.rot);
                }
                putJet(g, g.jet.pos, g.jet.rot, g.jet.sweep, cam, false);
                if (g.jet.brake > 0.03f) {
                    Quat hinge = Quat::fromAngleAxis(-0.95f * g.jet.brake, xAxis);
                    for (float s : {-1.0f, 1.0f}) {
                        put(brakePanel_, g.jet.pos + g.jet.rot.act({s * 0.55f, 0.42f, 4.4f}), cam, g.jet.rot * hinge);
                    }
                }
                static const V3 slots[8] = {
                    {2.35f, -0.35f, 1.9f}, {-2.35f, -0.35f, 1.9f}, {2.35f, -0.35f, -0.6f}, {-2.35f, -0.35f, -0.6f},
                    {0.42f, -0.6f, 3.2f}, {-0.42f, -0.6f, 3.2f}, {0.42f, -0.6f, 0.0f}, {-0.42f, -0.6f, 0.0f}
                };
                if (airframeHasBay(g.jet.kind)) {
                    if (g.bay > 0.1f && g.bombsLeft > 0) {
                        put(g.strikeOn() ? missile_ : bomb_, g.jet.pos + g.jet.rot.act({0.0f, -0.5f - g.bay * 0.35f, 0.4f}), cam, g.jet.rot,
                            {1, 1, 1, 1}, {1, 1, 0, 1}, g.strikeOn() ? 0.75f : 1.0f);
                    }
                } else if (g.strikeOn()) {
                    if (g.bombsLeft > 0) {
                        put(missile_, g.jet.pos + g.jet.rot.act({0.0f, -0.95f, 1.2f}), cam, g.jet.rot, {1, 1, 1, 1}, {1, 1, 0, 1}, 1.25f);
                    }
                } else {
                    for (int k = 0; k < std::min(g.bombsLeft, 8); ++k) {
                        put(bomb_, g.jet.pos + g.jet.rot.act(slots[k]), cam, g.jet.rot);
                    }
                }
            }
            float ground = g.terrain.surface(g.jet.pos);
            float agl = g.jet.pos.y - ground;
            if (agl < 600.0f && !g.attract) {
                glEnable(GL_BLEND);
                glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE);
                glDepthMask(GL_FALSE);
                V3 n = g.terrain.normal(g.jet.pos.x, g.jet.pos.z);
                put(shadow_, {g.jet.pos.x, ground + 1.0f + agl * 0.004f, g.jet.pos.z}, cam,
                    Quat::fromTo(yAxis, n) * Quat::fromAngleAxis(-g.jet.heading(), yAxis),
                    {1, 1, 1, 0.5f * (1.0f - agl / 700.0f)}, {0, 0, 0, 0}, 1.0f + agl * 0.002f);
            }
        }
        drawSprites(g, cam, right, up, firstPerson);
    }

    if (sharp) {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, msaaFbo_);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, colorFbo_);
        glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    }

    // Post pass onto default framebuffer
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, viewW_, viewH_);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glUseProgram(postProg_);
    glUniform4f(pLoc_.light, theme_.sun.x, theme_.sun.y, theme_.sun.z, useDither ? 1.0f : 0.0f);
    glUniform4f(pLoc_.cam, cam.pos.x, cam.pos.y, cam.pos.z, flashVal);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, colorTex_);
    glBindSampler(0, 0);
    glUniform1i(pLoc_.postTex, 0);
    glBindVertexArray(emptyVao_);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
}

void GlesRenderer::drawRain(const Camera& cam, const Game& g) {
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
    for (int k = 0; k < 240; ++k) {
        V3 o = V3{seed.f(0, box), seed.f(0, box), seed.f(0, box)} + fall * g.time - cam.pos;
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

void GlesRenderer::drawReplaySprites(const ReplayView& r, const Game& g, const Camera& cam, const V3& right, const V3& up) {
    spriteScratch_.clear();
    const V3 z{0, 1, 0};
    const V2 o{0, 0};
    auto four = [&](const V3& a, const V3& b, const V3& c, const V3& d, const V4& k, Tex t = Tex::Plain, bool useUV = false) {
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
    glBindVertexArray(spriteVao_);
    glBindBuffer(GL_ARRAY_BUFFER, spriteVbo_);
    glBufferSubData(GL_ARRAY_BUFFER, 0, static_cast<GLsizeiptr>(spriteScratch_.size() * sizeof(Vertex)), spriteScratch_.data());

    Mat4 id = Mat4::identity();
    glUniformMatrix4fv(wLoc_.m, 1, GL_FALSE, &id.c[0].x);
    glUniform4f(wLoc_.tint, 1, 1, 1, 1);
    glUniform4f(wLoc_.k, 0, 0, 0, 0);
    glDepthMask(GL_FALSE);
    glEnable(GL_BLEND);
    if (split > 0) {
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE);
        glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(split));
    }
    if (spriteScratch_.size() > split) {
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE, GL_ONE, GL_ONE);
        glDrawArrays(GL_TRIANGLES, static_cast<GLint>(split), static_cast<GLsizei>(spriteScratch_.size() - split));
    }
    glDepthMask(GL_TRUE);
}

void GlesRenderer::drawSprites(const Game& g, const Camera& cam, const V3& r, const V3& u, bool fp) {
    struct SmokeItem { float dist; V3 pos; float size; V4 col; };
    struct FireItem { V3 pos; float size; V4 col; Tex tex; };
    struct TracerItem { V3 a, b, w; V4 col; };

    std::vector<SmokeItem> smoke;
    std::vector<FireItem> fire;
    std::vector<TracerItem> tracers;

    for (const auto& p : g.particles) {
        float f = p.life / p.maxLife;
        V4 c = p.color;
        switch (p.look) {
            case Particle::Look::Smoke: {
                float d = distance(p.pos, cam.pos);
                c.w *= std::min(1.0f, f * 1.6f);
                smoke.push_back({d, p.pos, std::max(p.size, d * 0.0042f), c});
                break;
            }
            case Particle::Look::Fire:
                c.w = std::min(1.0f, f * 1.5f);
                fire.push_back({p.pos, p.size, c, Tex::Fire});
                break;
            case Particle::Look::Spark:
                c.w = f;
                fire.push_back({p.pos, p.size, c, Tex::Plain});
                break;
        }
    }

    float flick = 0.85f + 0.3f * std::fabs(std::sin(g.time * 47.0f));
    for (const auto& m : g.missiles) {
        if (!m->burning()) continue;
        float s = std::max(2.4f, distance(m->pos, cam.pos) * 0.007f) * flick;
        fire.push_back({m->pos - normalize(m->vel) * 4.5f, s, {1.0f, 0.8f, 0.45f, 1.0f}, Tex::Fire});
    }
    for (const auto& b : g.bombs) {
        if (!b.nuclear || b.age <= 0.45f) continue;
        fire.push_back({b.pos - normalize(b.vel) * 5.5f, std::max(3.4f, distance(b.pos, cam.pos) * 0.009f) * flick,
                        {1.0f, 0.85f, 0.55f, 1.0f}, Tex::Fire});
    }
    if (g.jet.alive && !fp) {
        bool ab = g.jet.afterburner();
        bool isGhost = (g.jet.kind == Airframe::Ghost);
        V3 back = -g.jet.fwd();
        V3 tail = g.jet.pos + back * (isGhost ? 8.5f : 8.1f);
        for (float s : {-1.0f, 1.0f}) {
            V3 noz = tail + g.jet.right() * (s * (isGhost ? 0.75f : 1.45f)) + g.jet.up() * (isGhost ? 0.04f : -0.16f);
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
        V3 q = t.pos - cam.pos;
        V3 back = q - t.vel * std::min(t.age, 0.05f);
        V3 side = cross(back - q, q);
        float l = length(side);
        if (l <= 1e-3f) continue;
        tracers.push_back({q, back, side / l * 0.0019f, t.orange ? V4{1, 0.5f, 0.1f, 1} : V4{1, 0.9f, 0.3f, 1}});
    }
    if (theme_.storm && g.bolt.has_value() && Game::lightning(g.time) > 0.1f) {
        const auto& s = *g.bolt;
        RNG k(s.id * 977 + 3);
        for (int i = 0; i < 6; ++i) (void)k.next();
        V3 p = s.top;
        float ground = g.terrain.surface(p);
        V4 c{0.8f, 0.86f, 1.0f, Game::lightning(g.time)};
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
        float t = g.time - s.born;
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

    // Shockwaves
    for (const auto& s : g.shocks) {
        if (g.time - s.born >= s.life()) continue;
        float age = std::max(0.0f, g.time - s.born) / s.life();
        float R = s.radius(g.time);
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
            float age = g.time - p.born;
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
    glBindVertexArray(spriteVao_);
    glBindBuffer(GL_ARRAY_BUFFER, spriteVbo_);
    glBufferSubData(GL_ARRAY_BUFFER, 0, static_cast<GLsizeiptr>(spriteScratch_.size() * sizeof(Vertex)), spriteScratch_.data());

    Mat4 id = Mat4::identity();
    glUniformMatrix4fv(wLoc_.m, 1, GL_FALSE, &id.c[0].x);
    glDepthMask(GL_FALSE);
    glEnable(GL_BLEND);

    float shade = theme_.storm ? (0.13f + 0.85f * Game::lightning(g.time)) : (theme_.night ? 0.5f : (theme_.rain ? 0.85f : 1.0f));
    if (split > 0) {
        glUniform4f(wLoc_.tint, shade, shade, shade, 1.0f);
        glUniform4f(wLoc_.k, 0.0f, 0.0f, 0.0f, theme_.fogEnd < 7000.0f ? 0.7f : 0.3f);
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE);
        glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(split));
    }
    if (spriteScratch_.size() > split) {
        glUniform4f(wLoc_.tint, 1.0f, 1.0f, 1.0f, 1.0f);
        glUniform4f(wLoc_.k, 0.0f, 0.0f, 0.0f, 0.0f);
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE, GL_ONE, GL_ONE);
        glDrawArrays(GL_TRIANGLES, static_cast<GLint>(split), static_cast<GLsizei>(spriteScratch_.size() - split));
    }
    glDepthMask(GL_TRUE);
}

} // namespace dws

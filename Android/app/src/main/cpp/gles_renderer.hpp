#pragma once

#include <GLES3/gl3.h>
#include <vector>
#include <optional>
#include <utility>
#include "core/math.hpp"
#include "core/game.hpp"
#include "render/meshes.hpp"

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

struct GlMesh {
    GLuint vao = 0;
    GLuint vbo = 0;
    GLsizei count = 0;
};

struct GlChunk {
    GlMesh ground;
    GlMesh trees;
    GlMesh city;
    V3 center;
    float radius = 0.0f;
};

class GlesRenderer {
public:
    static constexpr int kLines = 240;
    static constexpr int kSharpLines = 1440;
    static constexpr int kMaxSprites = 16000;

    bool init();
    void destroy();
    void resize(int width, int height);
    void load(const Game& g);
    void draw(const Game& g, const Camera& cam, bool firstPerson, bool dither, bool wobble,
              bool sharp, const ReplayView* replay = nullptr);

private:
    int viewW_ = 1280, viewH_ = 720;
    int rtW_ = 0, rtH_ = 0;
    bool rtSharp_ = false;

    GLuint worldProg_ = 0, skyProg_ = 0, postProg_ = 0;
    GLuint emptyVao_ = 0;
    GLuint texArray_ = 0;
    GLuint sampPoint_ = 0, sampFine_ = 0, sampCloudFine_ = 0;

    GLuint colorFbo_ = 0, colorTex_ = 0, colorDepthRb_ = 0;
    GLuint msaaFbo_ = 0, msaaColorRb_ = 0, msaaDepthRb_ = 0;

    GLuint spriteVao_ = 0, spriteVbo_ = 0;
    std::vector<Vertex> spriteScratch_;

    struct WorldLocs {
        GLint vp, light, fog, range, zenith, cam, sky, m, tint, k, texPoint, texFine;
    } wLoc_{};
    struct SkyLocs {
        GLint light, fog, camRight, camUp, camFwd, zenith, cam, sky, texPoint, texCloud;
    } sLoc_{};
    struct PostLocs {
        GLint light, cam, postTex;
    } pLoc_{};

    GlMesh ghost_, doorL_, doorR_;
    GlMesh jet_, wingL_, wingR_, bomb_, missile_, samBase_, samDead_, launcher_, dish_;
    GlMesh shadow_, brakePanel_, gear_, runway_, roads_, gunBase_, gunBarrels_, plane_;
    std::vector<GlChunk> chunks_;
    std::vector<std::pair<GlMesh, GlMesh>> structures_;
    Theme theme_;

    GlMesh uploadMesh(const Builder& b);
    void freeMesh(GlMesh& m);
    void freeLevelMeshes();
    void ensureOffscreen(int w, int h, bool sharp);

    void put(const GlMesh& m, const V3& p, const Camera& cam, const std::optional<Quat>& r = std::nullopt,
             const V4& tint = {1, 1, 1, 1}, const V4& k = {1, 1, 0, 1}, float scale = 1.0f);
    void putJet(const Game& g, const V3& p, const Quat& r, float sweep, const Camera& cam, bool isReplay, float scale = 1.0f);
    void drawSprites(const Game& g, const Camera& cam, const V3& right, const V3& up, bool fp);
    void drawRain(const Camera& cam, const Game& g);
    void drawReplaySprites(const ReplayView& r, const Game& g, const Camera& cam, const V3& right, const V3& up);
};

} // namespace dws

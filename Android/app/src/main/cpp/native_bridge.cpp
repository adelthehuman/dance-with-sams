#include <jni.h>
#include <memory>
#include <mutex>
#include <vector>
#include <string>
#include <array>
#include <random>
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "core/game.hpp"
#include "gles_renderer.hpp"
#include "aaudio_synth.hpp"

using namespace dws;

namespace {

struct EngineState {
    std::mutex mtx;
    std::unique_ptr<Game> game;
    GlesRenderer renderer;
    AAudioSynth audio;
    bool glReady = false;
    bool needsLoad = true;
    int viewW = 1280, viewH = 720;

    Camera lastCam;
    Quat camRot = Quat::identity();
    std::optional<V3> deathCam;
    std::array<const Missile*, AAudioSynth::kVoices> hissing{};
    std::mt19937 shakeRng{12345};

    // Replay state
    static constexpr float kReplaySpeeds[5] = {1.0f, 5.0f, 10.0f, 20.0f, 40.0f};
    bool replayOpen = false;
    float replayTime = 0.0f;
    bool replayPlaying = true;
    float replaySpeed = 5.0f;
    bool replayFollow = true;
    float replayYaw = 0.7f, replayPitch = 0.62f, replayZoom = 1.0f;
    bool replayTouched = false;
    V3 replayCenter{}, replayFocus{};
    float replayRadius = 5000.0f;

    EngineState() {
        game = std::make_unique<Game>(1, 0, Difficulty::Medium);
        game->attract = true;
        camRot = game->jet.rot;
    }

    float replayLength() const { return game ? std::max(1.0f, game->log.length) : 1.0f; }

    Camera buildCamera(const Game& g, float dt, bool fp, bool playing, float aspect) {
        Camera c;
        c.aspect = aspect;
        const Aircraft& j = g.jet;
        if (g.attract) {
            float a = g.time * 0.12f;
            V3 off{std::cos(a) * 30.0f, 7.0f + 4.0f * std::sin(a * 0.7f), std::sin(a) * 30.0f};
            c.pos = j.pos + off;
            c.rot = Quat::fromAngleAxis(0.36f, {0, 1, 0}) * Camera::look(-off);
            c.tanY = 0.42f;
            return c;
        }
        if (fp) {
            c.rot = j.rot;
            c.pos = j.pos + j.fwd() * 3.2f + j.up() * 1.3f;
            c.tanY = std::tan(0.5f * 52.0f * kPi / 180.0f);
            camRot = j.rot;
        } else if (j.alive) {
            camRot = slerp(camRot, j.rot, 1.0f - std::exp(-dt * 5.5f)).normalized();
            c.rot = camRot;
            c.tanY = std::tan(0.5f * (56.0f + 8.0f * std::max(0.0f, j.engine - 0.8f) * 5.0f) * kPi / 180.0f);
            c.pos = j.pos - camRot.act({0, 0, -1}) * 24.0f + camRot.act({0, 1, 0}) * 8.6f;
        } else {
            if (!deathCam.has_value()) {
                deathCam = j.pos - normalize(j.vel) * 90.0f + V3{0, 45.0f, 0};
            }
            c.pos = *deathCam;
            c.rot = Camera::look(j.pos - c.pos);
            c.tanY = 0.5f;
        }
        c.pos.y = std::max(c.pos.y, g.terrain.surface(c.pos) + 2.5f);
        float s = g.shake * g.shake * 0.05f;
        if (s > 0.0f && playing) {
            std::uniform_real_distribution<float> dist(-s, s);
            c.rot = c.rot * Quat::fromAngleAxis(dist(shakeRng), {1, 0, 0})
                          * Quat::fromAngleAxis(dist(shakeRng), {0, 0, 1});
        }
        return c;
    }

    Camera buildReplayCamera(float aspect) const {
        Camera c;
        c.aspect = aspect;
        c.tanY = 0.42f;
        float dist = (replayFollow ? 3200.0f : replayRadius * 2.3f) / replayZoom;
        V3 off{std::sin(replayYaw) * std::cos(replayPitch), std::sin(replayPitch), std::cos(replayYaw) * std::cos(replayPitch)};
        c.pos = replayFocus + off * dist;
        c.pos.y = std::max(c.pos.y, game->terrain.surface(c.pos) + 60.0f);
        c.rot = Camera::look(replayFocus - c.pos);
        return c;
    }

    int handleEvents(Game& g) {
        int haptics = 0;
        for (const auto& e : g.events) {
            switch (e.kind) {
                case GameEvent::Kind::BombAway:  audio.click(); haptics |= 4; break;
                case GameEvent::Kind::NoBombs:   g.say("NO BOMBS LEFT", 1.5f); break;
                case GameEvent::Kind::Explosion: audio.boom(e.value); break;
                case GameEvent::Kind::Hit:
                case GameEvent::Kind::Crash:     haptics |= 8; break;
                case GameEvent::Kind::Chaff:     audio.click(); haptics |= 2; break;
                case GameEvent::Kind::Touchdown: audio.boom(0.25f); haptics |= 8; break;
                case GameEvent::Kind::Serviced:  audio.click(); break;
                default: break;
            }
        }
        g.events.clear();
        return haptics;
    }

    void updateSound(const Game& g) {
        if (g.attract || !g.jet.alive) {
            audio.silence();
            hissing.fill(nullptr);
            return;
        }
        audio.rain.store(g.stage.sky == Sky::Rain ? 1.0f : (g.stage.sky == Sky::Storm ? 1.7f : 0.0f), std::memory_order_relaxed);
        audio.engineLevel.store(0.35f + g.jet.engine * 0.65f, std::memory_order_relaxed);
        audio.afterburner.store(g.jet.afterburner() ? 1.0f : 0.0f, std::memory_order_relaxed);

        std::vector<const Missile*> sorted;
        sorted.reserve(g.missiles.size());
        for (const auto& m : g.missiles) sorted.push_back(m.get());
        std::sort(sorted.begin(), sorted.end(), [&](const Missile* x, const Missile* y) {
            return distance(x->pos, g.jet.pos) < distance(y->pos, g.jet.pos);
        });
        if (sorted.size() > static_cast<size_t>(AAudioSynth::kVoices)) sorted.resize(AAudioSynth::kVoices);

        for (auto& slot : hissing) {
            if (slot && std::find(sorted.begin(), sorted.end(), slot) == sorted.end()) slot = nullptr;
        }
        for (const Missile* m : sorted) {
            if (std::find(hissing.begin(), hissing.end(), m) == hissing.end()) {
                for (auto& slot : hissing) if (!slot) { slot = m; break; }
            }
        }
        for (int i = 0; i < AAudioSynth::kVoices; ++i) {
            if (hissing[i]) {
                auto h = Acoustics::hiss(*hissing[i], g.jet);
                audio.setHiss(i, h.level, h.pitch);
            } else {
                audio.setHiss(i, 0.0f, 1.0f);
            }
        }

        AAudioSynth::Tone tone = AAudioSynth::Tone::None;
        if (g.outcome.has_value()) tone = AAudioSynth::Tone::None;
        else if (g.groundWarning()) tone = AAudioSynth::Tone::PullUp;
        else if (!g.inbound().empty()) tone = AAudioSynth::Tone::Launch;
        else {
            for (const auto& s : g.sams) {
                if (s->alive() && s->state != SAMSite::State::Search) { tone = AAudioSynth::Tone::Tracked; break; }
            }
        }
        audio.tone.store(static_cast<int>(tone), std::memory_order_relaxed);
    }
};

EngineState& engine() {
    static EngineState s;
    return s;
}

} // namespace

extern "C" {

JNIEXPORT void JNICALL Java_com_dancewithsams_game_NativeEngine_surfaceCreated(JNIEnv*, jclass) {
    auto& e = engine();
    std::lock_guard<std::mutex> lk(e.mtx);
    e.renderer.destroy();
    e.glReady = e.renderer.init();
    e.needsLoad = true;
}

JNIEXPORT void JNICALL Java_com_dancewithsams_game_NativeEngine_surfaceChanged(JNIEnv*, jclass, jint w, jint h) {
    auto& e = engine();
    std::lock_guard<std::mutex> lk(e.mtx);
    e.viewW = std::max(1, static_cast<int>(w));
    e.viewH = std::max(1, static_cast<int>(h));
    if (e.glReady) e.renderer.resize(e.viewW, e.viewH);
}

JNIEXPORT void JNICALL Java_com_dancewithsams_game_NativeEngine_audioStart(JNIEnv*, jclass) {
    engine().audio.start();
}

JNIEXPORT void JNICALL Java_com_dancewithsams_game_NativeEngine_audioStop(JNIEnv*, jclass) {
    engine().audio.stop();
}

JNIEXPORT void JNICALL Java_com_dancewithsams_game_NativeEngine_audioSetMuted(JNIEnv*, jclass, jboolean muted) {
    engine().audio.muted.store(muted == JNI_TRUE, std::memory_order_relaxed);
}

JNIEXPORT void JNICALL Java_com_dancewithsams_game_NativeEngine_audioSilence(JNIEnv*, jclass) {
    engine().audio.silence();
}

JNIEXPORT void JNICALL Java_com_dancewithsams_game_NativeEngine_audioBoom(JNIEnv*, jclass, jfloat v) {
    engine().audio.boom(v);
}

JNIEXPORT void JNICALL Java_com_dancewithsams_game_NativeEngine_loadGame(JNIEnv*, jclass, jint sortie, jint layout, jint diff, jboolean attract) {
    auto& e = engine();
    std::lock_guard<std::mutex> lk(e.mtx);
    auto d = static_cast<Difficulty>(std::min(std::max(static_cast<int>(diff), 0), 3));
    e.game = std::make_unique<Game>(sortie, layout, d);
    e.game->attract = (attract == JNI_TRUE);
    e.deathCam.reset();
    e.camRot = e.game->jet.rot;
    e.hissing.fill(nullptr);
    e.replayOpen = false;
    e.needsLoad = true;
}

JNIEXPORT void JNICALL Java_com_dancewithsams_game_NativeEngine_setInput(JNIEnv*, jclass, jfloat roll, jfloat pitch, jfloat throttle, jfloat rudder) {
    auto& e = engine();
    std::lock_guard<std::mutex> lk(e.mtx);
    if (e.game) {
        e.game->input = {roll, pitch, throttle, rudder};
    }
}

JNIEXPORT void JNICALL Java_com_dancewithsams_game_NativeEngine_dropBomb(JNIEnv*, jclass) {
    auto& e = engine();
    std::lock_guard<std::mutex> lk(e.mtx);
    if (e.game) e.game->dropBomb();
}

JNIEXPORT void JNICALL Java_com_dancewithsams_game_NativeEngine_releaseChaff(JNIEnv*, jclass) {
    auto& e = engine();
    std::lock_guard<std::mutex> lk(e.mtx);
    if (e.game) e.game->releaseChaff();
}

JNIEXPORT void JNICALL Java_com_dancewithsams_game_NativeEngine_clearHitFlash(JNIEnv*, jclass) {
    auto& e = engine();
    std::lock_guard<std::mutex> lk(e.mtx);
    if (e.game) e.game->hitFlash = 0.0f;
}

JNIEXPORT jint JNICALL Java_com_dancewithsams_game_NativeEngine_stepAndRender(
    JNIEnv*, jclass, jfloat dt, jboolean playing, jboolean menu,
    jboolean firstPerson, jboolean dither, jboolean wobble, jboolean sharp, jboolean replayMode) {
    auto& e = engine();
    std::lock_guard<std::mutex> lk(e.mtx);
    if (!e.glReady || !e.game) return 0;
    if (e.needsLoad) {
        e.renderer.load(*e.game);
        e.needsLoad = false;
    }

    int flags = 0;
    dt = std::min(std::max(dt, 0.0f), 0.1f);
    Game& g = *e.game;

    if (playing || menu) {
        g.update(dt);
        flags |= e.handleEvents(g);
        e.updateSound(g);
        if (playing && g.finished()) flags |= 1;
    }

    float aspect = static_cast<float>(e.viewW) / static_cast<float>(std::max(1, e.viewH));
    if (replayMode && e.replayOpen) {
        if (e.replayPlaying) {
            e.replayTime = std::min(e.replayLength(), e.replayTime + dt * e.replaySpeed);
            if (e.replayTime >= e.replayLength()) e.replayPlaying = false;
        }
        if (!e.replayTouched) e.replayYaw += dt * 0.05f;
        V3 want = e.replayCenter;
        if (e.replayFollow) {
            if (auto s = g.log.sample(e.replayTime)) want = s->pos;
        }
        e.replayFocus += (want - e.replayFocus) * std::min(1.0f, dt * 6.0f);

        Camera cam = e.buildReplayCamera(aspect);
        e.lastCam = cam;
        ReplayView rv{&g.log, e.replayTime, 1.2f + e.replaySpeed * 0.35f};
        e.renderer.draw(g, cam, false, dither == JNI_TRUE, wobble == JNI_TRUE, sharp == JNI_TRUE, &rv);
        return flags;
    }

    bool fp = (firstPerson == JNI_TRUE) && g.jet.alive && !g.attract;
    Camera cam = e.buildCamera(g, dt, fp, playing == JNI_TRUE, aspect);
    e.lastCam = cam;
    e.renderer.draw(g, cam, fp, dither == JNI_TRUE, wobble == JNI_TRUE, sharp == JNI_TRUE, nullptr);
    return flags;
}

// Replay controls
JNIEXPORT void JNICALL Java_com_dancewithsams_game_NativeEngine_openReplay(JNIEnv*, jclass) {
    auto& e = engine();
    std::lock_guard<std::mutex> lk(e.mtx);
    if (!e.game) return;
    e.replayOpen = true;
    e.replayTime = 0.0f;
    e.replayPlaying = true;
    e.replaySpeed = 5.0f;
    e.replayFollow = true;
    e.replayYaw = 0.7f;
    e.replayPitch = 0.62f;
    e.replayZoom = 1.0f;
    e.replayTouched = false;
    auto [c, r] = e.game->log.extent();
    e.replayCenter = {c.x, e.game->terrain.surface(c.x, c.z), c.z};
    e.replayRadius = r;
    auto s0 = e.game->log.sample(0.0f);
    e.replayFocus = s0 ? s0->pos : e.replayCenter;
}

JNIEXPORT void JNICALL Java_com_dancewithsams_game_NativeEngine_closeReplay(JNIEnv*, jclass) {
    auto& e = engine();
    std::lock_guard<std::mutex> lk(e.mtx);
    e.replayOpen = false;
}

JNIEXPORT void JNICALL Java_com_dancewithsams_game_NativeEngine_replayToggle(JNIEnv*, jclass) {
    auto& e = engine();
    std::lock_guard<std::mutex> lk(e.mtx);
    if (!e.replayPlaying && e.replayTime >= e.replayLength()) e.replayTime = 0.0f;
    e.replayPlaying = !e.replayPlaying;
}

JNIEXPORT void JNICALL Java_com_dancewithsams_game_NativeEngine_replayCycleSpeed(JNIEnv*, jclass) {
    auto& e = engine();
    std::lock_guard<std::mutex> lk(e.mtx);
    int idx = 0;
    for (int i = 0; i < 5; ++i) if (std::fabs(EngineState::kReplaySpeeds[i] - e.replaySpeed) < 0.01f) { idx = i; break; }
    e.replaySpeed = EngineState::kReplaySpeeds[(idx + 1) % 5];
}

JNIEXPORT void JNICALL Java_com_dancewithsams_game_NativeEngine_replayToggleFollow(JNIEnv*, jclass) {
    auto& e = engine();
    std::lock_guard<std::mutex> lk(e.mtx);
    e.replayFollow = !e.replayFollow;
    e.replayZoom = 1.0f;
}

JNIEXPORT void JNICALL Java_com_dancewithsams_game_NativeEngine_replayScrub(JNIEnv*, jclass, jfloat t) {
    auto& e = engine();
    std::lock_guard<std::mutex> lk(e.mtx);
    e.replayTime = clampf(t, 0.0f, e.replayLength());
    e.replayPlaying = false;
}

JNIEXPORT void JNICALL Java_com_dancewithsams_game_NativeEngine_replayDrag(JNIEnv*, jclass, jfloat dx, jfloat dy) {
    auto& e = engine();
    std::lock_guard<std::mutex> lk(e.mtx);
    e.replayTouched = true;
    e.replayYaw -= dx * 0.006f;
    e.replayPitch = clampf(e.replayPitch + dy * 0.006f, 0.12f, 1.45f);
}

JNIEXPORT void JNICALL Java_com_dancewithsams_game_NativeEngine_replayZoom(JNIEnv*, jclass, jfloat factor) {
    auto& e = engine();
    std::lock_guard<std::mutex> lk(e.mtx);
    e.replayTouched = true;
    e.replayZoom = clampf(e.replayZoom * factor, 0.5f, 8.0f);
}

// Returns stage metadata for all 13 stages: "id|name|map|sky|sams|targets|moving"
JNIEXPORT jstring JNICALL Java_com_dancewithsams_game_NativeEngine_getStageInfo(JNIEnv* env, jclass, jint sortie) {
    const auto& s = Stage::number(sortie);
    char buf[256];
    std::snprintf(buf, sizeof(buf), "%d|%s|%s|%s|%d|%d|%d",
                  s.id, s.name, mapKindName(s.map), skyName(s.sky), s.sams, s.targets, s.moving);
    return env->NewStringUTF(buf);
}

JNIEXPORT jint JNICALL Java_com_dancewithsams_game_NativeEngine_getFinalSortie(JNIEnv*, jclass) {
    return Game::finalSortie();
}

// Packed snapshot for HUD + Menu + Debrief + Replay!
// Header (64 floats) followed by variable sections:
//   [0] time, [1] jet.alive, [2] jet.onGround, [3] jet.speed, [4] jet.pos.x, [5] jet.pos.y, [6] jet.pos.z,
//   [7] jet.heading, [8] jet.pitchAngle, [9] jet.bankAngle, [10] jet.shownG, [11] jet.hp, [12] jet.fuel,
//   [13] jet.stall, [14] jet.stalled, [15] agl, [16] bombsLeft, [17] chaffLeft, [18] targetsLeft,
//   [19] samsCount, [20] egress, [21] exitDegrees, [22] exitDistNm, [23] needsBase, [24] showGuides,
//   [25] servicing, [26] groundWarning, [27] radarLocked, [28] inboundCount, [29] closestClock,
//   [30] closestTti, [31] landingDirection, [32] hasIls, [33] ilsCourse, [34] ilsSlope,
//   [35] hasApproach, [36] approachGood, [37] hasImpact, [38] hasBombLock, [39] bombBlocked,
//   [40] outcome (-1 none, 0 success, 1 shotDown, 2 crashed, 3 leftArea),
//   [41] medal, [42] rating, [43] score, [44] evaded, [45] samsKilled, [46] gunsKilled,
//   [47] damageTaken, [48] parTime, [49] stageId, [50] difficulty,
//   [51] cam.pos.x, [52] cam.pos.y, [53] cam.pos.z,
//   [54] cam.rot.ix, [55] cam.rot.iy, [56] cam.rot.iz, [57] cam.rot.r,
//   [58] cam.tanY, [59] cam.aspect,
//   [60] replayTime, [61] replayLength, [62] replayPlaying, [63] replaySpeed,
//   [64] replayFollow, [65] jet.fwd.x, [66] jet.fwd.y, [67] jet.fwd.z,
//   [68] jet.vel.x, [69] jet.vel.y, [70] jet.vel.z,
//   [71] impact.x, [72] impact.y, [73] impact.z,
//   [74] bombLock.x, [75] bombLock.y, [76] bombLock.z,
//   [77] exit.x, [78] exit.y, [79] exit.z,
//   [80] jet.input.roll, [81] jet.input.pitch,
//   [82] samEntriesCount, [83] gunEntriesCount, [84] targetEntriesCount, [85] missileEntriesCount,
//   [86] replayJetValid, [87] replayJetPos.x, [88] replayJetPos.y, [89] replayJetPos.z, [90] replayJetSpeed
// Followed by arrays:
//   SAMs (6 floats each): x, y, z, state (0 search,1 track,2 guide,3 dead), awake, lostAtReplay
//   Guns (5 floats each): x, y, z, alive, lostAtReplay
//   Primary Targets (6 floats each): x, y, z, halfY, moving, aliveAtReplay
//   Missiles (6 floats each): x, y, z, guiding, fooled, tti
JNIEXPORT jfloatArray JNICALL Java_com_dancewithsams_game_NativeEngine_getSnapshot(JNIEnv* env, jclass) {
    auto& e = engine();
    std::lock_guard<std::mutex> lk(e.mtx);
    if (!e.game) return env->NewFloatArray(0);
    const Game& g = *e.game;
    const Aircraft& j = g.jet;

    constexpr int kHeader = 91;
    std::vector<float> buf(kHeader, 0.0f);
    buf[0] = g.time;
    buf[1] = j.alive ? 1.0f : 0.0f;
    buf[2] = j.onGround ? 1.0f : 0.0f;
    buf[3] = j.speed();
    buf[4] = j.pos.x; buf[5] = j.pos.y; buf[6] = j.pos.z;
    buf[7] = j.heading();
    buf[8] = j.pitchAngle();
    buf[9] = j.bankAngle();
    buf[10] = j.shownG();
    buf[11] = j.hp;
    buf[12] = j.fuel;
    buf[13] = j.stall;
    buf[14] = j.stalled ? 1.0f : 0.0f;
    buf[15] = g.agl();
    buf[16] = static_cast<float>(g.bombsLeft);
    buf[17] = static_cast<float>(g.chaffLeft);
    buf[18] = static_cast<float>(g.targetsLeft());
    buf[19] = static_cast<float>(g.sams.size());
    buf[20] = g.egress() ? 1.0f : 0.0f;
    buf[21] = static_cast<float>(g.exitDegrees());
    V3 ep = g.exitPoint();
    buf[22] = flatLength(ep - j.pos) / 1852.0f;
    buf[23] = g.needsBase() ? 1.0f : 0.0f;
    buf[24] = g.showGuides() ? 1.0f : 0.0f;
    buf[25] = g.servicing ? 1.0f : 0.0f;
    buf[26] = g.groundWarning() ? 1.0f : 0.0f;

    bool locked = false;
    for (const auto& s : g.sams) if (s->alive() && s->state != SAMSite::State::Search) { locked = true; break; }
    buf[27] = locked ? 1.0f : 0.0f;
    auto inb = g.inbound();
    buf[28] = static_cast<float>(inb.size());
    if (Missile* cm = g.closestMissile()) {
        V3 d = cm->pos - j.pos;
        float rel = (std::atan2(d.x, -d.z) - j.heading()) * 6.0f / kPi;
        int clk = static_cast<int>(std::round(rel)) % 12;
        if (clk <= 0) clk += 12;
        buf[29] = static_cast<float>(clk);
        buf[30] = Game::timeToImpact(*cm, j);
    }
    buf[31] = g.landingDirection();
    if (auto ils = g.ils()) {
        buf[32] = 1.0f; buf[33] = ils->course; buf[34] = ils->slope;
    }
    if (auto app = g.approachAdvice()) {
        buf[35] = 1.0f; buf[36] = app->good ? 1.0f : 0.0f;
    }
    if (g.impactPoint) {
        buf[37] = 1.0f; buf[71] = g.impactPoint->x; buf[72] = g.impactPoint->y; buf[73] = g.impactPoint->z;
    }
    if (g.bombLock) {
        buf[38] = 1.0f; buf[74] = g.bombLock->x; buf[75] = g.bombLock->y; buf[76] = g.bombLock->z;
    }
    buf[39] = g.bombBlocked ? 1.0f : 0.0f;
    buf[40] = g.outcome ? static_cast<float>(static_cast<int>(*g.outcome)) : -1.0f;
    buf[41] = static_cast<float>(static_cast<int>(g.medal()));
    buf[42] = static_cast<float>(g.rating());
    buf[43] = static_cast<float>(g.score());
    buf[44] = static_cast<float>(g.evaded);
    buf[45] = static_cast<float>(g.samsKilled);
    buf[46] = static_cast<float>(g.gunsKilled);
    buf[47] = g.damageTaken;
    buf[48] = g.parTime();
    buf[49] = static_cast<float>(g.stage.id);
    buf[50] = static_cast<float>(difficultyIndex(g.difficulty));

    buf[51] = e.lastCam.pos.x; buf[52] = e.lastCam.pos.y; buf[53] = e.lastCam.pos.z;
    buf[54] = e.lastCam.rot.ix; buf[55] = e.lastCam.rot.iy; buf[56] = e.lastCam.rot.iz; buf[57] = e.lastCam.rot.r;
    buf[58] = e.lastCam.tanY; buf[59] = e.lastCam.aspect;

    buf[60] = e.replayTime;
    buf[61] = e.replayLength();
    buf[62] = e.replayPlaying ? 1.0f : 0.0f;
    buf[63] = e.replaySpeed;
    buf[64] = e.replayFollow ? 1.0f : 0.0f;
    V3 fwd = j.fwd();
    buf[65] = fwd.x; buf[66] = fwd.y; buf[67] = fwd.z;
    buf[68] = j.vel.x; buf[69] = j.vel.y; buf[70] = j.vel.z;
    buf[77] = ep.x; buf[78] = std::max(j.pos.y, 300.0f); buf[79] = ep.z;
    buf[80] = g.input.roll; buf[81] = g.input.pitch;

    if (e.replayOpen && e.replayTime <= g.log.jetEnd() + 0.2f) {
        if (auto smp = g.log.sample(e.replayTime)) {
            buf[86] = 1.0f; buf[87] = smp->pos.x; buf[88] = smp->pos.y; buf[89] = smp->pos.z; buf[90] = smp->speed;
        }
    }

    int samCount = static_cast<int>(g.sams.size());
    int gunCount = static_cast<int>(g.guns.size());
    int tgtCount = 0;
    for (const auto& s : g.structures) if (s.primary) ++tgtCount;
    int mslCount = static_cast<int>(g.missiles.size());

    buf[82] = static_cast<float>(samCount);
    buf[83] = static_cast<float>(gunCount);
    buf[84] = static_cast<float>(tgtCount);
    buf[85] = static_cast<float>(mslCount);

    for (size_t i = 0; i < g.sams.size(); ++i) {
        const auto& s = *g.sams[i];
        auto it = g.log.siteLost.find(static_cast<int>(i));
        float upR = (!e.replayOpen || it == g.log.siteLost.end() || e.replayTime < it->second) ? 1.0f : 0.0f;
        buf.push_back(s.pos.x); buf.push_back(s.pos.y); buf.push_back(s.pos.z);
        buf.push_back(static_cast<float>(static_cast<int>(s.state)));
        buf.push_back(s.awake ? 1.0f : 0.0f);
        buf.push_back(upR);
    }
    for (size_t i = 0; i < g.guns.size(); ++i) {
        const auto& gun = *g.guns[i];
        auto it = g.log.gunLost.find(static_cast<int>(i));
        float upR = (!e.replayOpen || it == g.log.gunLost.end() || e.replayTime < it->second) ? 1.0f : 0.0f;
        buf.push_back(gun.pos.x); buf.push_back(gun.pos.y); buf.push_back(gun.pos.z);
        buf.push_back(gun.dead ? 0.0f : 1.0f);
        buf.push_back(upR);
    }
    for (size_t i = 0; i < g.structures.size(); ++i) {
        const auto& s = g.structures[i];
        if (!s.primary) continue;
        auto it = g.log.structureLost.find(static_cast<int>(i));
        float lost = (it != g.log.structureLost.end()) ? it->second : std::numeric_limits<float>::infinity();
        V3 p = e.replayOpen ? g.place(static_cast<int>(i), std::min(e.replayTime, lost)).pos : s.pos;
        float upR = e.replayOpen ? (e.replayTime < lost ? 1.0f : 0.0f) : (s.alive() ? 1.0f : 0.0f);
        buf.push_back(p.x); buf.push_back(p.y); buf.push_back(p.z);
        buf.push_back(s.half.y);
        buf.push_back(s.route.has_value() ? 1.0f : 0.0f);
        buf.push_back(upR);
    }
    for (const auto& m : g.missiles) {
        buf.push_back(m->pos.x); buf.push_back(m->pos.y); buf.push_back(m->pos.z);
        buf.push_back(m->guiding ? 1.0f : 0.0f);
        buf.push_back(m->fooled() ? 1.0f : 0.0f);
        buf.push_back(Game::timeToImpact(*m, j));
    }

    jfloatArray out = env->NewFloatArray(static_cast<jsize>(buf.size()));
    env->SetFloatArrayRegion(out, 0, static_cast<jsize>(buf.size()), buf.data());
    return out;
}

// Returns dynamic text fields separated by '\n':
// [0] message (empty if messageTime <= 0)
// [1] approach advice ("SPEED  /  HEIGHT" or empty)
// [2] replay note (empty if none active)
// [3] earned trophy raw keys comma-separated
JNIEXPORT jstring JNICALL Java_com_dancewithsams_game_NativeEngine_getSnapshotStrings(JNIEnv* env, jclass) {
    auto& e = engine();
    std::lock_guard<std::mutex> lk(e.mtx);
    if (!e.game) return env->NewStringUTF("\n\n\n");
    const Game& g = *e.game;

    std::string msg = g.messageTime > 0.0f ? g.message : "";
    std::string app;
    if (auto a = g.approachAdvice()) app = a->speed + "  /  " + a->height;
    std::string rNote;
    if (e.replayOpen) {
        for (auto it = g.log.notes.rbegin(); it != g.log.notes.rend(); ++it) {
            if (it->t <= e.replayTime) {
                if (e.replayTime - it->t < 2.0f + e.replaySpeed * 0.8f) rNote = it->text;
                break;
            }
        }
    }
    std::string trophs;
    auto list = g.trophies();
    for (size_t i = 0; i < list.size(); ++i) {
        if (i > 0) trophs += ",";
        trophs += trophyRawValue(list[i]);
    }
    std::string combined = msg + "\n" + app + "\n" + rNote + "\n" + trophs;
    return env->NewStringUTF(combined.c_str());
}

} // extern "C"

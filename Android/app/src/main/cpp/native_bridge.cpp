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
#include <limits>

#include "core/game.hpp"
#include "core/killcam.hpp"
#include "gles_renderer.hpp"
#include "aaudio_synth.hpp"

using namespace dws;

namespace {

struct EngineState {
    std::mutex mtx;
    std::unique_ptr<Game> game;
    std::unique_ptr<KillCam> killCam;
    GlesRenderer renderer;
    AAudioSynth audio;
    bool glReady = false;
    bool needsLoad = true;
    int viewW = 1280, viewH = 720;

    Camera lastCam;
    Quat camRot = Quat::identity();
    std::optional<V3> deathCam;
    std::array<const FlightLog::Track*, AAudioSynth::kVoices> hissing{};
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
    float replayBack = 3200.0f;

    EngineState() {
        game = std::make_unique<Game>(1, 0, Difficulty::Medium, Airframe::Striker);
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
            c.rot = Quat::fromAngleAxis(0.1f, {0, 1, 0}) * Camera::look(-off);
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
        float dist = (replayFollow ? replayBack : std::max(replayBack, replayRadius * 2.3f)) / replayZoom;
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
                case GameEvent::Kind::Explosion: audio.boom(e.value, e.pitch, e.far); break;
                case GameEvent::Kind::Thunder:   audio.thunder(e.value, e.pitch, e.far); break;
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
        audio.hush.store(false, std::memory_order_relaxed);
        audio.rain.store(g.stage.sky == Sky::Rain ? 1.0f : (g.stage.sky == Sky::Storm ? 1.7f : 0.0f), std::memory_order_relaxed);
        audio.engineLevel.store(0.35f + g.jet.engine * 0.65f, std::memory_order_relaxed);
        audio.afterburner.store(g.jet.afterburner() ? 1.0f : 0.0f, std::memory_order_relaxed);
        audio.seeker.store(g.outcome.has_value() ? 0.0f : g.seeker, std::memory_order_relaxed);

        // Closest audible CIWS rotary cannon
        CIWS::Heard bestGun{0.0f, 1.0f, 0.0f};
        for (const auto& gun : g.guns) {
            auto h = gun->heard(g.jet);
            if (h.level > bestGun.level) bestGun = h;
        }
        audio.guns.store(bestGun.level, std::memory_order_relaxed);
        if (bestGun.level > 0.0f) {
            audio.gunPitch.store(bestGun.pitch, std::memory_order_relaxed);
            audio.gunFar.store(bestGun.far, std::memory_order_relaxed);
        }

        // 4-voice delayed missile hiss
        struct HeardTrack {
            const FlightLog::Track* track;
            float level, pitch, far;
        };
        std::vector<HeardTrack> heard;
        for (const auto& tr : g.log.tracks) {
            if (tr->kind != FlightLog::Track::Kind::Missile) continue;
            if (auto h = Acoustics::hiss(*tr, g.time, g.jet)) {
                heard.push_back({tr.get(), h->level, h->pitch, h->far});
            }
        }
        std::sort(heard.begin(), heard.end(), [](const HeardTrack& x, const HeardTrack& y) {
            return x.level > y.level;
        });
        if (heard.size() > static_cast<size_t>(AAudioSynth::kVoices)) heard.resize(AAudioSynth::kVoices);

        for (auto& slot : hissing) {
            bool keep = false;
            if (slot) {
                for (const auto& h : heard) if (h.track == slot) { keep = true; break; }
            }
            if (!keep) slot = nullptr;
        }
        for (const auto& h : heard) {
            bool found = false;
            for (const auto* slot : hissing) if (slot == h.track) { found = true; break; }
            if (!found) {
                for (auto& slot : hissing) if (!slot) { slot = h.track; break; }
            }
        }
        for (int i = 0; i < AAudioSynth::kVoices; ++i) {
            const HeardTrack* match = nullptr;
            if (hissing[i]) {
                for (const auto& h : heard) if (h.track == hissing[i]) { match = &h; break; }
            }
            if (match) audio.setHiss(i, match->level, match->pitch, match->far);
            else audio.setHiss(i, 0.0f, 1.0f, 0.0f);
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

JNIEXPORT void JNICALL Java_com_dancewithsams_game_NativeEngine_loadGame(
    JNIEnv*, jclass, jint sortie, jint layout, jint diff, jint airframe, jboolean attract) {
    auto& e = engine();
    std::lock_guard<std::mutex> lk(e.mtx);
    auto d = static_cast<Difficulty>(std::min(std::max(static_cast<int>(diff), 0), 3));
    auto af = (airframe == 1) ? Airframe::Ghost : Airframe::Striker;
    e.killCam.reset();
    e.game = std::make_unique<Game>(sortie, layout, d, af);
    e.game->attract = (attract == JNI_TRUE);
    e.deathCam.reset();
    e.camRot = e.game->jet.rot;
    e.hissing.fill(nullptr);
    e.replayOpen = false;
    e.needsLoad = true;
}

JNIEXPORT void JNICALL Java_com_dancewithsams_game_NativeEngine_loadSurvival(
    JNIEnv*, jclass, jint layout, jint diff, jint airframe) {
    auto& e = engine();
    std::lock_guard<std::mutex> lk(e.mtx);
    auto d = static_cast<Difficulty>(std::min(std::max(static_cast<int>(diff), 0), 3));
    auto af = (airframe == 1) ? Airframe::Ghost : Airframe::Striker;
    e.killCam.reset();
    e.game = std::make_unique<Game>(1, layout, d, af, true);
    e.deathCam.reset();
    e.camRot = e.game->jet.rot;
    e.hissing.fill(nullptr);
    e.replayOpen = false;
    e.needsLoad = true;
}

JNIEXPORT jboolean JNICALL Java_com_dancewithsams_game_NativeEngine_startKillCam(JNIEnv*, jclass) {
    auto& e = engine();
    std::lock_guard<std::mutex> lk(e.mtx);
    if (!e.game) return JNI_FALSE;
    e.killCam = KillCam::create(*e.game);
    if (e.killCam) {
        e.audio.silence();
        e.audio.hush.store(false, std::memory_order_relaxed);
        return JNI_TRUE;
    }
    return JNI_FALSE;
}

JNIEXPORT void JNICALL Java_com_dancewithsams_game_NativeEngine_endKillCam(JNIEnv*, jclass) {
    auto& e = engine();
    std::lock_guard<std::mutex> lk(e.mtx);
    e.killCam.reset();
    if (e.game) e.game->stagedReplay = false;
    e.audio.silence();
}

JNIEXPORT void JNICALL Java_com_dancewithsams_game_NativeEngine_setInput(
    JNIEnv*, jclass, jfloat roll, jfloat pitch, jfloat throttle, jfloat rudder) {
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
    if (e.game) {
        e.game->hitFlash = 0.0f;
        e.game->flash = 0.0f;
    }
}

JNIEXPORT jint JNICALL Java_com_dancewithsams_game_NativeEngine_stepAndRender(
    JNIEnv*, jclass, jfloat dt, jboolean playing, jboolean attract,
    jboolean firstPerson, jboolean dither, jboolean wobble, jboolean sharp,
    jboolean replayMode, jboolean killCamMode) {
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
    float aspect = static_cast<float>(e.viewW) / static_cast<float>(std::max(1, e.viewH));

    if (killCamMode && e.killCam) {
        auto& k = *e.killCam;
        V3 before = k.view().pos;
        auto bangs = k.advance(dt);
        for (const auto& b : bangs) e.audio.boom(b.level, b.pitch, b.far);
        auto v = k.view();
        auto s = k.shot();
        float lvl = (k.launched() && !k.struck())
            ? clampf(1.1f - distance(s.pos, v.pos) / 700.0f, 0.0f, 1.0f) * (k.time - k.launch < Missile::kBoostTime ? 1.0f : 0.55f)
            : 0.0f;
        e.audio.setHiss(0, lvl,
            Acoustics::doppler(s.pos, s.vel, v.pos, (v.pos - before) / std::max(dt, 1e-3f)),
            distance(s.pos, v.pos));
        Camera cam;
        cam.aspect = aspect;
        cam.tanY = v.tanY;
        cam.pos = v.pos;
        cam.rot = Camera::look(v.look);
        e.lastCam = cam;
        e.renderer.draw(g, cam, false, dither == JNI_TRUE, wobble == JNI_TRUE, sharp == JNI_TRUE, nullptr);
        if (k.over()) flags |= 16;
        return flags;
    }

    if (replayMode && e.replayOpen) {
        float linger = 1.2f + e.replaySpeed * 0.35f;
        if (e.replayPlaying) {
            float was = e.replayTime;
            e.replayTime = std::min(e.replayLength(), e.replayTime + dt * e.replaySpeed);
            auto bangs = g.log.bangs(was, e.replayTime, e.lastCam.pos);
            for (const auto& b : bangs) e.audio.boom(b.level, b.pitch, b.far);
            if (e.replayTime >= e.replayLength()) e.replayPlaying = false;
        }
        if (!e.replayTouched) e.replayYaw += dt * 0.05f;
        V3 want = e.replayCenter;
        if (e.replayFollow) {
            if (auto s = g.log.sample(e.replayTime)) want = s->pos;
        }
        float farDist = 3200.0f;
        if (auto fb = g.log.fireball(e.replayTime, linger)) {
            farDist = std::max(farDist, (fb->radius + distance(want, fb->pos) * 0.5f) * 2.1f);
            want = e.replayFollow ? (want + fb->pos) * 0.5f : fb->pos;
        }
        e.replayBack += (farDist - e.replayBack) * std::min(1.0f, dt * 4.0f);
        e.replayFocus += (want - e.replayFocus) * std::min(1.0f, dt * 6.0f);

        Camera cam = e.buildReplayCamera(aspect);
        e.lastCam = cam;
        ReplayView rv{&g.log, e.replayTime, linger};
        e.renderer.draw(g, cam, false, dither == JNI_TRUE, wobble == JNI_TRUE, sharp == JNI_TRUE, &rv);
        return flags;
    }

    if (playing || attract) {
        g.update(dt);
        flags |= e.handleEvents(g);
        e.updateSound(g);
        if (playing && g.finished()) flags |= 1;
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
    e.replayBack = 3200.0f;
    auto [c, r] = e.game->log.extent();
    e.replayCenter = {c.x, e.game->terrain.surface(c.x, c.z), c.z};
    e.replayRadius = r;
    auto s0 = e.game->log.sample(0.0f);
    e.replayFocus = s0 ? s0->pos : e.replayCenter;
    e.audio.silence();
    e.audio.hush.store(false, std::memory_order_relaxed);
}

JNIEXPORT void JNICALL Java_com_dancewithsams_game_NativeEngine_closeReplay(JNIEnv*, jclass) {
    auto& e = engine();
    std::lock_guard<std::mutex> lk(e.mtx);
    e.replayOpen = false;
    e.audio.silence();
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

JNIEXPORT jint JNICALL Java_com_dancewithsams_game_NativeEngine_getAirframeBombs(JNIEnv*, jclass, jint airframe, jint diff) {
    auto af = (airframe == 1) ? Airframe::Ghost : Airframe::Striker;
    auto d = static_cast<Difficulty>(std::min(std::max(static_cast<int>(diff), 0), 3));
    return airframeBombs(af, d);
}

JNIEXPORT jint JNICALL Java_com_dancewithsams_game_NativeEngine_getAirframeChaff(JNIEnv*, jclass, jint airframe, jint diff) {
    auto af = (airframe == 1) ? Airframe::Ghost : Airframe::Striker;
    auto d = static_cast<Difficulty>(std::min(std::max(static_cast<int>(diff), 0), 3));
    return airframeChaff(af, d);
}

JNIEXPORT jfloatArray JNICALL Java_com_dancewithsams_game_NativeEngine_getSnapshot(JNIEnv* env, jclass) {
    auto& e = engine();
    std::lock_guard<std::mutex> lk(e.mtx);
    if (!e.game) return env->NewFloatArray(0);
    const Game& g = *e.game;
    const Aircraft& j = g.jet;

    constexpr int kHeader = 122;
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

    // v1.5 header fields [91..121]
    buf[91] = g.survival ? 1.0f : 0.0f;
    buf[92] = g.survived();
    buf[93] = static_cast<float>(g.wave);
    buf[94] = g.countdown();
    buf[95] = g.bay;
    buf[96] = g.visibility();
    buf[97] = static_cast<float>(static_cast<int>(j.kind));
    buf[98] = airframeHasBay(j.kind) ? 1.0f : 0.0f;
    buf[99] = airframeLockRange(j.kind);
    buf[100] = static_cast<float>(g.fullLoad());
    buf[101] = static_cast<float>(g.chaffLoad());
    buf[102] = j.gear;
    buf[103] = g.strikeOn() ? 1.0f : 0.0f;
    buf[104] = g.seeker;
    buf[105] = g.updatedAt;
    if (auto cue = g.strikeCue()) buf[106] = static_cast<float>(static_cast<int>(*cue));
    else buf[106] = -1.0f;
    if (auto fs = g.fuse()) buf[107] = *fs;
    else buf[107] = -1.0f;

    const Shock* sw = nullptr;
    for (auto it = g.shocks.rbegin(); it != g.shocks.rend(); ++it) {
        if (it->nuclear && !it->reachedJet) { sw = &(*it); break; }
    }
    if (sw && g.time - sw->born < 25.0f) {
        buf[108] = 1.0f;
        buf[109] = std::max(0.0f, distance(sw->pos, j.pos) - sw->radius(g.time)) / 1852.0f;
        buf[110] = Game::kSafeRadius - distance(sw->pos, j.pos);
    }
    if (const Structure* st = g.strikeTarget()) {
        buf[111] = 1.0f;
        buf[112] = st->pos.x;
        buf[113] = st->pos.y + st->half.y;
        buf[114] = st->pos.z;
    }
    if (e.killCam && !e.killCam->struck()) {
        buf[115] = 1.0f;
        V3 kj = e.killCam->jet().pos;
        buf[116] = kj.x; buf[117] = kj.y; buf[118] = kj.z;
        buf[119] = distance(kj, e.killCam->launched() ? e.killCam->shot().pos : e.killCam->site->pos);
    }

    int samCount = static_cast<int>(g.sams.size());
    int gunCount = static_cast<int>(g.guns.size());
    int tgtCount = 0;
    for (const auto& s : g.structures) if (s.primary) ++tgtCount;
    int mslCount = static_cast<int>(g.missiles.size());
    int bombCount = static_cast<int>(g.bombs.size());

    buf[82] = static_cast<float>(samCount);
    buf[83] = static_cast<float>(gunCount);
    buf[84] = static_cast<float>(tgtCount);
    buf[85] = static_cast<float>(mslCount);
    buf[120] = static_cast<float>(bombCount);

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
    // Primary Targets (12 floats each)
    for (size_t i = 0; i < g.structures.size(); ++i) {
        const auto& s = g.structures[i];
        if (!s.primary) continue;
        auto it = g.log.structureLost.find(static_cast<int>(i));
        float lost = (it != g.log.structureLost.end()) ? it->second : std::numeric_limits<float>::infinity();
        V3 p = e.replayOpen ? g.place(static_cast<int>(i), std::min(e.replayTime, lost)).pos : s.pos;
        float upR = e.replayOpen ? (e.replayTime < lost ? 1.0f : 0.0f) : (s.alive() ? 1.0f : 0.0f);
        float kindCode = (s.kind == Structure::Kind::Plant) ? 2.0f
                       : ((s.kind == Structure::Kind::Ship) ? 1.0f : 0.0f);
        float leftSec = s.route ? std::max(0.0f, s.route->deadline - g.time) : 99999.0f;
        float toGoM = s.route ? s.route->toGo(g.time) : 0.0f;
        V3 dest = s.route ? s.route->end : V3{};
        buf.push_back(p.x); buf.push_back(p.y); buf.push_back(p.z);
        buf.push_back(s.half.y);
        buf.push_back(s.route.has_value() ? 1.0f : 0.0f);
        buf.push_back(upR);
        buf.push_back(kindCode);
        buf.push_back(s.yaw);
        buf.push_back(leftSec);
        buf.push_back(toGoM);
        buf.push_back(dest.x);
        buf.push_back(dest.z);
    }
    // Missiles (7 floats each)
    for (const auto& m : g.missiles) {
        buf.push_back(m->pos.x); buf.push_back(m->pos.y); buf.push_back(m->pos.z);
        buf.push_back(m->guiding ? 1.0f : 0.0f);
        buf.push_back(m->fooled() ? 1.0f : 0.0f);
        buf.push_back(Game::timeToImpact(*m, j));
        buf.push_back(m->homing ? 1.0f : 0.0f);
    }
    // Bombs / nuclear missile (3 floats each)
    for (const auto& b : g.bombs) {
        buf.push_back(b.pos.x); buf.push_back(b.pos.y); buf.push_back(b.pos.z);
    }
    // Mover lanes for radar
    size_t laneStart = buf.size();
    for (const auto& m : g.movers()) {
        const auto& rt = g.structures[m.index].route;
        if (!rt || !rt->lane) continue;
        std::vector<V2> pts;
        for (float s = rt->travelled(g.time); s < rt->lane->length + 150.0f; s += 150.0f) {
            pts.push_back(rt->lane->at(s));
        }
        buf.push_back(m.left < 60.0f ? 1.0f : 0.0f);
        buf.push_back(static_cast<float>(pts.size()));
        buf.push_back(rt->end.x);
        buf.push_back(rt->end.z);
        for (const auto& pt : pts) {
            buf.push_back(pt.x);
            buf.push_back(pt.y);
        }
    }
    buf[121] = static_cast<float>(buf.size() - laneStart);

    jfloatArray out = env->NewFloatArray(static_cast<jsize>(buf.size()));
    env->SetFloatArrayRegion(out, 0, static_cast<jsize>(buf.size()), buf.data());
    return out;
}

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

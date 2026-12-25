#include "audio.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmsystem.h>
#include <vector>
#include <cmath>
#include <algorithm>

namespace dws {

void AudioEngine::start() {
    bool expected = false;
    if (!running_.compare_exchange_strong(expected, true)) return;
    thread_ = std::thread(&AudioEngine::renderLoop, this);
}

void AudioEngine::stop() {
    if (!running_.exchange(false)) return;
    if (thread_.joinable()) thread_.join();
}

void AudioEngine::renderLoop() {
    constexpr int kRate = 44100;
    constexpr int kNumBufs = 4;
    constexpr int kBufFrames = 512;

    WAVEFORMATEX wfx{};
    wfx.wFormatTag = WAVE_FORMAT_PCM;
    wfx.nChannels = 1;
    wfx.nSamplesPerSec = kRate;
    wfx.wBitsPerSample = 16;
    wfx.nBlockAlign = wfx.nChannels * (wfx.wBitsPerSample / 8);
    wfx.nAvgBytesPerSec = wfx.nSamplesPerSec * wfx.nBlockAlign;

    HANDLE evt = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    HWAVEOUT hwo = nullptr;
    if (waveOutOpen(&hwo, WAVE_MAPPER, &wfx, reinterpret_cast<DWORD_PTR>(evt), 0, CALLBACK_EVENT) != MMSYSERR_NOERROR) {
        if (evt) CloseHandle(evt);
        return;
    }

    std::vector<int16_t> pcm(kNumBufs * kBufFrames, 0);
    WAVEHDR hdrs[kNumBufs]{};
    for (int b = 0; b < kNumBufs; ++b) {
        hdrs[b].lpData = reinterpret_cast<LPSTR>(pcm.data() + b * kBufFrames);
        hdrs[b].dwBufferLength = kBufFrames * sizeof(int16_t);
        waveOutPrepareHeader(hwo, &hdrs[b], sizeof(WAVEHDR));
    }

    uint32_t seed = 22222u;
    float hold = 0.0f, t = 0.0f;
    uint64_t count = 0;
    float lp = 0.0f, lp2 = 0.0f, boomLP = 0.0f, boomVal = 0.0f, clickVal = 0.0f;
    float level = 0.0f, ab = 0.0f, ph1 = 0.0f, whine = 0.0f;
    HissVoice v0, v1, v2;
    constexpr float dt = 4.0f / static_cast<float>(kRate);

    auto fill = [&](int16_t* out) {
        for (int i = 0; i < kBufFrames; ++i) {
            if ((count & 3) == 0) {
                seed = seed * 1664525u + 1013904223u;
                float n = static_cast<float>(seed >> 16) / 32768.0f - 1.0f;
                level += (engineLevel.load(std::memory_order_relaxed) - level) * 0.0008f;
                ab += (afterburner.load(std::memory_order_relaxed) - ab) * 0.0006f;

                float bt = boomTrigger_.exchange(0.0f, std::memory_order_relaxed);
                if (bt > 0.0f) boomVal = std::max(boomVal, bt);
                float ct = clickTrigger_.exchange(0.0f, std::memory_order_relaxed);
                if (ct > 0.0f) clickVal = 1.0f;

                lp += (n - lp) * (0.08f + 0.2f * level);
                lp2 += (n - lp2) * 0.03f;
                whine += (500.0f + 1500.0f * level) * dt;
                whine -= std::floor(whine);

                float x = lp * 0.22f * level + lp2 * 0.9f * ab + std::sin(whine * 2.0f * kPi) * 0.012f * level;
                x += (n - lp) * 0.05f * rain.load(std::memory_order_relaxed);

                float h0l = hiss_[0].load(std::memory_order_relaxed), h0p = hiss_[1].load(std::memory_order_relaxed);
                float h1l = hiss_[2].load(std::memory_order_relaxed), h1p = hiss_[3].load(std::memory_order_relaxed);
                float h2l = hiss_[4].load(std::memory_order_relaxed), h2p = hiss_[5].load(std::memory_order_relaxed);
                x += (v0.next(n, h0l, h0p) + v1.next(n, h1l, h1p) + v2.next(n, h2l, h2p)) * 0.5f;

                boomLP += (n - boomLP) * (0.02f + 0.12f * boomVal);
                x += boomLP * boomVal * 1.6f;
                boomVal *= 0.99985f;
                if (boomVal < 0.01f) boomVal = 0.0f;

                x += (n * 0.2f + std::sin(t * 2.0f * kPi * 110.0f) * 0.3f) * clickVal;
                clickVal *= 0.9985f;

                t += dt;
                if (t > 60.0f) t = 0.0f;

                float freq = 0.0f, gate = 1.0f;
                switch (static_cast<Tone>(tone.load(std::memory_order_relaxed))) {
                    case Tone::None: gate = 0.0f; break;
                    case Tone::Tracked:
                        freq = 780.0f;
                        gate = std::fmod(t * 3.0f, 1.0f) < 0.3f ? 0.5f : 0.0f;
                        break;
                    case Tone::Launch:
                        freq = std::fmod(t * 9.0f, 1.0f) < 0.5f ? 1250.0f : 880.0f;
                        break;
                    case Tone::PullUp:
                        freq = 420.0f + 500.0f * std::fmod(t * 2.5f, 1.0f);
                        break;
                }
                ph1 += freq * dt;
                ph1 -= std::floor(ph1);
                float ph2 = ph1 < 0.5f ? 1.0f : -1.0f;
                x += ph2 * 0.07f * gate;

                hold = muted.load(std::memory_order_relaxed)
                    ? 0.0f
                    : clampf(std::round(x * 128.0f) / 128.0f, -0.9f, 0.9f);
            }
            ++count;
            out[i] = static_cast<int16_t>(hold * 0.8f * 32767.0f);
        }
    };

    for (int b = 0; b < kNumBufs; ++b) {
        fill(pcm.data() + b * kBufFrames);
        waveOutWrite(hwo, &hdrs[b], sizeof(WAVEHDR));
    }

    while (running_.load(std::memory_order_relaxed)) {
        WaitForSingleObject(evt, 50);
        for (int b = 0; b < kNumBufs; ++b) {
            if (hdrs[b].dwFlags & WHDR_DONE) {
                fill(pcm.data() + b * kBufFrames);
                waveOutWrite(hwo, &hdrs[b], sizeof(WAVEHDR));
            }
        }
    }

    waveOutReset(hwo);
    for (int b = 0; b < kNumBufs; ++b) {
        waveOutUnprepareHeader(hwo, &hdrs[b], sizeof(WAVEHDR));
    }
    waveOutClose(hwo);
    if (evt) CloseHandle(evt);
}

} // namespace dws

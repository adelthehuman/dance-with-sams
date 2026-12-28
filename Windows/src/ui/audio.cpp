#include "audio.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmsystem.h>
#include <mmreg.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#ifdef near
#undef near
#endif
#ifdef far
#undef far
#endif
#include "../render/com_ptr.hpp"
#include <vector>
#include <cmath>
#include <cstring>
#include <algorithm>

namespace dws {

namespace {

constexpr GUID kSubPcm = {
    0x00000001, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}
};
constexpr GUID kSubIeeeFloat = {
    0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}
};

struct SynthState {
    uint32_t seed = 22222u;
    float hold = 0.0f;
    float t = 0.0f;
    float lp = 0.0f, lp2 = 0.0f, clickVal = 0.0f;
    float level = 0.0f, ab = 0.0f, ph1 = 0.0f, whine = 0.0f;
    float gun = 0.0f, gunPhase = 0.0f, gunPitch = 1.0f, gunLP = 0.0f, gunDull = 0.0f;
    float beat = 0.0f, ph3 = 0.0f;
    HissVoice v[AudioEngine::kVoices]{};
    BlastVoice blasts[AudioEngine::kBlastVoices]{};
    ThunderVoice claps[AudioEngine::kClapVoices]{};
    double phase = 1.0;
};

struct AvrtGuard {
    HMODULE mod = nullptr;
    HANDLE task = nullptr;
    using SetFn = HANDLE(WINAPI*)(LPCWSTR, LPDWORD);
    using RevertFn = BOOL(WINAPI*)(HANDLE);
    RevertFn revertFn = nullptr;

    AvrtGuard() {
        mod = LoadLibraryW(L"avrt.dll");
        if (mod) {
            auto setFn = reinterpret_cast<SetFn>(reinterpret_cast<void*>(GetProcAddress(mod, "AvSetMmThreadCharacteristicsW")));
            revertFn = reinterpret_cast<RevertFn>(reinterpret_cast<void*>(GetProcAddress(mod, "AvRevertMmThreadCharacteristics")));
            if (setFn) {
                DWORD idx = 0;
                task = setFn(L"Pro Audio", &idx);
            }
        }
        if (!task) {
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
        }
    }

    ~AvrtGuard() {
        if (task && revertFn) revertFn(task);
        if (mod) FreeLibrary(mod);
    }
};

enum class SampleFmt { Float32, Int16, Unsupported };

SampleFmt detectFormat(const WAVEFORMATEX* wfx) {
    if (!wfx) return SampleFmt::Unsupported;
    if (wfx->wFormatTag == WAVE_FORMAT_IEEE_FLOAT && wfx->wBitsPerSample == 32) return SampleFmt::Float32;
    if (wfx->wFormatTag == WAVE_FORMAT_PCM && wfx->wBitsPerSample == 16) return SampleFmt::Int16;
    if (wfx->wFormatTag == WAVE_FORMAT_EXTENSIBLE && wfx->cbSize >= 22) {
        const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(wfx);
        if (std::memcmp(&ext->SubFormat, &kSubIeeeFloat, sizeof(GUID)) == 0 && wfx->wBitsPerSample == 32) return SampleFmt::Float32;
        if (std::memcmp(&ext->SubFormat, &kSubPcm, sizeof(GUID)) == 0 && wfx->wBitsPerSample == 16) return SampleFmt::Int16;
    }
    return SampleFmt::Unsupported;
}

} // namespace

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
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    AvrtGuard avrt;

    SynthState st;
    constexpr double kSynthRate = 11025.0;
    constexpr float kSynthDt = static_cast<float>(1.0 / kSynthRate);

    auto collectBangs = [&]() {
        std::array<BangSlot, kSlots> local{};
        {
            std::lock_guard<std::mutex> lk(bangMtx_);
            local = bangs_;
            for (auto& b : bangs_) b.level = 0.0f;
        }
        for (int i = 0; i < kSlots; ++i) {
            if (local[i].level <= 0.0f) continue;
            if (local[i].thunder) {
                int k = 0;
                for (int j = 1; j < kClapVoices; ++j) if (st.claps[j].level < st.claps[k].level) k = j;
                st.claps[k].start(local[i].level, local[i].pitch, local[i].far, st.seed + static_cast<uint32_t>(i));
            } else {
                int k = 0;
                for (int j = 1; j < kBlastVoices; ++j) if (st.blasts[j].level < st.blasts[k].level) k = j;
                if (st.blasts[k].level < local[i].level) {
                    st.blasts[k].start(local[i].level, local[i].pitch, local[i].far);
                }
            }
        }
    };

    auto tickSynth = [&](float gunOpen) {
        st.seed = st.seed * 1664525u + 1013904223u;
        float n = static_cast<float>(st.seed >> 16) / 32768.0f - 1.0f;
        st.level += (engineLevel.load(std::memory_order_relaxed) - st.level) * 0.0008f;
        st.ab += (afterburner.load(std::memory_order_relaxed) - st.ab) * 0.0006f;

        float ct = clickTrigger_.exchange(0.0f, std::memory_order_relaxed);
        if (ct > 0.0f) st.clickVal = 1.0f;

        st.lp += (n - st.lp) * (0.08f + 0.2f * st.level);
        st.lp2 += (n - st.lp2) * 0.03f;
        st.whine += (500.0f + 1500.0f * st.level) * kSynthDt;
        st.whine -= std::floor(st.whine);

        float x = st.lp * 0.22f * st.level + st.lp2 * 0.9f * st.ab + std::sin(st.whine * 2.0f * kPi) * 0.012f * st.level;
        x += (n - st.lp) * 0.05f * rain.load(std::memory_order_relaxed);

        // Rotary cannon (~70 shots/s tearing buzz with Doppler and distance dulling)
        float gWant = guns.load(std::memory_order_relaxed);
        float gpWant = gunPitch.load(std::memory_order_relaxed);
        if (st.gun < 0.001f) st.gunPitch = gpWant;
        st.gun += (gWant - st.gun) * 0.012f;
        st.gunPitch += (gpWant - st.gunPitch) * 0.004f;
        st.gunPhase += 70.0f * st.gunPitch * kSynthDt;
        st.gunLP += (n - st.gunLP) * std::min(0.95f, 0.5f * st.gunPitch);
        st.gunPhase -= std::floor(st.gunPhase);
        st.gunDull += ((st.gunLP * 0.75f + (st.gunPhase < 0.3f ? 0.6f : -0.25f)) * (1.0f - st.gunPhase) * st.gun * 0.75f - st.gunDull) * gunOpen;
        x += st.gunDull;

        float hissSum = 0.0f;
        for (int i = 0; i < kVoices; ++i) {
            float hl = hiss_[i * 3].load(std::memory_order_relaxed);
            float hp = hiss_[i * 3 + 1].load(std::memory_order_relaxed);
            float ho = hiss_[i * 3 + 2].load(std::memory_order_relaxed);
            hissSum += st.v[i].next(n, hl, hp, ho);
        }
        x += hissSum * 0.5f;

        for (int k = 0; k < kBlastVoices; ++k) x += st.blasts[k].next(n);
        bool doHush = hush.load(std::memory_order_relaxed);
        for (int k = 0; k < kClapVoices; ++k) {
            if (doHush) st.claps[k].hush();
            x += st.claps[k].next(n);
        }

        x += (n * 0.2f + std::sin(st.t * 2.0f * kPi * 110.0f) * 0.3f) * st.clickVal;
        st.clickVal *= 0.9985f;

        st.t += kSynthDt;
        if (st.t > 60.0f) st.t = 0.0f;

        float freq = 0.0f, gate = 1.0f;
        switch (static_cast<Tone>(tone.load(std::memory_order_relaxed))) {
            case Tone::None: gate = 0.0f; break;
            case Tone::Tracked:
                freq = 780.0f;
                gate = std::fmod(st.t * 3.0f, 1.0f) < 0.3f ? 0.5f : 0.0f;
                break;
            case Tone::Launch:
                freq = std::fmod(st.t * 9.0f, 1.0f) < 0.5f ? 1250.0f : 880.0f;
                break;
            case Tone::PullUp:
                freq = 420.0f + 500.0f * std::fmod(st.t * 2.5f, 1.0f);
                break;
        }
        st.ph1 += freq * kSynthDt;
        st.ph1 -= std::floor(st.ph1);
        float ph2 = st.ph1 < 0.5f ? 1.0f : -1.0f;
        x += ph2 * 0.07f * gate;

        // Nuclear seeker lock-on tone
        float sk = seeker.load(std::memory_order_relaxed);
        if (sk > 0.0f) {
            bool on = sk >= 1.0f;
            st.beat += (3.0f + 11.0f * sk) * kSynthDt;
            st.beat -= std::floor(st.beat);
            st.ph3 += (on ? 1480.0f : 1110.0f) * kSynthDt;
            st.ph3 -= std::floor(st.ph3);
            if (on || st.beat < 0.5f) {
                x += (st.ph3 < 0.5f ? 1.0f : -1.0f) * 0.06f + std::sin(st.ph3 * 2.0f * kPi) * 0.05f;
            }
        } else {
            st.beat = 0.0f;
        }

        st.hold = muted.load(std::memory_order_relaxed)
            ? 0.0f
            : clampf(std::round(x * 128.0f) / 128.0f, -0.9f, 0.9f);
    };

    auto renderFrames = [&](BYTE* data, UINT32 frames, UINT32 sampleRate, UINT32 channels, SampleFmt fmt) {
        collectBangs();
        float gunOpen = Acoustics::openness(gunFar.load(std::memory_order_relaxed));
        const double step = kSynthRate / static_cast<double>(sampleRate);
        if (fmt == SampleFmt::Float32) {
            auto* out = reinterpret_cast<float*>(data);
            for (UINT32 i = 0; i < frames; ++i) {
                while (st.phase >= 1.0) {
                    st.phase -= 1.0;
                    tickSynth(gunOpen);
                }
                st.phase += step;
                float s = st.hold * 0.8f;
                if (channels == 1) {
                    out[i] = s;
                } else {
                    float* dst = out + i * channels;
                    dst[0] = s;
                    dst[1] = s;
                    for (UINT32 c = 2; c < channels; ++c) dst[c] = 0.0f;
                }
            }
        } else {
            auto* out = reinterpret_cast<int16_t*>(data);
            for (UINT32 i = 0; i < frames; ++i) {
                while (st.phase >= 1.0) {
                    st.phase -= 1.0;
                    tickSynth(gunOpen);
                }
                st.phase += step;
                int16_t s = static_cast<int16_t>(st.hold * 0.8f * 32767.0f);
                if (channels == 1) {
                    out[i] = s;
                } else {
                    int16_t* dst = out + i * channels;
                    dst[0] = s;
                    dst[1] = s;
                    for (UINT32 c = 2; c < channels; ++c) dst[c] = 0;
                }
            }
        }
    };

    while (running_.load(std::memory_order_relaxed)) {
        ComPtr<IMMDeviceEnumerator> enumerator;
        ComPtr<IMMDevice> device;
        ComPtr<IAudioClient> client;
        ComPtr<IAudioRenderClient> renderClient;
        WAVEFORMATEX* mixFmt = nullptr;
        HANDLE evt = nullptr;

        bool ok = SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                             IID_PPV_ARGS(enumerator.GetAddressOf()))) &&
                  SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, device.GetAddressOf())) &&
                  SUCCEEDED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                             reinterpret_cast<void**>(client.GetAddressOf()))) &&
                  SUCCEEDED(client->GetMixFormat(&mixFmt)) &&
                  mixFmt != nullptr;

        SampleFmt fmt = ok ? detectFormat(mixFmt) : SampleFmt::Unsupported;
        WAVEFORMATEX fallbackFmt{};
        const WAVEFORMATEX* useFmt = mixFmt;
        DWORD streamFlags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK;

        if (ok && fmt == SampleFmt::Unsupported) {
            fallbackFmt.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
            fallbackFmt.nChannels = 2;
            fallbackFmt.nSamplesPerSec = 48000;
            fallbackFmt.wBitsPerSample = 32;
            fallbackFmt.nBlockAlign = 8;
            fallbackFmt.nAvgBytesPerSec = 48000 * 8;
            useFmt = &fallbackFmt;
            fmt = SampleFmt::Float32;
            streamFlags |= AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
        }

        if (ok) {
            REFERENCE_TIME defPeriod = 0, minPeriod = 0;
            client->GetDevicePeriod(&defPeriod, &minPeriod);
            REFERENCE_TIME bufDur = std::max<REFERENCE_TIME>(600000, defPeriod * 4);
            HRESULT hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, streamFlags, bufDur, 0, useFmt, nullptr);
            if (FAILED(hr) && (streamFlags & AUDCLNT_STREAMFLAGS_EVENTCALLBACK)) {
                streamFlags &= ~AUDCLNT_STREAMFLAGS_EVENTCALLBACK;
                hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, streamFlags, bufDur, 0, useFmt, nullptr);
            }
            ok = SUCCEEDED(hr) && SUCCEEDED(client->GetService(IID_PPV_ARGS(renderClient.GetAddressOf())));
        }

        if (!ok) {
            if (mixFmt) CoTaskMemFree(mixFmt);
            Sleep(250);
            continue;
        }

        UINT32 bufFrames = 0;
        client->GetBufferSize(&bufFrames);
        const UINT32 sampleRate = useFmt->nSamplesPerSec;
        const UINT32 channels = std::max<UINT32>(1, useFmt->nChannels);
        const bool eventDriven = (streamFlags & AUDCLNT_STREAMFLAGS_EVENTCALLBACK) != 0;

        if (eventDriven) {
            evt = CreateEventW(nullptr, FALSE, FALSE, nullptr);
            if (!evt || FAILED(client->SetEventHandle(evt))) {
                if (evt) { CloseHandle(evt); evt = nullptr; }
                CoTaskMemFree(mixFmt);
                Sleep(250);
                continue;
            }
        }

        BYTE* data = nullptr;
        if (bufFrames > 0 && SUCCEEDED(renderClient->GetBuffer(bufFrames, &data))) {
            renderFrames(data, bufFrames, sampleRate, channels, fmt);
            renderClient->ReleaseBuffer(bufFrames, 0);
        }

        if (SUCCEEDED(client->Start())) {
            while (running_.load(std::memory_order_relaxed)) {
                if (eventDriven) WaitForSingleObject(evt, 50);
                else Sleep(10);
                if (!running_.load(std::memory_order_relaxed)) break;

                UINT32 padding = 0;
                HRESULT hr = client->GetCurrentPadding(&padding);
                if (FAILED(hr)) break;
                if (padding >= bufFrames) continue;

                UINT32 avail = bufFrames - padding;
                hr = renderClient->GetBuffer(avail, &data);
                if (FAILED(hr)) break;
                renderFrames(data, avail, sampleRate, channels, fmt);
                hr = renderClient->ReleaseBuffer(avail, 0);
                if (FAILED(hr)) break;
            }
            client->Stop();
        }

        if (evt) CloseHandle(evt);
        if (mixFmt) CoTaskMemFree(mixFmt);
        if (running_.load(std::memory_order_relaxed)) Sleep(150);
    }

    CoUninitialize();
}

} // namespace dws

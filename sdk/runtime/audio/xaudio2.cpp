// mixer output through XAudio2
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <xaudio2.h>

#include <thread>
#include <vector>

#include <algorithm>

#include "app/app.h"
#include "app/recorder.h"
#include "app/story_moments.h"
#include "audio/audio.h"
#include "core/agent.h"
#include "core/log.h"
#include <chrono>

namespace audio {

void StartOutput(std::function<void(float*, uint32_t)> render) {
    // usm-recomp agent mode: no sound on the desktop; the mixer is still run at real time and its output dropped
    if (agent::On()) {
        std::thread([render] {
            constexpr uint32_t kFrames = kRate / 100;
            std::vector<float> buf(kFrames * 2);
            auto next = std::chrono::steady_clock::now();
            for (;;) {
                render(buf.data(), kFrames);
                app::moments::Mix(buf.data(), kFrames, kRate);
                app::recorder::GameSound(buf.data(), kFrames);
                next += std::chrono::milliseconds(10);
                std::this_thread::sleep_until(next);
            }
        }).detach();
        LOGI("audio: agent mode, output muted");
        return;
    }
    std::thread([render] {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        IXAudio2* xa = nullptr;
        IXAudio2MasteringVoice* master = nullptr;
        IXAudio2SourceVoice* voice = nullptr;
        WAVEFORMATEX wf{};
        wf.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
        wf.nChannels = 2;
        wf.nSamplesPerSec = kRate;
        wf.wBitsPerSample = 32;
        wf.nBlockAlign = 8;
        wf.nAvgBytesPerSec = kRate * 8;
        if (FAILED(XAudio2Create(&xa, 0, XAUDIO2_DEFAULT_PROCESSOR)) || FAILED(xa->CreateMasteringVoice(&master)) ||
            FAILED(xa->CreateSourceVoice(&voice, &wf))) {
            LOGE("audio: XAudio2 unavailable, no sound");
            return;
        }
        voice->Start();
        constexpr uint32_t kFrames = kRate / 100;
        constexpr uint32_t kMinQueued = 3;
        constexpr uint32_t kMaxQueued = 10;
        // one slot more than can be queued, so the one rendered is never one XAudio2 still reads
        constexpr uint32_t kSlots = kMaxQueued + 1;
        std::vector<float> bufs(kSlots * kFrames * 2);
        uint32_t depth = kMinQueued;
        for (uint32_t n = 0;;) {
            XAUDIO2_VOICE_STATE st;
            voice->GetState(&st, XAUDIO2_VOICE_NOSAMPLESPLAYED);
            // a starved voice crackles: queue one buffer more each time, up to kMaxQueued
            if (n && !st.BuffersQueued && depth < kMaxQueued) {
                depth++;
                LOGI("audio: output starved, queueing %u ms", depth * 10);
            }
            if (st.BuffersQueued >= depth) {
                Sleep(2);
                continue;
            }
            float* b = &bufs[(n % kSlots) * kFrames * 2];
            render(b, kFrames);
            app::moments::Mix(b, kFrames, kRate);
            app::recorder::GameSound(b, kFrames);  // before the volume: a video is as loud however loud the player listens
            // usm-recomp: the settings menu's volume, and silence while another program is in front if asked
            {
                const app::Settings& st = app::Get();
                float target = float(std::min(st.volume, 100u)) / 100.0f;
                if (st.mute_in_background) {
                    DWORD pid = 0;
                    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
                    if (pid != GetCurrentProcessId()) target = 0;
                }
                // eased over the buffer, so a change makes no click
                static float gain = 1.0f;
                if (gain != 1.0f || target != 1.0f) {
                    float step = (target - gain) / float(kFrames);
                    for (uint32_t i = 0; i < kFrames; i++, gain += step) {
                        b[i * 2] *= gain;
                        b[i * 2 + 1] *= gain;
                    }
                    gain = target;
                }
            }
            XAUDIO2_BUFFER xb{};
            xb.AudioBytes = kFrames * 8;
            xb.pAudioData = reinterpret_cast<const BYTE*>(b);
            voice->SubmitSourceBuffer(&xb);
            n++;  // only a submitted buffer takes a slot, XAudio2 still reads the queued ones
        }
    }).detach();
}

}  // namespace audio

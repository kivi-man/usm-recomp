// The microphone (microphone.h). In agent mode no real one is ever opened: a made-up tone comes in its place, from a clock
// that runs a little fast, as a device's own clock does.
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <initguid.h>

#include <audioclient.h>
#include <propsys.h>
#include <propkeydef.h>
#include <functiondiscoverykeys_devpkey.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <mutex>
#include <thread>

#include "audio/audio.h"
#include "audio/microphone.h"
#include "core/agent.h"
#include "core/log.h"

using Microsoft::WRL::ComPtr;

namespace audio::microphone {
namespace {

std::string Utf8(const wchar_t* w) {
    std::string s(size_t(std::max(1, WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr))) - 1, 0);
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), int(s.size()) + 1, nullptr, nullptr);
    return s;
}
std::wstring Wide(const std::string& s) {
    std::wstring w(size_t(std::max(1, MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0))) - 1, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), int(w.size()) + 1);
    return w;
}

struct Com {
    const bool in = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    ~Com() { if (in) CoUninitialize(); }
};

std::mutex g_lock;
std::thread g_thread;
std::atomic<bool> g_run{false}, g_hears{false};
HANDLE g_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);

double Now() {
    LARGE_INTEGER t, f;
    QueryPerformanceCounter(&t), QueryPerformanceFrequency(&f);
    return double(t.QuadPart) / double(f.QuadPart);
}

using Take = std::function<void(const float*, uint32_t, double)>;

// until it goes away, or the chosen one is back when this is only its stand-in
void Listen(IMMDeviceEnumerator* all, const std::wstring& id, const Take& take) {
    ComPtr<IMMDevice> d;
    DWORD state = 0;
    bool chosen = !id.empty() && SUCCEEDED(all->GetDevice(id.c_str(), &d)) && SUCCEEDED(d->GetState(&state)) && state == DEVICE_STATE_ACTIVE;
    if (!chosen) {
        d.Reset();
        if (FAILED(all->GetDefaultAudioEndpoint(eCapture, eConsole, &d))) return;
    }
    wchar_t* now = nullptr;
    d->GetId(&now);
    const std::wstring mine = now ? now : L"";
    CoTaskMemFree(now);
    ComPtr<IAudioClient> client;
    ComPtr<IAudioCaptureClient> in;
    WAVEFORMATEX wf{WAVE_FORMAT_IEEE_FLOAT, 2, kRate, kRate * 8, 8, 32, 0};
    constexpr DWORD kFlags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
    HRESULT hr = d->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &client);
    if (SUCCEEDED(hr)) hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, kFlags, 1000000, 0, &wf, nullptr);
    if (SUCCEEDED(hr)) hr = client->SetEventHandle(g_wake);
    if (SUCCEEDED(hr)) hr = client->GetService(IID_PPV_ARGS(&in));
    if (SUCCEEDED(hr)) hr = client->Start();
    if (FAILED(hr)) {
        LOG_FIRST(8, "microphone: does not open, 0x%08lX", hr);
        return;
    }
    LOGI("microphone: open%s", !id.empty() && !chosen ? ", Windows' own in place of the chosen one" : "");
    g_hears = true;
    std::vector<float> none;
    for (double looked = Now(); g_run;) {
        WaitForSingleObject(g_wake, 200);
        UINT32 n = 0;
        while (g_run && SUCCEEDED(hr = in->GetNextPacketSize(&n)) && n) {
            BYTE* p = nullptr;
            DWORD flags = 0;
            UINT64 qpc = 0;
            if (FAILED(hr = in->GetBuffer(&p, &n, &flags, nullptr, &qpc))) break;
            const double when = flags & AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR ? Now() - double(n) / kRate : double(qpc) / 1e7;
            if (flags & AUDCLNT_BUFFERFLAGS_SILENT) none.assign(size_t(n) * 2, 0), take(none.data(), n, when);
            else take(reinterpret_cast<const float*>(p), n, when);
            in->ReleaseBuffer(n);
        }
        if (FAILED(hr)) break;  // unplugged
        if (Now() - looked < 2) continue;
        looked = Now();
        if (!id.empty() && !chosen) {
            ComPtr<IMMDevice> back;
            if (SUCCEEDED(all->GetDevice(id.c_str(), &back)) && SUCCEEDED(back->GetState(&state)) && state == DEVICE_STATE_ACTIVE) break;
        } else if (id.empty()) {  // Windows' choice may have become another
            ComPtr<IMMDevice> best;
            wchar_t* w = nullptr;
            if (SUCCEEDED(all->GetDefaultAudioEndpoint(eCapture, eConsole, &best)) && SUCCEEDED(best->GetId(&w)) && w) {
                const bool other = mine != w;
                CoTaskMemFree(w);
                if (other) break;
            }
        }
    }
    client->Stop();
    g_hears = false;
}

void MadeUp(const Take& take) {
    constexpr uint32_t n = kRate / 100;
    std::vector<float> b(n * 2);
    const double from = Now(), speed = 1.0003;  // 300 parts in a million fast
    g_hears = true;
    for (uint64_t k = 0; g_run; k++) {
        const double when = from + double(k * n) / kRate / speed;
        for (uint32_t i = 0; i < n; i++) {  // a tick of 50 ms at each whole second of the computer's clock
            const double t = when + double(i) / kRate / speed, s = t - std::floor(t);
            b[i * 2] = b[i * 2 + 1] = s < 0.05 ? float(0.5 * std::sin(s * 6.283185307 * 1000)) : 0.0f;
        }
        while (g_run && Now() < when + 0.01) Sleep(1);
        take(b.data(), n, when);
    }
    g_hears = false;
}

}  // namespace

std::vector<Device> Devices() {
    static std::mutex m;
    static std::vector<Device> found;
    static double looked = -100;
    static bool looking = false;
    std::lock_guard lock(m);
    if (agent::On()) return {{"made-up", "Microphone (USB Audio)"}};
    if (!looking && Now() - looked > 3) {
        looking = true;
        std::thread([] {
            Com com;
            std::vector<Device> list;
            ComPtr<IMMDeviceEnumerator> all;
            ComPtr<IMMDeviceCollection> some;
            UINT n = 0;
            if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&all))) &&
                SUCCEEDED(all->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, &some)))
                some->GetCount(&n);
            for (UINT i = 0; i < n; i++) {
                ComPtr<IMMDevice> d;
                ComPtr<IPropertyStore> store;
                wchar_t* id = nullptr;
                PROPVARIANT v;
                PropVariantInit(&v);
                if (SUCCEEDED(some->Item(i, &d)) && SUCCEEDED(d->GetId(&id)) && SUCCEEDED(d->OpenPropertyStore(STGM_READ, &store)) &&
                    SUCCEEDED(store->GetValue(PKEY_Device_FriendlyName, &v)) && v.vt == VT_LPWSTR)
                    list.push_back({Utf8(id), Utf8(v.pwszVal)});
                PropVariantClear(&v);
                CoTaskMemFree(id);
            }
            std::lock_guard lock(m);
            found = std::move(list), looked = Now(), looking = false;
        }).detach();
    }
    return found;
}

void Start(const std::string& id, Take take) {
    Stop();
    std::lock_guard lock(g_lock);
    g_run = true;
    g_thread = std::thread([id = Wide(id), take = std::move(take)] {
        if (agent::On()) return MadeUp(take);
        Com com;
        ComPtr<IMMDeviceEnumerator> all;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&all)))) return;
        while (g_run) {
            Listen(all.Get(), id, take);
            for (int i = 0; i < 10 && g_run; i++) Sleep(50);
        }
    });
}

void Stop() {
    std::lock_guard lock(g_lock);
    g_run = false;
    SetEvent(g_wake);
    if (g_thread.joinable()) g_thread.join();
}

bool Hears() { return g_hears; }

}  // namespace audio::microphone
#endif

// Video recording (recorder.h).
//
// The renderer draws the frame a second time into one of a few textures shared with a small Direct3D 11 device, and goes on;
// nothing waits for anything there. The encoding thread takes them one after another through the card's encoder
// (video_encoder.h), the writing thread puts pictures and sounds in the file (mp4.h) a second at a time.
//
// Times: a picture's number is its time from the first one on, times the video's rate; the game is held to that rate or a
// whole part of it, so each of its pictures becomes one of the video. Where the game shows none in time the last one is
// repeated. Where the encoder or the disk is behind, pictures are left out before they are coded and the one before stays
// longer. Sounds are put at their own time the same way; a sound card's clock is not the computer's, so what they drift
// apart is taken up by playing them faster or slower by less than a thousandth.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <initguid.h>

#include <d3d12.h>
#include <dxgi1_4.h>
#include <knownfolders.h>
#include <mferror.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wmcodecdsp.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include <imgui.h>

#include "app/app.h"
#include "app/menu_look.h"
#include "app/mf.h"
#include "app/mp4.h"
#include "app/perf.h"
#include "app/recorder.h"
#include "app/video_encoder.h"
#include "audio/audio.h"
#include "audio/microphone.h"
#include "core/agent.h"
#include "core/log.h"

#pragma comment(lib, "wmcodecdspuuid")
#pragma comment(lib, "shell32")

using Microsoft::WRL::ComPtr;

namespace app::recorder {
namespace {

constexpr uint64_t kKeepFree = 2ull << 30;        // of the disk
constexpr int kTextures = 6;                      // pictures between the renderer and the encoder
constexpr int kSettle = 8;                        // frames after the game's size changed before the first is taken
constexpr size_t kMostWaiting = size_t(384) << 20;  // bytes a slow disk may owe
constexpr double kSoundAfter = 0.02;              // a sound is mixed this much before its picture is shown
constexpr uint32_t kGuestWidth = 640;
constexpr uint32_t kAacFrame = 1024;

double Now() {
    static const double f = [] { LARGE_INTEGER q; QueryPerformanceFrequency(&q); return double(q.QuadPart); }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return double(t.QuadPart) / f;
}
std::wstring Wide(const std::string& s) {
    std::wstring w(size_t(std::max(1, MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0))) - 1, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), int(w.size()) + 1);
    return w;
}
std::string Utf8(const std::wstring& w) {
    std::string s(size_t(std::max(1, WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr))) - 1, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, s.data(), int(s.size()) + 1, nullptr, nullptr);
    return s;
}
std::string Clock(double seconds) {
    const int s = int(seconds);
    char b[32];
    if (s >= 3600) std::snprintf(b, sizeof b, "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
    else std::snprintf(b, sizeof b, "%02d:%02d", s / 60, s % 60);
    return b;
}

// ---- what is said on the screen ----

struct Notice {
    std::string head, body;  // English, shown in the menu's language; body: as it is, after its own words
    std::string words;
    double at = -100;
    bool bad = false;
};
std::mutex g_say_lock;
Notice g_say;
void Say(const char* head, const char* words = "", const std::string& body = {}, bool bad = false) {
    std::lock_guard lock(g_say_lock);
    g_say = {head, body, words, Now(), bad};
    LOGI("recorder: %s %s %s", head, words, body.c_str());
    if (agent::On()) agent::Out("recorder: %s | %s | %s", head, words, body.c_str());
}

// ---- a sound on the recording's time ----

constexpr int kTaps = 32;
const std::vector<float>& Sinc() {  // 257 places between two samples, kTaps for each
    static const std::vector<float> table = [] {
        std::vector<float> t(257 * kTaps);
        for (int p = 0; p <= 256; p++) {
            double sum = 0;
            for (int k = 0; k < kTaps; k++) {
                const double x = k - (kTaps / 2 - 1) - p / 256.0, a = 3.14159265358979 * x;
                const double w = 0.5 + 0.5 * std::cos(a / (kTaps / 2));
                t[size_t(p * kTaps + k)] = float((x == 0 ? 1 : std::sin(a) / a) * w);
                sum += t[size_t(p * kTaps + k)];
            }
            for (int k = 0; k < kTaps; k++) t[size_t(p * kTaps + k)] = float(t[size_t(p * kTaps + k)] / sum);
        }
        return t;
    }();
    return table;
}

class Line {
public:
    // stereo, when: seconds from the recording's start
    void Push(const float* p, uint32_t n, double when) {
        const double off = when * audio::kRate - End();
        if (!began_ || std::fabs(off) > audio::kRate / 10) {  // a hole, or the first
            if (off > 0) {
                Silence(uint64_t(off + 0.5));
            } else {
                const uint32_t skip = uint32_t(std::min<double>(n, -off));
                p += skip * 2, n -= skip;
                if (!n) return;
            }
            began_ = true, off_ = 0, bend_ = 0;
        } else {
            off_ += (off - off_) * 0.01;
            if (std::fabs(off_) > most_) most_ = std::fabs(off_);
            if (std::fabs(off_) > 240) bend_ = std::clamp(off_ / audio::kRate * 0.1, -0.0009, 0.0009);
            else if (std::fabs(off_) < 24) bend_ = 0;
        }
        in_.insert(in_.end(), p, p + size_t(n) * 2);
        Work();
    }
    // silence up to that time, when nothing came
    void Fill(double when) {
        const double off = when * audio::kRate - End();
        if (off >= 1) Silence(uint64_t(off)), Work(), began_ = false;
    }
    std::vector<float> out;  // ready
    double Off() const { return off_ / audio::kRate; }
    double Most() const { return most_ / audio::kRate; }

private:
    double End() const { return double(made_) + (double(in_.size() / 2) - at_ - kTaps / 2); }
    void Silence(uint64_t n) { in_.insert(in_.end(), size_t(n) * 2, 0.0f); }
    void Work() {
        const auto& t = Sinc();
        const size_t have = in_.size() / 2;
        const double step = 1 - bend_;
        while (at_ + kTaps / 2 + 1 <= double(have)) {
            const size_t i = size_t(at_);
            const double part = (at_ - double(i)) * 256;
            const int p = int(part);
            const float mix = float(part - p);
            float l = 0, r = 0;
            if (part == 0) {
                l = in_[i * 2], r = in_[i * 2 + 1];
            } else {
                const float *a = &t[size_t(p * kTaps)], *b = a + kTaps, *s = &in_[(i - (kTaps / 2 - 1)) * 2];
                for (int k = 0; k < kTaps; k++) {
                    const float w = a[k] + (b[k] - a[k]) * mix;
                    l += s[k * 2] * w, r += s[k * 2 + 1] * w;
                }
            }
            out.push_back(l), out.push_back(r);
            made_++, at_ += step;
        }
        if (const size_t old = size_t(at_) - (kTaps / 2 - 1); old > 4096) {
            in_.erase(in_.begin(), in_.begin() + ptrdiff_t(old * 2));
            at_ -= double(old);
        }
    }
    std::vector<float> in_ = std::vector<float>(kTaps, 0.0f);  // kTaps / 2 samples before the first
    double at_ = kTaps / 2;                                    // the next one's place in it
    uint64_t made_ = 0;
    double off_ = 0, bend_ = 0, most_ = 0;
    bool began_ = false;
};

// Windows' AAC encoder
class Aac {
public:
    bool Open() {
        ComPtr<IMFMediaType> in, out;
        const mf::Calls* m = mf::Get();
        if (!m || FAILED(CoCreateInstance(CLSID_AACMFTEncoder, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&mft_)))) return false;
        m->CreateMediaType(&in), m->CreateMediaType(&out);
        for (auto* t : {in.Get(), out.Get()}) {
            t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
            t->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
            t->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, audio::kRate);
            t->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
        }
        in->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
        in->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 4);
        in->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, audio::kRate * 4);
        out->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_AAC);
        out->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 24000);  // 192 kbit/s, its most
        return SUCCEEDED(mft_->SetOutputType(0, out.Get(), 0)) && SUCCEEDED(mft_->SetInputType(0, in.Get(), 0)) &&
               SUCCEEDED(mft_->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0));
    }
    // n samples of 16 bit stereo; each finished frame to take
    template <class F> void Put(const int16_t* p, uint32_t n, F&& take) {
        ComPtr<IMFSample> s;
        ComPtr<IMFMediaBuffer> b;
        BYTE* to = nullptr;
        mf::Get()->CreateSample(&s), mf::Get()->CreateMemoryBuffer(n * 4, &b);
        b->Lock(&to, nullptr, nullptr);
        std::memcpy(to, p, n * 4);
        b->Unlock(), b->SetCurrentLength(n * 4), s->AddBuffer(b.Get());
        s->SetSampleTime(LONGLONG(given_ * 10000000 / audio::kRate));
        s->SetSampleDuration(LONGLONG(uint64_t(n) * 10000000 / audio::kRate));
        given_ += n;
        if (mft_->ProcessInput(0, s.Get(), 0) == MF_E_NOTACCEPTING) Get(take), mft_->ProcessInput(0, s.Get(), 0);
        Get(take);
    }
    template <class F> void End(F&& take) {
        mft_->ProcessMessage(MFT_MESSAGE_NOTIFY_END_OF_STREAM, 0);
        mft_->ProcessMessage(MFT_MESSAGE_COMMAND_DRAIN, 0);
        Get(take);
    }

private:
    template <class F> void Get(F&& take) {
        for (;;) {
            ComPtr<IMFSample> s;
            ComPtr<IMFMediaBuffer> b;
            mf::Get()->CreateSample(&s), mf::Get()->CreateMemoryBuffer(8192, &b), s->AddBuffer(b.Get());
            MFT_OUTPUT_DATA_BUFFER o{};
            o.pSample = s.Get();
            DWORD status = 0, n = 0;
            const HRESULT hr = mft_->ProcessOutput(0, 1, &o, &status);
            if (o.pEvents) o.pEvents->Release();
            if (FAILED(hr)) return;
            BYTE* p = nullptr;
            b->Lock(&p, nullptr, &n);
            if (n) take(p, n);
            b->Unlock();
        }
    }
    ComPtr<IMFTransform> mft_;
    uint64_t given_ = 0;
};

// ---- the kinds of recording ----

struct Kind {
    uint32_t height;  // 0 the screen's
    uint32_t fps;
    int qp, qp_big;
    uint32_t most_mbps;
};
constexpr Kind kKinds[kQualities] = {{1080, 30, 25, 25, 25}, {1080, 60, 23, 23, 50}, {0, 60, 20, 20, 120}, {0, 60, 14, 17, 400}};

struct Plan {
    uint32_t quality = kHigh, bigger = 0;
    video::Format video;
    float scale = 0;
};

Plan MakePlan(uint32_t quality, uint32_t bigger, uint32_t shown_w, uint32_t shown_h) {
    const Kind& k = kKinds[std::min<uint32_t>(quality, kQualities - 1)];
    Plan p;
    p.quality = quality;
    p.bigger = k.height ? 0 : std::min(bigger, 2u);
    double h = shown_h, w = shown_w;
    if (k.height && h > k.height) w = w * k.height / h, h = k.height;
    if (p.bigger) w *= p.bigger == 1 ? 1.5 : 2, h *= p.bigger == 1 ? 1.5 : 2;
    video::Format& f = p.video;
    f.w = uint32_t(std::lround(w)) & ~1u, f.h = uint32_t(std::lround(h)) & ~1u;
    f.fps = k.fps;
    f.qp = p.bigger ? k.qp_big : k.qp;
    f.most_mbps = p.bigger ? 500 : k.most_mbps;
    f.hevc = quality == kBest || p.bigger || f.w > 4096 || f.h > 4096;
    // as careful as the encoder can be and still keep up, with a third to spare: a 30 series NVIDIA card codes 290 million
    // pixels a second at 100, 770 at 66, 1900 at 33
    const double rate = double(f.w) * f.h * f.fps / 1e6;
    f.care = quality == kBest && rate < 222 ? 100 : rate < 560 ? 66 : 33;
    // the game is 640 of its own pixels across whatever the screen: the best quality draws every column of the video
    if (quality == kBest || p.bigger) p.scale = float(f.w) / kGuestWidth;
    return p;
}

// ---- one recording ----

struct Sound {
    std::mutex lock;
    struct Block {
        std::vector<float> s;
        double when;  // Now's
    };
    std::deque<Block> in;
};

struct Session {
    Plan plan;
    uint32_t shown_w = 0, shown_h = 0;
    std::filesystem::path file;
    std::string mic_id;
    std::string names[3];
    ComPtr<ID3D12Device> dev;
    LUID card{};

    struct Slot {
        ComPtr<ID3D12Resource> t;
        HANDLE shared = nullptr;
        uint64_t free = 0;  // when done reaches this; ~0: on its way
    } slots[kTextures];
    ComPtr<ID3D12Fence> drawn, done;
    HANDLE drawn_shared = nullptr, done_shared = nullptr;
    uint64_t drawn_value = 0, done_value = 0;

    struct Job {
        int slot;
        uint64_t wait, free;
        int64_t index;
        bool behind;  // pictures before it were left out on purpose
    };
    std::mutex lock;
    std::condition_variable wake;
    std::deque<Job> jobs;
    std::deque<video::Packet> packets;
    size_t waiting = 0;  // bytes in packets
    bool end = false, coded = false;
    std::vector<uint8_t> config;

    std::atomic<bool> ready{false}, failed{false}, over{false};
    std::string why;
    std::atomic<double> from{0};  // Now of picture 0
    std::atomic<int64_t> last{-1};
    std::atomic<uint64_t> bytes{0};
    std::atomic<uint32_t> lost{0}, late{0};
    double seconds = 0, most_off[2] = {};
    bool disk_full = false;

    // the renderer's
    int64_t step = 1;
    bool behind = false;
    int pending = -1;
    int64_t pending_index = 0;
    int slow = 0, looked = 0;

    std::thread coder;

    ~Session() {
        for (Slot& s : slots)
            if (s.shared) CloseHandle(s.shared);
        if (drawn_shared) CloseHandle(drawn_shared);
        if (done_shared) CloseHandle(done_shared);
    }
    bool Textures();
    void Code();
    void Write();
};

std::atomic<bool> g_want{false};
std::atomic<bool> g_mic{false};
std::mutex g_session_lock;            // of the pointer
std::shared_ptr<Session> g_session;
std::atomic<bool> g_live{false};      // sounds are wanted
std::atomic<uint32_t> g_rate{0};      // the video's, while one is made
std::atomic<float> g_scale{0};
std::atomic<double> g_loop{0};         // the rate of the game's own loop, 0 in films and loading screens
std::atomic<int> g_finishing{0};
Sound g_game_sound, g_mic_sound;

void Take(Sound& s, const float* p, uint32_t n, double when) {
    Sound::Block b{{p, p + size_t(n) * 2}, when};
    std::lock_guard lock(s.lock);
    if (s.in.size() < 3000) s.in.push_back(std::move(b));
}

bool Session::Textures() {
    D3D12_HEAP_PROPERTIES hp{D3D12_HEAP_TYPE_DEFAULT};
    D3D12_RESOURCE_DESC d{};
    d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    d.Width = plan.video.w, d.Height = plan.video.h;
    d.DepthOrArraySize = d.MipLevels = 1;
    d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET | D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS;
    for (Slot& s : slots) {
        if (s.shared) CloseHandle(std::exchange(s.shared, nullptr));  // a try before this one
        if (FAILED(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_SHARED, &d, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&s.t))) ||
            FAILED(dev->CreateSharedHandle(s.t.Get(), nullptr, GENERIC_ALL, nullptr, &s.shared)))
            return false;
    }
    return SUCCEEDED(dev->CreateFence(0, D3D12_FENCE_FLAG_SHARED, IID_PPV_ARGS(&drawn))) &&
           SUCCEEDED(dev->CreateFence(0, D3D12_FENCE_FLAG_SHARED, IID_PPV_ARGS(&done))) &&
           SUCCEEDED(dev->CreateSharedHandle(drawn.Get(), nullptr, GENERIC_ALL, nullptr, &drawn_shared)) &&
           SUCCEEDED(dev->CreateSharedHandle(done.Get(), nullptr, GENERIC_ALL, nullptr, &done_shared));
}

// graphics memory still to be had
bool Room(LUID card, uint64_t need) {
    ComPtr<IDXGIFactory4> f;
    ComPtr<IDXGIAdapter3> a;
    DXGI_QUERY_VIDEO_MEMORY_INFO v{};
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&f))) || FAILED(f->EnumAdapterByLuid(card, IID_PPV_ARGS(&a))) ||
        FAILED(a->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &v)))
        return true;
    LOGI("recorder: graphics memory %llu of %llu MB used, about %llu more", v.CurrentUsage >> 20, v.Budget >> 20, need >> 20);
    if (agent::On() && agent::Knob("recnoroom") > 0) return false;
    return v.CurrentUsage + need < v.Budget;
}

// the encoding thread, from the start to the finished file
void Session::Code() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    std::unique_ptr<video::Encoder> e;
    auto out = [&](video::Packet&& p) {
        std::lock_guard hold(lock);
        if (config.empty()) config = e->config;
        waiting += p.data.size();
        packets.push_back(std::move(p));
        wake.notify_all();
    };
    auto open = [&] {
        e = video::Open(card, plan.video, out, why);
        if (!e && plan.video.hevc && plan.video.w <= 4096 && plan.video.h <= 4096) {  // an older card: H.264 then
            plan.video.hevc = false;
            e = video::Open(card, plan.video, out, why);
        }
        if (e && !Textures()) e.reset(), why = "no graphics memory";
    };
    open();
    if (!e && plan.bigger) {  // too big for this encoder or this card's memory
        LOGW("recorder: not at %ux%u: %s", plan.video.w, plan.video.h, why.c_str());
        plan = MakePlan(plan.quality, 0, shown_w, shown_h);
        if (std::lock_guard hold(lock); !end) g_scale = plan.scale;
        Say("Recording started", "This graphics card cannot make the bigger picture: as big as the screen", {}, true);
        open();
    }
    std::vector<HANDLE> all;
    for (Slot& s : slots) all.push_back(s.shared);
    if (e && !e->Inputs(all, drawn_shared, done_shared)) e.reset(), why = "the renderer's pictures cannot be shared";
    std::thread writer;
    if (!e) {
        failed = true;
    } else {
        writer = std::thread([this] { Write(); });
        ready = true;
        int64_t before = -1;
        for (;;) {
            Job j;
            {
                std::unique_lock hold(lock);
                wake.wait(hold, [&] { return !jobs.empty() || end; });
                if (jobs.empty()) break;
                j = jobs.front(), jobs.pop_front();
            }
            // the game had none in time: the last once more. After a long stop, or when there is no time for it, that one lasts
            const int64_t gap = j.index - before - 1;
            if (gap > 0 && gap <= plan.video.fps / 2 && !j.behind && e->Waiting() < 4)
                for (int64_t i = 1; i <= gap && !failed; i++)
                    if (!e->Repeat(before + i)) failed = true;
            if (failed || !e->Put(j.slot, j.wait, j.free, j.index)) {
                failed = true;
                break;
            }
            before = j.index;
        }
        if (!e->Finish()) failed = true;
        {
            std::lock_guard hold(lock);
            coded = true;
        }
        wake.notify_all();
        writer.join();
        // the renderer's last lists are done with the textures
        if (HANDLE ev = CreateEventW(nullptr, FALSE, FALSE, nullptr)) {
            if (SUCCEEDED(drawn->SetEventOnCompletion(drawn_value, ev))) WaitForSingleObject(ev, 2000);
            CloseHandle(ev);
        }
        e.reset();
    }
    over = true;
    CoUninitialize();
}

// the writing thread
void Session::Write() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    mp4::Writer w;
    Line lines[2];
    Aac aac[2];
    const bool sound = aac[0].Open() && aac[1].Open();
    if (!sound) LOGE("recorder: no AAC encoder, the video has no sound");
    std::deque<video::Packet> held;
    bool open = false, bad = false, mic_ran = false, mic_ever = false;
    double cut = Now(), safe = cut, disk = 0;
    std::vector<int16_t> pcm(kAacFrame * 2);
    Sound* sounds[2] = {&g_game_sound, &g_mic_sound};

    auto code = [&](int i, bool all) {
        std::vector<float>& s = lines[i].out;
        size_t at = 0;
        for (; s.size() - at >= kAacFrame * 2 || (all && at < s.size()); at += kAacFrame * 2) {
            if (all && s.size() - at < kAacFrame * 2) s.resize(at + kAacFrame * 2, 0.0f);
            for (size_t k = 0; k < kAacFrame * 2; k++) pcm[k] = int16_t(std::lround(std::clamp(s[at + k], -1.0f, 1.0f) * 32767));
            aac[i].Put(pcm.data(), kAacFrame, [&](const BYTE* p, DWORD n) { w.Add(size_t(i) + 1, p, n, kAacFrame, true); });
        }
        s.erase(s.begin(), s.begin() + ptrdiff_t(std::min(at, s.size())));
    };

    for (bool finished = false; !finished;) {
        {
            std::unique_lock hold(lock);
            wake.wait_for(hold, std::chrono::milliseconds(10), [&] { return !packets.empty() || coded; });
            finished = coded;
            while (!packets.empty()) held.push_back(std::move(packets.front())), packets.pop_front();
            waiting = 0;
        }
        if (!open && !config.empty()) {
            const video::Format& f = plan.video;
            std::vector<mp4::Track> tracks(sound ? 3 : 1);
            tracks[0] = {f.hevc ? mp4::Track::kHevc : mp4::Track::kAvc, config, f.fps * 1000, f.w, f.h, 0, names[0]};
            for (size_t i = 1; i < tracks.size(); i++) tracks[i] = {mp4::Track::kAac, {0x11, 0x90}, audio::kRate, 0, 0, 0, names[i]};
            open = w.Open(file, tracks);
            if (!open) bad = true;
        }
        // the microphone runs while it is on, and only then
        if (g_mic != mic_ran && !finished) {
            mic_ran = g_mic;
            if (mic_ran) mic_ever = true, audio::microphone::Start(mic_id, [](const float* p, uint32_t n, double when) { Take(g_mic_sound, p, n, when); });
            else audio::microphone::Stop();
        }
        const double start = from;
        const float loud = float(app::Get().rec_mic_volume) / 100;
        for (int i = 0; i < 2 && sound; i++) {
            std::deque<Sound::Block> in;
            {
                std::lock_guard hold(sounds[i]->lock);
                in.swap(sounds[i]->in);
            }
            if (last < 0) continue;  // no picture yet
            for (Sound::Block& b : in) {
                if (i)
                    for (float& x : b.s) x *= loud;
                lines[i].Push(b.s.data(), uint32_t(b.s.size() / 2), b.when - start + (i ? 0 : kSoundAfter));
            }
            if (!finished) lines[i].Fill(Now() - start - 0.5);
            if (open && !bad) code(i, false);
        }
        while (open && !bad && held.size() > 1) {
            const uint32_t ticks = uint32_t(std::max<int64_t>(held[1].index - held[0].index, 1) * 1000);
            w.Add(0, held[0].data.data(), held[0].data.size(), ticks, held[0].key);
            held.pop_front();
        }
        const double now = Now();
        if (open && !bad && now - cut > 1) cut = now, bad = !w.Cut(), bytes = w.Bytes();
        if (open && !bad && now - safe > 3) safe = now, w.Safe();
        if (now - disk > 2) {
            disk = now;
            ULARGE_INTEGER free{};
            if (GetDiskFreeSpaceExW(file.parent_path().c_str(), &free, nullptr, nullptr) &&
                (free.QuadPart < kKeepFree || (agent::On() && agent::Knob("recfull") > 0)) && !disk_full && !finished)
                disk_full = true, g_want = false;
        }
        if (bad && !failed) {
            LOGE("recorder: the file cannot be written, %lu", GetLastError());
            why = "the file cannot be written";
            failed = true;
        }
    }
    if (mic_ran) audio::microphone::Stop();
    if (open) {
        if (!held.empty()) w.Add(0, held[0].data.data(), held[0].data.size(), 1000, held[0].key);
        seconds = w.Seconds(0);
        for (int i = 0; i < 2 && sound && !bad; i++) {
            lines[i].Fill(seconds);
            lines[i].out.resize(std::min(lines[i].out.size(), size_t(std::max(0.0, (seconds - w.Seconds(size_t(i) + 1)) * audio::kRate)) * 2 + kAacFrame * 2));
            code(i, true);
            aac[i].End([&](const BYTE* p, DWORD n) { w.Add(size_t(i) + 1, p, n, kAacFrame, true); });
            most_off[i] = lines[i].Most();
        }
        if (sound) w.tracks[2].keep = mic_ever;  // no empty track for editors when it was never on
        if (!w.Finish()) failed = true;
        bytes = w.Bytes();
    }
    CoUninitialize();
}

// ---- the renderer's side ----

int g_settle = 0;

void Begin(ID3D12Device* dev, uint32_t shown_w, uint32_t shown_h) {
    auto s = std::make_shared<Session>();
    s->dev = dev, s->card = dev->GetAdapterLuid(), s->shown_w = shown_w, s->shown_h = shown_h;
    std::filesystem::path folder;
    {
        std::lock_guard lock(UiLock());
        const Settings& st = app::Get();
        uint32_t quality = st.rec_quality, bigger = st.rec_bigger;
        if (agent::On() && agent::Knob("recq") > 0) quality = uint32_t(agent::Knob("recq")) - 1, bigger = uint32_t(agent::Knob("recbig"));
        s->plan = MakePlan(quality, bigger, shown_w, shown_h);
        s->mic_id = st.rec_mic_device;
        const char* names[] = {"Picture", "Game sound", "Microphone"};
        for (int i = 0; i < 3; i++) s->names[i] = look::T(names[i]);
        folder = Wide(Folder());
        g_mic = st.rec_mic || (agent::On() && agent::Knob("recmic") > 0);
    }
    // everything at that size: the game's own targets, ours, the encoder's
    const video::Format& f = s->plan.video;
    if (const uint64_t px = uint64_t(f.w) * f.h; s->plan.bigger && !Room(s->card, px * 100)) {
        std::lock_guard lock(UiLock());
        s->plan = MakePlan(s->plan.quality, 0, shown_w, shown_h);
        Say("Recording started", "Not enough graphics memory for the bigger picture: as big as the screen", {}, true);
    } else {
        Say("Recording started");
    }
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    ULARGE_INTEGER free{};
    if (!GetDiskFreeSpaceExW(folder.c_str(), &free, nullptr, nullptr)) return g_want = false, Say("No recording", "The folder is not there:", Utf8(folder.wstring()), true);
    if (free.QuadPart < kKeepFree + (kKeepFree >> 3)) return g_want = false, Say("No recording", "The disk is nearly full.", {}, true);
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t name[96];
    swprintf(name, 96, L"Ultimate Spider-Man %04u-%02u-%02u %02u.%02u.%02u.mp4", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    s->file = folder / name;
    for (Sound* q : {&g_game_sound, &g_mic_sound}) {
        std::lock_guard lock(q->lock);
        q->in.clear();
    }
    g_rate = f.fps, g_rate_held = f.fps == 30 && app::Get().frame_rate == 30 ? 30 : 60;
    g_scale = s->plan.scale;
    g_settle = kSettle;
    g_live = true;
    LOGI("recorder: %ls, %ux%u at %u, %s", s->file.c_str(), f.w, f.h, f.fps, f.hevc ? "HEVC" : "H.264");
    {
        std::lock_guard lock(g_session_lock);
        g_session = s;
    }
    s->coder = std::thread([p = s.get()] { p->Code(); });
}

// no more pictures; the rest beside the game
void End(std::shared_ptr<Session> s) {
    {
        std::lock_guard lock(g_session_lock);
        if (g_session != s) return;  // the other thread was first
        g_finishing++;
        g_session.reset();
    }
    g_want = false, g_rate = 0, g_rate_held = 0;
    {
        std::lock_guard lock(s->lock);
        s->end = true, g_scale = 0;
    }
    s->wake.notify_all();
    std::thread([s] {
        s->coder.join();
        g_live = false;
        const std::string name = Utf8(s->file.filename().wstring());
        const double mb = double(s->bytes) / 1e6;
        char size[64];
        std::snprintf(size, sizeof size, "  %s  %.0f MB", Clock(s->seconds).c_str(), mb);
        LOGR("Recording: %s, %.2f s, %.1f MB, %.1f Mbit/s, %lld pictures, %u left out, %u repeated, sound off by at most %.1f and %.1f ms%s%s",
             name.c_str(), s->seconds, mb, s->seconds > 0 ? mb * 8 / s->seconds : 0, (long long)(s->last + 1), s->lost.load(), s->late.load(),
             s->most_off[0] * 1000, s->most_off[1] * 1000, s->failed ? ", stopped: " : "", s->failed ? s->why.c_str() : "");
        if (agent::On())
            agent::Out("recorded %s | %.2f s %.1f MB %.1f Mbit/s lost %u repeated %u off %.1f %.1f ms failed %d", name.c_str(), s->seconds, mb,
                       s->seconds > 0 ? mb * 8 / s->seconds : 0, s->lost.load(), s->late.load(), s->most_off[0] * 1000, s->most_off[1] * 1000, int(s->failed));
        if (s->failed && s->seconds <= 0) Say("No recording", "This computer could not make the video:", look::T(s->why), true);
        else if (s->failed) Say("Recording stopped", "Something went wrong. Kept so far:", name + size, true);
        else if (s->disk_full) Say("Recording stopped", "The disk is nearly full.", name + size, true);
        else Say("Recording finished", "", name + size);
        g_finishing--;
    }).detach();
}

// ---- the measured sizes, MB a minute at 2560x1440: moving through the city by day (NOTES.md, "Video recording") ----
constexpr double kMeasured[kQualities][3] = {{78, 0, 0}, {136, 0, 0}, {350, 460, 690}, {375, 535, 815}};

}  // namespace

void Toggle() { g_want = !g_want; }
void Microphone(bool on) {
    if (on == g_mic) return;
    g_mic = on;
    Say(on ? "Microphone on" : "Microphone off");
}
bool Recording() {
    std::lock_guard lock(g_session_lock);
    return g_session != nullptr;
}

void Close() {
    g_want = false;
    std::shared_ptr<Session> s;
    {
        std::lock_guard lock(g_session_lock);
        s = g_session;
    }
    if (s) End(s);
    for (int i = 0; i < 800 && g_finishing > 0; i++) Sleep(10);
}

float Scale() { return g_scale; }

double Rate(bool game, double fps) {
    const uint32_t r = g_rate;
    if (r && game) fps = g_rate_held;
    g_loop = game ? fps : 0;
    return fps;
}

void GameSound(const float* stereo, uint32_t frames) {
    if (!g_live) return;
    const double now = Now();
    if (agent::On() && agent::Knob("rectest") > 0) {  // to see how well picture and sound fit: a tone at each whole second
        std::vector<float> b(size_t(frames) * 2);
        for (uint32_t i = 0; i < frames; i++) {
            const double t = now + double(i) / audio::kRate, s = t - std::floor(t);
            b[i * 2] = b[i * 2 + 1] = s < 0.05 ? float(0.5 * std::sin(s * 6.283185307 * 1000)) : 0;
        }
        return Take(g_game_sound, b.data(), frames, now);
    }
    Take(g_game_sound, stereo, frames, now);
}

bool Wants(ID3D12Device* dev, uint32_t shown_w, uint32_t shown_h, Picture& p) {
    std::shared_ptr<Session> s;
    {
        std::lock_guard lock(g_session_lock);
        s = g_session;
    }
    if (!s) {
        if (g_want && !g_finishing && shown_w >= 320 && shown_h >= 240) Begin(dev, shown_w, shown_h);
        return false;
    }
    s->pending = -1;
    if (!g_want || s->failed) return End(s), false;
    if (!s->ready || (g_settle > 0 && g_settle--)) return false;

    // which of the video's pictures this is
    const double now = Now(), fps = s->plan.video.fps;
    int64_t index = 0;
    if (s->last < 0) {
        s->from = now;
    } else {
        const double at = (now - s->from) * fps - double(s->last);  // from the last one
        int64_t step = std::fabs(at - double(s->step)) < 0.9 ? s->step : std::lround(at);
        if (step <= 0) return false;  // the game is faster
        index = s->last + step;
        if (step > 1 && !s->behind) s->late += uint32_t(step - 1);
        // the bigger picture is too much for the card: the game goes back to its size, the video keeps its own
        s->looked++;
        s->slow += g_loop >= fps - 1 && (step > 1 || s->behind);
        if (s->looked >= int(fps * 5)) {
            if (s->plan.bigger && s->slow > s->looked / 4 && g_scale > 0) {
                g_scale = 0;
                Say("Too heavy for this computer", "The game goes back to the screen's size; the recording goes on.", {}, true);
            }
            s->looked = s->slow = 0;
        }
        s->step = std::min<int64_t>(step, 4);
    }
    int free = -1;
    bool full;
    {
        std::lock_guard lock(s->lock);
        full = s->waiting > kMostWaiting;
    }
    if (!full)
        for (int i = 0; i < kTextures && free < 0; i++)
            if (s->done->GetCompletedValue() >= s->slots[i].free) free = i;
    s->last = index;
    if (free < 0) {
        s->lost++, s->behind = true;
        return false;
    }
    s->pending = free, s->pending_index = index;
    p = {s->slots[free].t.Get(), s->plan.video.w, s->plan.video.h};
    if (agent::On() && agent::Knob("rectest") > 0) p.flash = now - std::floor(now) < 0.05 ? 1 : 0;
    return true;
}

void Drawn(ID3D12CommandQueue* queue) {
    std::shared_ptr<Session> s;
    {
        std::lock_guard lock(g_session_lock);
        s = g_session;
    }
    if (!s || s->pending < 0) return;
    const int i = std::exchange(s->pending, -1);
    queue->Signal(s->drawn.Get(), ++s->drawn_value);
    s->slots[i].free = ++s->done_value;
    {
        std::lock_guard lock(s->lock);
        s->jobs.push_back({i, s->drawn_value, s->done_value, s->pending_index, std::exchange(s->behind, false)});
    }
    s->wake.notify_all();
}

// ---- on the screen ----

namespace {

// a key of the settings', pressed since the last look
bool Pressed(KeyAction a, const char* knob) {
    static bool was[kKeyCount] = {};
    static double knobs[kKeyCount] = {};
    if (agent::On()) return std::exchange(knobs[a], agent::Knob(knob)) != agent::Knob(knob);
    const uint32_t vk = app::Get().keys.vk[a];
    const bool down = vk && GetForegroundWindow() == HWND(Window()) && (GetAsyncKeyState(int(vk)) & 0x8000);
    const bool pressed = down && !was[a] && !KeyAwaited();
    was[a] = down;
    return pressed;
}

void MicSign(float x, float y, float s, ImU32 col, bool on) {  // about its middle, s high
    ImDrawList* d = look::g_dl;
    const float u = look::g_u, line = std::max(1.0f, s * 0.11f * u);
    auto sign = [&](float grow, ImU32 c) {
        d->AddRectFilled(look::P(x - s * 0.17f - grow, y - s * 0.5f - grow), look::P(x + s * 0.17f + grow, y + s * 0.12f + grow), c, (s * 0.17f + grow) * u);
        d->PathArcTo(look::P(x, y - s * 0.03f), s * 0.31f * u, 0, 3.14159f);
        d->PathStroke(c, 0, line + grow * 2 * u);
        d->AddLine(look::P(x, y + s * 0.28f), look::P(x, y + s * 0.5f), c, line + grow * 2 * u);
        d->AddLine(look::P(x - s * 0.2f, y + s * 0.5f), look::P(x + s * 0.2f, y + s * 0.5f), c, line + grow * 2 * u);
        if (!on) d->AddLine(look::P(x - s * 0.4f, y - s * 0.45f), look::P(x + s * 0.4f, y + s * 0.45f), c, line * 1.2f + grow * 2 * u);
    };
    sign(1.0f, look::kBlack);
    sign(0, col);
}

}  // namespace

void Draw() {
    using namespace look;
    if (Pressed(kKeyRecord, "reckey")) Toggle();
    if (Pressed(kKeyMicrophone, "mickey")) {
        Settings& st = app::Get();
        st.rec_mic = !st.rec_mic;
        Save();
        if (Recording()) Microphone(st.rec_mic);
        else Say(st.rec_mic ? "Microphone on" : "Microphone off");
    }
    const ImGuiIO& io = ImGui::GetIO();
    g_u = io.DisplaySize.y / 480.0f;
    const float wide = io.DisplaySize.x / g_u;
    g_dl = ImGui::GetForegroundDrawList();

    std::shared_ptr<Session> s;
    {
        std::lock_guard lock(g_session_lock);
        s = g_session;
    }
    if (s && s->last >= 0) {
        const double t = Now() - s->from;
        const std::string time = Clock(t);
        const float h = 17, w = TextWidth(g_text, 0.72f, time) + 26 + 14, x1 = perf::Mode() ? (wide + w) / 2 : wide - 10, x0 = x1 - w, y0 = 8, mid = y0 + h * 0.5f;
        Bar(x0, y0, x1, y0 + h, 4, IM_COL32(24, 12, 18, 205), 1.5f);
        const float beat = 0.72f + 0.28f * float(std::cos(t * 3.14159));
        g_dl->AddCircleFilled(P(x0 + 13, mid), 4.6f * g_u, kBlack);
        g_dl->AddCircleFilled(P(x0 + 13, mid), 3.7f * g_u, IM_COL32(int(255 * beat), 24, 30, 255));
        Text(g_text, 0.72f, x0 + 21, mid - g_text.cell * 0.72f * 0.5f, time, kCream, kCream);
        const bool on = g_mic, hears = !on || audio::microphone::Hears();
        MicSign(x1 - 8, mid, 10.5f, on ? hears ? kYellowBottom : kWarn : kGrey, on);
    }

    Notice n;
    {
        std::lock_guard lock(g_say_lock);
        n = g_say;
    }
    const double age = Now() - n.at, stays = n.body.empty() && n.words.empty() ? 2.6 : 5.0;
    if (n.head.empty() || age > stays) return;
    // it comes in from the right like the game's banners, and goes the same way
    const float in = float(std::clamp(age / 0.18, 0.0, 1.0)), out = float(std::clamp((stays - age) / 0.18, 0.0, 1.0));
    const float k = std::min(in * (2 - in), out * (2 - out));
    const std::string head = Upper(T(n.head.c_str()));
    std::string body = Upper(T(n.words.c_str()));
    if (!body.empty() && !n.body.empty()) body += " ";
    body += n.body;
    const float hs = 0.62f, bs = 0.66f;  // the title's letters stand low in their cell
    const float w = std::max(TextWidth(g_title, hs, head), body.empty() ? 0 : TextWidth(g_text, bs, body)) + 40;
    const float x1 = wide - 10 + (1 - k) * (w + 40), x0 = x1 - w, y0 = 31, y1 = y0 + (body.empty() ? 36.0f : 54.0f);
    Bar(x0 - 4, y0 + 3, x1 - 4, y1 + 3, 9, IM_COL32(0, 0, 0, 120), 0);
    Bar(x0, y0, x1, y1, 9, n.bad ? IM_COL32(92, 40, 14, 250) : IM_COL32(126, 16, 30, 250), 2.5f);
    Text(g_title, hs, x0 + 20, y0 + 13 - g_title.cell * hs * 0.5f, head, kOrangeTop, kOrangeBottom);
    if (!body.empty()) Text(g_text, bs, x0 + 17, y0 + 43 - g_text.cell * bs * 0.5f, body, kCream, kCream);
}

// ---- the settings page's numbers ----

Size Output(uint32_t quality, uint32_t bigger) {
    const Mode m = app::Output();
    const double aspect = Widescreen() ? 16.0 / 9 : 4.0 / 3, w = std::min<double>(m.width, m.height * aspect);
    const Plan p = MakePlan(quality, bigger, uint32_t(w), uint32_t(w / aspect));
    return {p.video.w, p.video.h, p.video.fps};
}

double MegabytesAMinute(uint32_t quality, uint32_t bigger) {
    quality = std::min<uint32_t>(quality, kQualities - 1);
    if (kKinds[quality].height) bigger = 0;
    const Size s = Output(quality, bigger);
    const double at = kKinds[quality].height ? 1920.0 * 1080 : 2560.0 * 1440 * (bigger == 2 ? 4 : bigger == 1 ? 2.25 : 1);
    return kMeasured[quality][std::min(bigger, 2u)] * std::pow(double(s.w) * s.h / at, 0.75);  // fewer pixels, more in each
}

double MinutesLeft(uint32_t quality, uint32_t bigger) {
    static double looked = -100;
    static uint64_t free = 0;
    static std::string where;
    if (const std::string f = Folder(); Now() - looked > 2 || where != f) {
        looked = Now(), where = f;
        std::filesystem::path p = Wide(f);
        ULARGE_INTEGER n{};
        while (!GetDiskFreeSpaceExW(p.c_str(), &n, nullptr, nullptr) && p.has_parent_path() && p != p.parent_path()) p = p.parent_path();
        free = n.QuadPart;
    }
    const double mb = MegabytesAMinute(quality, bigger);
    return mb > 0 && free > kKeepFree ? double(free - kKeepFree) / 1e6 / mb : 0;
}

std::string Folder() {
    if (const std::string& f = app::Get().rec_folder; !f.empty()) return f;
    if (agent::On()) return Utf8((ExeDir() / "videos").wstring());  // tests stay out of the player's folders
    static const std::string def = [] {
        wchar_t* w = nullptr;
        std::filesystem::path p = SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Videos, 0, nullptr, &w)) && w ? std::filesystem::path(w) : ExeDir();
        CoTaskMemFree(w);
        return Utf8((p / "Ultimate Spider-Man").wstring());
    }();
    return def;
}

void ChooseFolder() {
    static std::atomic<bool> up{false};
    if (agent::On() || up.exchange(true)) return;
    std::thread([] {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        ComPtr<IFileOpenDialog> d;
        ComPtr<IShellItem> now, item;
        wchar_t* w = nullptr;
        DWORD o = 0;
        std::string from;
        {
            std::lock_guard lock(UiLock());
            from = Folder();
        }
        if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d)))) {
            d->GetOptions(&o);
            d->SetOptions(o | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
            if (SUCCEEDED(SHCreateItemFromParsingName(Wide(from).c_str(), nullptr, IID_PPV_ARGS(&now)))) d->SetFolder(now.Get());
            if (SUCCEEDED(d->Show(HWND(Window()))) && SUCCEEDED(d->GetResult(&item)) && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &w)) && w) {
                std::lock_guard lock(UiLock());
                app::Get().rec_folder = Utf8(w);
                Save();
                CoTaskMemFree(w);
            }
        }
        up = false;
        CoUninitialize();
    }).detach();
}

}  // namespace app::recorder

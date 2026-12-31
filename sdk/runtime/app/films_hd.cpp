// Upscaled films in the place of the game's (films_hd.h). A thread of the film's own reads its MP4 with Media Foundation's
// source reader (the decoder runs on the processor: 1428x1072 at 30 a second is little work, and no graphics card has to agree) a
// few pictures ahead; the renderer takes the one whose number the game's decoder has reached.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <mutex>
#include <thread>

#include "app/app.h"
#include "app/films_hd.h"
#include "app/mf.h"
#include "core/agent.h"
#include "core/log.h"

using Microsoft::WRL::ComPtr;

namespace films_hd {
namespace {

namespace fs = std::filesystem;
constexpr size_t kAhead = 6;   // pictures kept ready, 6 MB each
constexpr int kLate = 15;      // no picture ready, or no more: the last one stays for this many, then the game's own shows
constexpr DWORD kVideo = DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM);

const fs::path& Folder() {
    static const fs::path dir = [] {
        std::error_code ec;
        if (const char* e = std::getenv("USM_FILMS_HD")) return fs::path(e);  // tests
        for (fs::path at = app::ExeDir();; at = at.parent_path()) {
            if (fs::is_directory(at / "assets" / "films_hd", ec)) return at / "assets" / "films_hd";
            if (!at.has_parent_path() || at.parent_path() == at) return fs::path();
        }
    }();
    return dir;
}

// one row of 4:2:0 as DecodeLevel (gpu/texture.cpp) makes the game's YUY2: BT.601, 16 to 235. u and v: the row's chroma
// already between its two rows, times 4; a chroma sample lies on the left one of its two columns
void Row(uint8_t* out, const uint8_t* y, const int16_t* u, const int16_t* v, uint32_t w) {
    for (uint32_t x = 0; x < w; x++) {
        const uint32_t i = x >> 1, j = i + (x & 1);
        const int c = 298 * (y[x] - 16) + 128, d = (u[i] + u[j]) - 1024, e = (v[i] + v[j]) - 1024;  // chroma times 8
        const int r = (c + ((409 * e) >> 3)) >> 8, g = (c - ((100 * d + 208 * e) >> 3)) >> 8, b = (c + ((516 * d) >> 3)) >> 8;
        out[x * 4] = uint8_t(std::clamp(b, 0, 255));
        out[x * 4 + 1] = uint8_t(std::clamp(g, 0, 255));
        out[x * 4 + 2] = uint8_t(std::clamp(r, 0, 255));
        out[x * 4 + 3] = 255;
    }
}

class Film {
public:
    Film(std::string name, fs::path path) : name_(std::move(name)), path_(std::move(path)), thread_([this] { Run(); }) {}
    ~Film() {
        {
            std::lock_guard lock(m_);
            stop_ = true;
        }
        cv_.notify_all();
        thread_.join();
        LOGI("films_hd: %s: %d pictures shown, %d late, up to number %d%s", name_.c_str(), shown_, late_, last_, failed_ ? ", FAILED" : "");
    }

    void Shown(uint32_t texture, int ms) {
        std::lock_guard lock(m_);
        for (auto& t : times_)
            if (t.first == texture || !t.first) {
                t = {texture, ms};
                return;
            }
    }

    std::shared_ptr<const Picture> For(uint32_t texture) {
        std::lock_guard lock(m_);
        if (failed_ || rate_ <= 0) return nullptr;
        const auto t = std::find_if(std::begin(times_), std::end(times_), [&](auto& p) { return p.first == texture; });
        if (t == std::end(times_)) return nullptr;
        const int n = int(std::lround(t->second * rate_ / 1000));
        if (held_ && held_->number == n) return held_;
        if (n < want_ - 2) again_ = true;  // the film began anew
        if (n != want_) want_ = n, cv_.notify_all();
        while (!ready_.empty() && ready_.front()->number < n) {
            Keep(held_);
            held_ = ready_.front();
            ready_.pop_front();
            cv_.notify_all();
        }
        if (!ready_.empty() && ready_.front()->number == n) {
            Keep(held_);
            held_ = ready_.front();
            ready_.pop_front();
            cv_.notify_all();
            shown_++;
            last_ = n;
            return held_;
        }
        if (!ended_) late_++;  // (some are a few pictures shorter than the game's)
        return held_ && std::abs(n - held_->number) <= kLate ? held_ : nullptr;
    }

private:
    void Keep(const std::shared_ptr<Picture>& p) {
        if (p) spare_.push_back(p);
    }

    std::shared_ptr<Picture> Empty() {
        std::lock_guard lock(m_);
        for (auto it = spare_.begin(); it != spare_.end(); ++it)
            if (it->use_count() == 1) {
                auto p = *it;
                spare_.erase(it);
                return p;
            }
        return std::make_shared<Picture>();
    }

    bool Format(IMFSourceReader* r) {
        ComPtr<IMFMediaType> t;
        UINT32 n = 0, d = 0;
        if (FAILED(r->GetCurrentMediaType(kVideo, &t)) || FAILED(MFGetAttributeSize(t.Get(), MF_MT_FRAME_SIZE, &coded_w_, &coded_h_))) return false;
        w_ = coded_w_, h_ = coded_h_;
        MFVideoArea a{};
        if (SUCCEEDED(t->GetBlob(MF_MT_MINIMUM_DISPLAY_APERTURE, reinterpret_cast<UINT8*>(&a), sizeof a, nullptr)) && a.Area.cx > 0 &&
            a.Area.cy > 0 && !a.OffsetX.value && !a.OffsetY.value)
            w_ = std::min<UINT32>(w_, UINT32(a.Area.cx)), h_ = std::min<UINT32>(h_, UINT32(a.Area.cy));
        if (FAILED(MFGetAttributeRatio(t.Get(), MF_MT_FRAME_RATE, &n, &d)) || !n || !d) return false;
        std::lock_guard lock(m_);
        rate_ = double(n) / d;
        return w_ >= 16 && h_ >= 16 && w_ <= 4096 && h_ <= 4096;
    }

    bool Convert(IMFSample* s, Picture& p) {
        ComPtr<IMFMediaBuffer> b;
        if (FAILED(s->GetBufferByIndex(0, &b))) return false;
        BYTE *top = nullptr, *start = nullptr;
        LONG pitch = 0;
        DWORD bytes = 0;
        ComPtr<IMF2DBuffer2> two;
        const bool flat = FAILED(b.As(&two)) || FAILED(two->Lock2DSize(MF2DBuffer_LockFlags_Read, &top, &pitch, &start, &bytes));
        if (flat) {
            if (FAILED(b->Lock(&top, nullptr, &bytes))) return false;
            pitch = LONG(coded_w_);
        }
        const size_t rows = pitch > 0 ? size_t(bytes) / size_t(pitch) * 2 / 3 : 0;  // the chroma follows them
        const bool good = pitch >= LONG(w_) && rows >= h_;
        if (good) {
            p.width = w_, p.height = h_;
            p.bgra.resize(size_t(w_) * h_ * 4);
            const uint32_t half = (w_ + 1) / 2, lines = (h_ + 1) / 2;
            std::vector<int16_t> u(half + 1), v(half + 1);
            const uint8_t* uv = top + rows * size_t(pitch);
            for (uint32_t y = 0; y < h_; y++) {
                const uint32_t near_row = y / 2, far_row = y & 1 ? std::min(near_row + 1, lines - 1) : near_row ? near_row - 1 : 0;
                const uint8_t *a = uv + size_t(near_row) * size_t(pitch), *c = uv + size_t(far_row) * size_t(pitch);
                for (uint32_t x = 0; x < half; x++) {
                    u[x] = int16_t(3 * a[x * 2] + c[x * 2]);
                    v[x] = int16_t(3 * a[x * 2 + 1] + c[x * 2 + 1]);
                }
                u[half] = u[half - 1], v[half] = v[half - 1];
                Row(&p.bgra[size_t(y) * w_ * 4], top + size_t(y) * size_t(pitch), u.data(), v.data(), w_);
            }
        }
        if (flat) b->Unlock();
        else two->Unlock2D();
        return good;
    }

    void Fail(const char* what, HRESULT hr) {
        LOGW("films_hd: %s: %s (%08lX), the game's own picture shows", name_.c_str(), what, static_cast<unsigned long>(hr));
        std::lock_guard lock(m_);
        failed_ = true;
    }

    void Run() {
        const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        Read();
        if (SUCCEEDED(com)) CoUninitialize();
    }

    void Read() {
        const app::mf::Calls* mf = app::mf::Get();
        // mfreadwrite.dll by name, as mf.h's: the N editions of Windows have none
        static const auto open = []() {
            HMODULE m = LoadLibraryExW(L"mfreadwrite.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
            return m ? reinterpret_cast<decltype(&::MFCreateSourceReaderFromURL)>(
                           reinterpret_cast<void*>(GetProcAddress(m, "MFCreateSourceReaderFromURL")))
                     : nullptr;
        }();
        if (!mf || !open) return Fail("no Media Foundation", E_NOTIMPL);
        ComPtr<IMFSourceReader> r;
        ComPtr<IMFMediaType> want;
        HRESULT hr = open(path_.c_str(), nullptr, &r);
        if (FAILED(hr)) return Fail("cannot be opened", hr);
        r->SetStreamSelection(DWORD(MF_SOURCE_READER_ALL_STREAMS), FALSE);
        r->SetStreamSelection(kVideo, TRUE);
        if (FAILED(hr = mf->CreateMediaType(&want)) || FAILED(hr = want->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video)) ||
            FAILED(hr = want->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12)) || FAILED(hr = r->SetCurrentMediaType(kVideo, nullptr, want.Get())))
            return Fail("no decoder", hr);
        if (!Format(r.Get())) return Fail("unknown format", E_FAIL);
        for (;;) {
            int least;
            bool again;
            {
                std::unique_lock lock(m_);
                cv_.wait(lock, [&] { return stop_ || again_ || (!ended_ && ready_.size() < kAhead); });
                if (stop_) return;
                again = std::exchange(again_, false);
                if (again) ready_.clear(), ended_ = false;
                least = want_;
            }
            if (again) {
                PROPVARIANT at{};
                at.vt = VT_I8;
                if (FAILED(hr = r->SetCurrentPosition(GUID_NULL, at))) return Fail("no way back", hr);
            }
            DWORD flags = 0;
            LONGLONG time = 0;
            ComPtr<IMFSample> s;
            if (FAILED(hr = r->ReadSample(kVideo, 0, nullptr, &flags, &time, &s)) || (flags & MF_SOURCE_READERF_ERROR)) return Fail("cannot be read", hr);
            if ((flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) && !Format(r.Get())) return Fail("unknown format", E_FAIL);
            if (flags & MF_SOURCE_READERF_ENDOFSTREAM) {
                std::lock_guard lock(m_);
                ended_ = true;
                continue;
            }
            if (!s) continue;
            const int n = int(std::llround(double(time) * rate_ / 1e7));
            if (n < least) continue;  // the game is past it
            auto p = Empty();
            if (!Convert(s.Get(), *p)) return Fail("unknown picture", E_FAIL);
            p->number = n;
            std::lock_guard lock(m_);
            if (!again_) ready_.push_back(std::move(p));
        }
    }

    const std::string name_;
    const fs::path path_;
    std::mutex m_;
    std::condition_variable cv_;
    std::deque<std::shared_ptr<Picture>> ready_;
    std::vector<std::shared_ptr<Picture>> spare_;
    std::shared_ptr<Picture> held_;
    std::pair<uint32_t, int> times_[4] = {};  // the game's textures and the time of the frame in each
    double rate_ = 0;
    int want_ = 0, shown_ = 0, late_ = 0, last_ = -1;
    bool stop_ = false, failed_ = false, ended_ = false, again_ = false;
    UINT32 coded_w_ = 0, coded_h_ = 0, w_ = 0, h_ = 0;  // the thread's
    std::thread thread_;
};

std::mutex g_mutex;
std::shared_ptr<Film> g_film;

std::shared_ptr<Film> Now() {
    std::lock_guard lock(g_mutex);
    return g_film;
}

}  // namespace

bool Available() { return !Folder().empty(); }

void Begin(const std::string& name) {
    End();
    if (!app::Get().films_hd || !Available() || name.empty()) return;
    const fs::path path = Folder() / (name + ".mp4");
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) return LOGI("films_hd: none for %s", name.c_str());
    auto f = std::make_shared<Film>(name, path);
    std::lock_guard lock(g_mutex);
    g_film = std::move(f);
}

void Shown(uint32_t texture, int ms) {
    if (auto f = Now()) f->Shown(texture, ms);
}

void End() {
    std::shared_ptr<Film> f;
    std::lock_guard lock(g_mutex);
    f.swap(g_film);
}

bool Playing() { return Now() != nullptr; }

std::shared_ptr<const Picture> For(uint32_t texture) {
    auto f = Now();
    return f ? f->For(texture) : nullptr;
}

void Compare(const Picture& p, const uint8_t* yuy2, uint32_t width, uint32_t height, uint32_t pitch) {
    static FILE* const out = _wfopen((app::ExeDir() / "agent" / "film.raw").c_str(), L"wb");
    if (!out) return;
    constexpr uint32_t W = 64, H = 48;
    uint8_t tiny[2][H][W];
    for (uint32_t y = 0; y < H; y++)
        for (uint32_t x = 0; x < W; x++) {
            uint32_t sum = 0, n = 0;
            for (uint32_t b = y * height / H; b < (y + 1) * height / H; b++)
                for (uint32_t a = x * width / W; a < (x + 1) * width / W; a++) sum += yuy2[b * pitch + a * 2], n++;
            tiny[0][y][x] = uint8_t(sum / std::max(n, 1u));
            sum = n = 0;
            for (uint32_t b = y * p.height / H; b < (y + 1) * p.height / H; b += 2)
                for (uint32_t a = x * p.width / W; a < (x + 1) * p.width / W; a += 2) {
                    const uint8_t* c = &p.bgra[(size_t(b) * p.width + a) * 4];
                    sum += (66 * c[2] + 129 * c[1] + 25 * c[0]) / 256 + 16, n++;
                }
            tiny[1][y][x] = uint8_t(sum / std::max(n, 1u));
        }
    std::fwrite(&p.number, 4, 1, out);
    std::fwrite(tiny, 1, sizeof tiny, out);
    std::fflush(out);
}

}  // namespace films_hd

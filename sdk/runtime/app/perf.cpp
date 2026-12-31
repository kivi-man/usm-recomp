// The performance display, to find what holds the frame rate back.
//
// A frame passes three workers, one after the other but each on its own frame at the same moment, so the slowest one
// alone sets the rate:
//   the game's thread    the game's code; its time is the frame less the waits (app::Pace's sleep, the render thread)
//   the render thread    makes Direct3D 12 work of the game's draws; less its waits (for work, for the card, in Present)
//   the graphics card    its own clock at the start and end of each command list (d3d12.cpp TimeBegin, TimeEnd)
// The verdict compares the three with the frame: when the frame limit or V-Sync leaves time over there is no bottleneck
// and the slowest one tells what would come first.
//
// The rest is asked twice a second by a thread of its own, which runs only while the display is up: processor time of
// the process and of each core, memory, video memory (DXGI: the process' use and what Windows grants it), bytes read,
// and on NVIDIA cards their driver's own library (nvml.dll, in System32) for use, clock, heat and power.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "app/perf.h"

#include <windows.h>
#include <dxgi1_6.h>
#include <intrin.h>
#include <psapi.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <imgui.h>

#include "app/app.h"
#include "core/agent.h"
#include "gpu/backend.h"

namespace app::perf {

namespace {

using Clock = std::chrono::steady_clock;

const char* Tr(const char* en, const char* tr) { return Get().menu_language == 1 ? tr : en; }

// ---- the frames ----

struct Sample {
    float frame = 0, game = 0, render = 0, gpu = 0, slept = 0, swap = 0;  // ms
};
constexpr int kSamples = 600, kShown = 240;
std::mutex g_lock;
Sample g_samples[kSamples];
uint64_t g_count = 0;
double g_limit = 30;

// ---- the machine ----

struct Machine {
    std::string cpu, card;
    float process = 0, all = 0;  // processor, %
    std::vector<float> cores;    // %
    double ram_game = 0, ram_used = 0, ram_total = 0;  // GB
    double vram_game = 0, vram_budget = 0, vram_total = 0;
    double read = 0;  // MB a second
    bool nv = false;  // the driver's numbers are there
    unsigned card_use = 0, heat = 0, clock = 0, clock_max = 0;
    double watts = 0;
};
Machine g_machine;  // under g_lock
std::atomic<bool> g_sampling{false};

uint64_t U64(const FILETIME& f) { return uint64_t(f.dwHighDateTime) << 32 | f.dwLowDateTime; }

std::string CpuName() {
    int r[4] = {};
    __cpuid(r, int(0x80000000));
    if (uint32_t(r[0]) < 0x80000004) return {};
    char brand[49] = {};
    for (int i = 0; i < 3; i++) {
        __cpuid(r, int(0x80000002 + i));
        std::memcpy(brand + i * 16, r, 16);
    }
    std::string s = brand;
    s.erase(0, s.find_first_not_of(' '));
    s.erase(s.find_last_not_of(' ') + 1);
    return s;
}

struct Nvml {
    using Device = void*;
    struct Use {
        unsigned gpu, memory;
    };
    int (*init)() = nullptr;
    int (*count)(unsigned*) = nullptr;
    int (*handle)(unsigned, Device*) = nullptr;
    int (*name)(Device, char*, unsigned) = nullptr;
    int (*use)(Device, Use*) = nullptr;
    int (*heat)(Device, int, unsigned*) = nullptr;
    int (*clock)(Device, int, unsigned*) = nullptr;
    int (*clock_max)(Device, int, unsigned*) = nullptr;
    int (*power)(Device, unsigned*) = nullptr;
    Device dev = nullptr;

    void Open(const std::string& card) {
        HMODULE m = LoadLibraryExW(L"nvml.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!m) return;
        auto get = [m](auto& f, const char* n) {
            f = reinterpret_cast<std::remove_reference_t<decltype(f)>>(reinterpret_cast<void*>(GetProcAddress(m, n)));
            return f != nullptr;
        };
        if (!get(init, "nvmlInit_v2") || !get(count, "nvmlDeviceGetCount_v2") || !get(handle, "nvmlDeviceGetHandleByIndex_v2") ||
            !get(name, "nvmlDeviceGetName") || !get(use, "nvmlDeviceGetUtilizationRates") || !get(heat, "nvmlDeviceGetTemperature") ||
            !get(clock, "nvmlDeviceGetClockInfo") || !get(clock_max, "nvmlDeviceGetMaxClockInfo") || !get(power, "nvmlDeviceGetPowerUsage"))
            return;
        unsigned n = 0;
        if (init() || count(&n)) return;
        for (unsigned i = 0; i < n && !dev; i++) {
            Device d = nullptr;
            char text[96] = {};
            if (!handle(i, &d) && !name(d, text, sizeof text) && card == text) dev = d;
        }
    }
    void Read(Machine& m) {
        Use u{};
        if (!dev || use(dev, &u)) return;
        unsigned mw = 0;
        m.nv = true;
        m.card_use = u.gpu;
        heat(dev, 0, &m.heat);
        clock(dev, 0, &m.clock);
        clock_max(dev, 0, &m.clock_max);
        if (!power(dev, &mw)) m.watts = mw / 1000.0;
    }
};

// one core's times since the start, 100 ns; the kernel's include the idle ones (SystemProcessorPerformanceInformation)
struct CoreTimes {
    LARGE_INTEGER idle, kernel, user, dpc, interrupt;
    ULONG interrupts;
};

void Watch() {
    using Query = LONG(WINAPI*)(int, void*, ULONG, ULONG*);
    static const auto query = reinterpret_cast<Query>(
        reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformation")));
    static const std::string cpu = CpuName();
    static Nvml nvml;
    static Microsoft::WRL::ComPtr<IDXGIAdapter3> card;
    static DXGI_ADAPTER_DESC desc{};
    static std::string card_name;
    if (!card) {
        // the renderer's pick (d3d12.cpp CreateDevice)
        Microsoft::WRL::ComPtr<IDXGIFactory6> f;
        if (SUCCEEDED(CreateDXGIFactory2(0, IID_PPV_ARGS(&f))))
            f->EnumAdapterByGpuPreference(0, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&card));
        if (card) {
            card->GetDesc(&desc);
            char text[256] = {};
            WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, text, sizeof text - 1, nullptr, nullptr);
            card_name = text;
            nvml.Open(card_name);
        }
    }
    SYSTEM_INFO si{};
    GetNativeSystemInfo(&si);
    const DWORD n = std::max<DWORD>(1, si.dwNumberOfProcessors);
    std::vector<CoreTimes> now(n), was;
    uint64_t process_was = 0, read_was = 0;
    Clock::time_point at_was;
    while (Mode() > 0) {
        Machine m;
        m.cpu = cpu;
        m.card = card_name;
        const auto at = Clock::now();
        FILETIME a, b, kernel{}, user{};
        GetProcessTimes(GetCurrentProcess(), &a, &b, &kernel, &user);
        const uint64_t process = U64(kernel) + U64(user);
        IO_COUNTERS io{};
        GetProcessIoCounters(GetCurrentProcess(), &io);
        ULONG got = 0;
        const bool cores = query && query(8, now.data(), ULONG(now.size() * sizeof(CoreTimes)), &got) >= 0;
        const double el = std::chrono::duration<double>(at - at_was).count();
        const bool first = !process_was;
        if (!first) {
            m.process = float(double(process - process_was) / 1e7 / el / n * 100);
            m.read = double(io.ReadTransferCount - read_was) / el / 1e6;
            if (cores && !was.empty())
                for (size_t i = 0; i < got / sizeof(CoreTimes); i++) {
                    const double idle = double(now[i].idle.QuadPart - was[i].idle.QuadPart);
                    const double total = double(now[i].kernel.QuadPart - was[i].kernel.QuadPart + now[i].user.QuadPart - was[i].user.QuadPart);
                    m.cores.push_back(total > 0 ? float(std::clamp(1 - idle / total, 0.0, 1.0) * 100) : 0);
                    m.all += m.cores.back();
                }
            if (!m.cores.empty()) m.all /= float(m.cores.size());
        }
        process_was = process;
        read_was = io.ReadTransferCount;
        at_was = at;
        if (cores) was = now;
        constexpr double kGb = 1073741824.0;
        MEMORYSTATUSEX mem{sizeof(mem)};
        GlobalMemoryStatusEx(&mem);
        m.ram_total = double(mem.ullTotalPhys) / kGb;
        m.ram_used = double(mem.ullTotalPhys - mem.ullAvailPhys) / kGb;
        PROCESS_MEMORY_COUNTERS pmc{sizeof(pmc)};
        if (K32GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof pmc)) m.ram_game = double(pmc.WorkingSetSize) / kGb;
        DXGI_QUERY_VIDEO_MEMORY_INFO v{};
        if (card && SUCCEEDED(card->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &v))) {
            m.vram_game = double(v.CurrentUsage) / kGb;
            m.vram_budget = double(v.Budget) / kGb;
            m.vram_total = double(desc.DedicatedVideoMemory) / kGb;
        }
        nvml.Read(m);
        if (!first) {
            std::lock_guard lock(g_lock);
            g_machine = std::move(m);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(first ? 100 : 500));
    }
    g_sampling = false;
}

// ---- what it comes to ----

enum class Limit { None, Cap, VSync, Card, Game, Render };
struct Sums {
    Sample mean;
    double fps = 0, low = 0;  // low: the rate of the slowest hundredth of the frames
    Limit limit = Limit::None;
    Limit next = Limit::None;  // the slowest of the three
    bool vram_full = false, ram_full = false;
};

Sums Work(const std::vector<Sample>& s, double cap, const Machine& m) {
    Sums r;
    if (s.empty()) return r;
    double time = 0;
    int n = 0;
    for (auto it = s.rbegin(); it != s.rend() && (time < 1000 || n < 10); ++it, n++) {
        time += it->frame;
        r.mean.frame += it->frame, r.mean.game += it->game, r.mean.render += it->render;
        r.mean.gpu += it->gpu, r.mean.slept += it->slept, r.mean.swap += it->swap;
    }
    for (float* f : {&r.mean.frame, &r.mean.game, &r.mean.render, &r.mean.gpu, &r.mean.slept, &r.mean.swap}) *f /= float(n);
    r.fps = 1000 / std::max(0.01f, r.mean.frame);
    std::vector<float> t;
    for (const Sample& x : s) t.push_back(x.frame);
    auto worst = t.begin() + ptrdiff_t((t.size() - 1) * 99 / 100);
    std::nth_element(t.begin(), worst, t.end());
    r.low = 1000 / std::max(0.01f, *worst);

    const Sample& a = r.mean;
    float most = std::max({a.game, a.render, a.gpu});
    r.next = most == a.gpu ? Limit::Card : most == a.game ? Limit::Game : Limit::Render;
    if (r.fps > cap * 0.97 && a.slept > a.frame * 0.03f) r.limit = Limit::Cap;
    else if (most < a.frame * 0.85f && a.swap > a.frame * 0.1f && Get().vsync) r.limit = Limit::VSync;
    else r.limit = r.next;
    if (r.limit != r.next && m.nv && m.clock_max) {
        // with time over the card slows its clock and takes longer: what it would take at full speed counts
        const float full = a.gpu * std::min(1.0f, float(m.clock) / (0.9f * float(m.clock_max)));
        most = std::max({a.game, a.render, full});
        r.next = most == full ? Limit::Card : most == a.game ? Limit::Game : Limit::Render;
    }
    r.vram_full = m.vram_budget > 0 && m.vram_game > m.vram_budget * 0.97;
    r.ram_full = m.ram_total > 0 && m.ram_used > m.ram_total * 0.95;
    return r;
}

const char* Name(Limit l) {
    switch (l) {
        case Limit::Card: return Tr("graphics card", "ekran kartı");
        case Limit::Game: return Tr("processor (game's thread)", "işlemci (oyun iş parçacığı)");
        case Limit::Render: return Tr("processor (drawing thread)", "işlemci (çizim iş parçacığı)");
        default: return "";
    }
}

// ---- drawing ----

// validated together on the dark panel: blue, orange, aqua; the state colours always come with words
constexpr ImU32 kPanel = IM_COL32(0x19, 0x19, 0x19, 225), kInk = IM_COL32(0xEF, 0xEF, 0xEF, 255), kDim = IM_COL32(0xB4, 0xB4, 0xB4, 255);
constexpr ImU32 kGrid = IM_COL32(0x47, 0x47, 0x47, 255), kTrack = IM_COL32(0x38, 0x38, 0x38, 255), kOther = IM_COL32(0x78, 0x78, 0x78, 255);
constexpr ImU32 kGame = IM_COL32(0x33, 0x8C, 0xED, 255), kRender = IM_COL32(0xE7, 0x66, 0x24, 255), kCard = IM_COL32(0x00, 0xA8, 0x88, 255);
constexpr ImU32 kGood = IM_COL32(0x0A, 0xAC, 0x23, 255), kWarn = IM_COL32(0xFB, 0xB3, 0x15, 255), kBad = IM_COL32(0xDC, 0x3C, 0x3D, 255);

struct Pen {
    ImDrawList* d;
    ImFont* font;
    float u, x, y, w;  // u: a 1080th of the picture's height; x w: the inside of the panel
    float Size(float px) const { return std::max(px * u, 11.0f); }
    float Width(const char* s, float px) const { return font->CalcTextSizeA(Size(px), FLT_MAX, 0, s).x; }
    void Text(float at, float px, ImU32 c, const char* s) const { d->AddText(font, Size(px), ImVec2(std::floor(at), std::floor(y)), c, s); }
    void Right(float at, float px, ImU32 c, const char* s) const { Text(at - Width(s, px), px, c, s); }
    void Bar(float at, float wide, float high, float part, ImU32 c, float under = 0) const {  // under: a grey part first drawn
        const float r = high * 0.3f;
        d->AddRectFilled(ImVec2(at, y), ImVec2(at + wide, y + high), kTrack, r);
        auto fill = [&](float f, ImU32 col) {
            f = std::clamp(f, 0.0f, 1.0f) * wide;
            if (f >= 1) d->AddRectFilled(ImVec2(at, y), ImVec2(at + f, y + high), col, std::min(r, f / 2));
        };
        if (under > 0) fill(under, kOther);
        fill(part, c);
    }
};

template <class... A> std::string F(const char* f, A... a) {
    char b[256];
    std::snprintf(b, sizeof b, f, a...);
    return b;
}

// the verdict in words, one or two lines, and its colour
std::vector<std::string> Verdict(const Sums& s, double cap, ImU32& colour) {
    colour = kGood;
    std::vector<std::string> out;
    switch (s.limit) {
        case Limit::Cap:
            out.push_back(F(Tr("No bottleneck: the frame limit (%.0f) holds it", "Darboğaz yok: kare sınırı (%.0f) tutuyor"), cap));
            break;
        case Limit::VSync:
            out.push_back(Tr("No bottleneck: V-Sync (the display) holds it", "Darboğaz yok: V-Sync (ekranın hızı) tutuyor"));
            break;
        case Limit::None: break;
        default: colour = kWarn; out.push_back(F(Tr("Bottleneck: %s", "Darboğaz: %s"), Name(s.limit))); break;
    }
    if (s.limit == Limit::Cap || s.limit == Limit::VSync)
        out.push_back(F(Tr("Fills up first: %s", "İlk dolacak: %s"), Name(s.next)));
    if (s.limit == Limit::Game || s.limit == Limit::Render)
        out.push_back(Tr("One core is full, the others cannot take over its work", "Tek çekirdek dolu, işini diğerleri devralamıyor"));
    if (s.vram_full) colour = kBad, out.push_back(Tr("Video memory is full: textures are held back", "Video belleği dolu: dokular bekletiliyor"));
    if (s.ram_full) colour = kBad, out.push_back(Tr("The computer's memory is full", "Bilgisayarın belleği dolu"));
    return out;
}

void Graph(const Pen& p, const std::vector<Sample>& s, double cap, float high) {
    const float budget = float(1000 / cap);
    float top = budget * 1.3f;
    const size_t n = std::min(s.size(), size_t(kShown)), from = s.size() - n;
    for (size_t i = from; i < s.size(); i++) top = std::max(top, s[i].frame * 1.08f);
    top = std::min(top, std::max(100.0f, budget * 1.3f));
    p.d->AddRectFilled(ImVec2(p.x, p.y), ImVec2(p.x + p.w, p.y + high), IM_COL32(0, 0, 0, 90));
    auto at = [&](float ms) { return p.y + high * (1 - std::min(ms / top, 1.0f)); };
    std::vector<ImVec2> line;
    auto draw = [&](float Sample::* f, ImU32 c, float thick) {
        line.clear();
        for (size_t i = from; i < s.size(); i++)
            line.push_back(ImVec2(p.x + p.w * float(kShown - n + (i - from)) / float(kShown - 1), at(s[i].*f)));
        if (line.size() > 1) p.d->AddPolyline(line.data(), int(line.size()), c, 0, std::max(1.0f, thick * p.u));
    };
    const bool limited = cap < kMostFrames;
    if (limited) p.d->AddLine(ImVec2(p.x, at(budget)), ImVec2(p.x + p.w, at(budget)), kOther);
    draw(&Sample::frame, kInk, 1.5f);  // under the others: where one covers it, that one is the bottleneck
    draw(&Sample::gpu, kCard, 2);
    draw(&Sample::render, kRender, 2);
    draw(&Sample::game, kGame, 2);
    p.d->AddLine(ImVec2(p.x, p.y + high), ImVec2(p.x + p.w, p.y + high), kGrid);
    if (!limited) return;
    // the limit's line says what it is
    const std::string label = F(Tr("limit %.1f ms", "sınır %.1f ms"), budget);
    Pen q = p;
    q.y = at(budget) - q.Size(13) - 2 * p.u;
    if (q.y < p.y) q.y = at(budget) + 2 * p.u;
    q.d->AddRectFilled(ImVec2(p.x, q.y), ImVec2(p.x + q.Width(label.c_str(), 13) + 8 * p.u, q.y + q.Size(13)), IM_COL32(0, 0, 0, 150));
    q.Text(p.x + 4 * p.u, 13, kDim, label.c_str());
}

void Small(const Sums& s, double cap, const Machine& m) {
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    Pen p{ImGui::GetBackgroundDrawList(), ImGui::GetFont(), screen.y / 1080, 0, 0, 0};
    ImU32 colour = kGood;
    const std::vector<std::string> v = Verdict(s, cap, colour);
    const float use = s.mean.gpu / std::max(0.01f, s.mean.frame) * 100;
    const std::string line = F("%.0f FPS  ·  %.1f ms  ·  CPU %.0f%%  ·  GPU %.0f%%  ·  VRAM %.1f GB", s.fps, s.mean.frame, m.process,
                               std::min(use, 100.0f), m.vram_game);
    const std::string why = v.empty() ? "" : v[0];
    const float pad = 10 * p.u, sq = 11 * p.u;
    p.w = std::max(p.Width(line.c_str(), 18), p.Width(why.c_str(), 16) + sq + 7 * p.u);
    p.x = screen.x - p.w - 2 * pad - 12 * p.u;
    p.y = 12 * p.u;
    p.d->AddRectFilled(ImVec2(p.x, p.y), ImVec2(p.x + p.w + 2 * pad, p.y + pad * 2 + p.Size(18) + p.Size(16) + 3 * p.u), kPanel, 6 * p.u);
    p.x += pad, p.y += pad;
    p.Text(p.x, 18, kInk, line.c_str());
    p.y += p.Size(18) + 3 * p.u;
    p.d->AddRectFilled(ImVec2(p.x, p.y + 4 * p.u), ImVec2(p.x + sq, p.y + 4 * p.u + sq), colour, 2 * p.u);
    p.Text(p.x + sq + 7 * p.u, 16, kInk, why.c_str());
}

void Detailed(const Sums& s, const std::vector<Sample>& all, double cap, const Machine& m) {
    static float height = 0;  // of the panel, as last drawn
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    Pen p{ImGui::GetBackgroundDrawList(), ImGui::GetFont(), screen.y / 1080, 0, 0, 0};
    const float u = p.u, pad = 14 * u, gap = 8 * u;
    p.w = 430 * u;
    p.x = screen.x - p.w - pad - 12 * u;
    p.y = 12 * u;
    if (height) p.d->AddRectFilled(ImVec2(p.x - pad, p.y), ImVec2(p.x + p.w + pad, p.y + height * u), kPanel, 8 * u);
    const float top = p.y;
    const float right = p.x + p.w;
    p.y += 8 * u;

    // the rate
    const std::string fps = F("%.0f", s.fps);
    p.Text(p.x, 40, kInk, fps.c_str());
    const float after = p.x + p.Width(fps.c_str(), 40) + 8 * u;
    const float line_top = p.y;
    p.y = line_top + 18 * u;
    p.Text(after, 18, kDim, "FPS");
    p.y = line_top + 4 * u;
    p.Right(right, 16, kInk, F(Tr("%.1f ms a frame", "kare başına %.1f ms"), s.mean.frame).c_str());
    p.y += 19 * u;
    p.Right(right, 16, kDim, F(Tr("slowest 1%%: %.0f FPS", "en yavaş %%1: %.0f FPS"), s.low).c_str());
    p.y = line_top + 46 * u;

    ImU32 colour = kGood;
    bool first = true;
    for (const std::string& v : Verdict(s, cap, colour)) {
        if (first) p.d->AddRectFilled(ImVec2(p.x, p.y + 4 * u), ImVec2(p.x + 13 * u, p.y + 17 * u), colour, 2 * u);
        p.Text(p.x + 20 * u, first ? 18 : 16, first ? kInk : kDim, v.c_str());
        p.y += (first ? 22 : 19) * u;
        first = false;
    }
    p.y += gap;

    // the three workers
    p.Text(p.x, 14, kDim, Tr("Time taken from each frame (white: the whole frame)", "Her kareden alınan süre (beyaz: karenin tamamı)"));
    p.y += 19 * u;
    Graph(p, all, cap, 96 * u);
    p.y += (96 + 8) * u;
    struct Row {
        const char* name;
        float ms;
        ImU32 c;
    };
    for (const Row& r : {Row{Tr("Processor: game", "İşlemci: oyun"), s.mean.game, kGame}, Row{Tr("Processor: drawing", "İşlemci: çizim"), s.mean.render, kRender},
                         Row{Tr("Graphics card", "Ekran kartı"), s.mean.gpu, kCard}}) {
        const float part = r.ms / std::max(0.01f, s.mean.frame);
        p.d->AddRectFilled(ImVec2(p.x, p.y + 4 * u), ImVec2(p.x + 12 * u, p.y + 16 * u), r.c, 2 * u);
        p.Text(p.x + 19 * u, 16, kInk, r.name);
        p.Right(p.x + 232 * u, 16, kInk, F("%.1f ms", r.ms).c_str());
        p.y += 5 * u;
        p.Bar(p.x + 244 * u, 136 * u, 10 * u, part, r.c);
        p.y -= 5 * u;
        p.Right(right, 16, kInk, F("%.0f%%", std::min(part, 1.0f) * 100).c_str());
        p.y += 22 * u;
    }
    p.y += gap;

    auto section = [&](const char* name, const std::string& what) {
        p.d->AddLine(ImVec2(p.x, p.y), ImVec2(right, p.y), kGrid);
        p.y += 6 * u;
        p.Text(p.x, 16, kInk, name);
        p.Right(right, 14, kDim, what.c_str());
        p.y += 21 * u;
    };
    auto pair = [&](const std::string& l, const std::string& r) {
        p.Text(p.x, 15, kDim, l.c_str());
        p.Right(right, 15, kDim, r.c_str());
        p.y += 20 * u;
    };

    // the processor, a column for each core
    section(Tr("Processor", "İşlemci"), m.cpu);
    pair(F(Tr("Game %.0f%%", "Oyun %%%.0f"), m.process), F(Tr("All programs %.0f%%", "Bütün programlar %%%.0f"), m.all));
    if (!m.cores.empty()) {
        const float n = float(m.cores.size()), space = std::min(4 * u, p.w / n * 0.25f), wide = (p.w - space * (n - 1)) / n, high = 30 * u;
        for (size_t i = 0; i < m.cores.size(); i++) {
            const float x = p.x + float(i) * (wide + space);
            p.d->AddRectFilled(ImVec2(x, p.y), ImVec2(x + wide, p.y + high), kTrack, 2 * u);
            p.d->AddRectFilled(ImVec2(x, p.y + high * (1 - m.cores[i] / 100)), ImVec2(x + wide, p.y + high), kGame, 2 * u);
        }
        p.y += high + 3 * u;
        p.Text(p.x, 13, kDim, Tr("Each column is one core (thread), all programs", "Her sütun bir çekirdek (iş parçacığı), bütün programlar"));
        p.y += 20 * u;
    }

    // the card
    section(Tr("Graphics card", "Ekran kartı"), m.card);
    if (m.nv) {
        pair(F(Tr("Use %u%% (all programs)", "Kullanım %%%u (bütün programlar)"), m.card_use), F("%u °C  ·  %.0f W", m.heat, m.watts));
        pair(Tr("Clock", "Çalışma hızı"), F("%u / %u MHz", m.clock, m.clock_max));
    }
    if (m.vram_total > 0) {
        pair(Tr("Video memory", "Video belleği"), F(Tr("game %.1f of %.1f GB", "oyun %.1f / %.1f GB"), m.vram_game, m.vram_total));
        p.Bar(p.x, p.w, 9 * u, float(m.vram_game / m.vram_total), s.vram_full ? kBad : kCard);
        p.y += 17 * u;
    }

    // the memory: the game's part before everything in use
    section(Tr("Memory (RAM)", "Bellek (RAM)"),
            F(Tr("game %.1f, in use %.1f of %.0f GB", "oyun %.1f, dolu %.1f / %.0f GB"), m.ram_game, m.ram_used, m.ram_total));
    if (m.ram_total > 0) p.Bar(p.x, p.w, 9 * u, float(m.ram_game / m.ram_total), s.ram_full ? kBad : kGame, float(m.ram_used / m.ram_total));
    p.y += 17 * u;
    pair(Tr("Read from files", "Dosyalardan okunan"), F(Tr("%.1f MB a second", "saniyede %.1f MB"), m.read));
    p.Text(p.x, 13, kDim, Tr("F2: close", "F2: kapat"));
    p.y += 22 * u;
    height = (p.y - top) / u;
}

}  // namespace

int Mode() {
    if (agent::On())
        if (const int k = int(agent::Knob("perf"))) return std::clamp(k, 0, 2);
    return int(std::min(Get().performance_display, 2u));
}

void Frame(double limit, uint64_t slept_ns) {
    static Clock::time_point last;
    static uint64_t was[5] = {};
    static bool on = false;
    if (Mode() == 0) {
        on = false;
        return;
    }
    const auto now = Clock::now();
    const uint64_t is[5] = {gpu::g_perf_wait_ns + g_idle_ns, gpu::g_perf_idle_ns, gpu::g_perf_card_wait_ns, gpu::g_perf_swap_ns, gpu::g_perf_gpu_ns};
    double d[5];
    for (int i = 0; i < 5; i++) d[i] = is[i] >= was[i] ? double(is[i] - was[i]) / 1e6 : 0, was[i] = is[i];
    const double frame = std::chrono::duration<double, std::milli>(now - last).count();
    last = now;
    std::lock_guard lock(g_lock);
    if (!on || frame > 2000 || limit != g_limit) {  // just opened, the game stood still or another limit: from here
        if (!on || limit != g_limit) g_count = 0;
        g_limit = limit;
        on = true;
        return;
    }
    const double slept = double(slept_ns) / 1e6;
    Sample s;
    s.frame = float(frame);
    s.slept = float(slept);
    s.swap = float(d[3]);
    s.gpu = float(d[4]);
    s.game = float(std::clamp(frame - slept - d[0], 0.0, frame));
    s.render = float(std::clamp(frame - d[1] - d[2] - d[3], 0.0, frame));
    g_samples[g_count++ % kSamples] = s;
}

void Draw() {
    const int mode = Mode();
    if (!mode) return;
    if (!g_sampling.exchange(true)) std::thread(Watch).detach();
    static std::vector<Sample> samples;
    static Machine machine;
    static Sums sums;
    static double cap = 30;
    static Clock::time_point worked;
    const bool fresh = Clock::now() - worked > std::chrono::milliseconds(500);  // the numbers: slowly enough to read
    {
        std::lock_guard lock(g_lock);
        samples.clear();
        for (uint64_t i = g_count > kSamples ? g_count - kSamples : 0; i < g_count; i++) samples.push_back(g_samples[i % kSamples]);
        if (fresh) machine = g_machine, cap = g_limit;
    }
    if (samples.empty()) return;
    if (fresh) {
        worked = Clock::now();
        sums = Work(samples, cap, machine);
        if (agent::On() && agent::Knob("perflog") > 0) {
            ImU32 c;
            std::string v;
            for (const std::string& t : Verdict(sums, cap, c)) v += " | " + t;
            const Sample& a = sums.mean;
            agent::Out("perf: %.1f fps (1%% %.1f) frame %.2f game %.2f render %.2f gpu %.2f slept %.2f swap %.2f ms, cpu %.1f of %.1f%%, "
                       "card %u%% %u MHz %u C %.0f W, vram %.2f of %.2f GB, ram %.2f GB, read %.1f MB/s%s",
                       sums.fps, sums.low, a.frame, a.game, a.render, a.gpu, a.slept, a.swap, machine.process, machine.all, machine.card_use,
                       machine.clock, machine.heat, machine.watts, machine.vram_game, machine.vram_budget, machine.ram_game, machine.read, v.c_str());
        }
    }
    if (mode == 1) Small(sums, cap, machine);
    else Detailed(sums, samples, cap, machine);
}

}  // namespace app::perf

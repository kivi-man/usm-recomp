#include "gpu/ui_pack.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>

#include "app/app.h"
#include "core/agent.h"
#include "core/log.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "../../third_party/zstd/zstd.h"
#endif

namespace ui_pack {

namespace {

namespace fs = std::filesystem;

uint64_t Fnv(const uint8_t* b, size_t n);
using Clock = std::chrono::steady_clock;
double Ms(Clock::time_point since) { return std::chrono::duration<double, std::milli>(Clock::now() - since).count(); }

// FOLDER.pack (tools/tex_pack.py has the format): its index, read once, and the open file. Windows only, as what is drawn from it
struct Pack {
    struct Entry {
        uint64_t hash, offset, time;                  // time: of the file it was made from
        uint32_t size, width, height, levels, bytes;  // size: the game's texture's, as Index::sizes
        float depth;
        uint32_t first, unused;                       // its first piece in sizes
        uint8_t digest[16];
    };
    static_assert(sizeof(Entry) == 72);
    std::unordered_map<uint64_t, Entry> entries;
    std::vector<uint32_t> sizes;    // of the packed pieces
    std::vector<uint64_t> offsets;  // where they are
    uint32_t piece = 0, split = 0;  // bytes of an unpacked piece; 8 when its blocks' halves lie apart

    // bytes of a picture's levels, 0 for sizes that cannot be
    static uint32_t Bytes(uint32_t w, uint32_t h, uint32_t levels, size_t block) {
        if (!w || !h || w > 16384 || h > 16384 || !levels || levels > 14) return 0;
        size_t n = 0;
        for (uint32_t l = 0; l < levels; l++) n += size_t((std::max(w >> l, 1u) + 3) / 4) * ((std::max(h >> l, 1u) + 3) / 4) * block;
        return uint32_t(n);
    }
    uint32_t Pieces(const Entry& e) const { return (e.bytes - 1) / piece + 1; }

#ifdef _WIN32
    HANDLE file = INVALID_HANDLE_VALUE;

    bool ReadAt(uint64_t at, void* to, uint32_t n) const {
        OVERLAPPED o{};
        o.Offset = DWORD(at), o.OffsetHigh = DWORD(at >> 32);
        DWORD got = 0;
        return ReadFile(file, to, n, &got, &o) && got == n;
    }
    bool Open(const fs::path& path, size_t block) {
        file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        if (Load(block)) return true;
        LOGW("ui_pack: %s is damaged or of another version: not used", path.filename().string().c_str());
        CloseHandle(file);
        file = INVALID_HANDLE_VALUE;
        entries.clear();
        return false;
    }
    bool Load(size_t block) {
        struct {
            char magic[8];
            uint32_t version, count, piece, split, pieces, text;
            uint64_t at, bytes, check;
        } h;
        static_assert(sizeof h == 56);
        LARGE_INTEGER end;
        if (!ReadAt(0, &h, sizeof h) || std::memcmp(h.magic, "USMPACK", 8) != 0 || h.version != 1 || !GetFileSizeEx(file, &end)) return false;
        const uint64_t size = uint64_t(end.QuadPart);
        if (h.bytes > 64u << 20 || h.at > size || h.at + h.bytes > size || !h.piece || h.piece % 16 || h.piece > 16u << 20 ||
            uint64_t(h.count) * sizeof(Entry) + uint64_t(h.pieces) * 4 + h.text != h.bytes || (h.split && h.split != 8))
            return false;
        std::vector<uint8_t> ix(size_t(h.bytes));
        if (!ReadAt(h.at, ix.data(), uint32_t(ix.size())) || Fnv(ix.data(), ix.size()) != h.check) return false;
        piece = h.piece, split = h.split;
        sizes.resize(h.pieces), offsets.resize(h.pieces);
        if (h.pieces) std::memcpy(sizes.data(), ix.data() + h.count * sizeof(Entry), size_t(h.pieces) * 4);
        for (uint32_t i = 0; i < h.count; i++) {
            Entry e;
            std::memcpy(&e, ix.data() + i * sizeof(Entry), sizeof e);
            if (!e.bytes || e.bytes != Bytes(e.width, e.height, e.levels, block) || uint64_t(e.first) + Pieces(e) > h.pieces || e.offset > h.at) return false;
            uint64_t at = e.offset;
            for (uint32_t p = 0; p < Pieces(e); p++) offsets[e.first + p] = at, at += sizes[e.first + p];
            if (at > h.at) return false;
            entries[e.hash] = e;
        }
        return true;
    }
    // one piece to its place in the picture
    bool Unpack(const Entry& e, uint32_t n, uint8_t* picture) const {
        thread_local ZSTD_DCtx* z = ZSTD_createDCtx();
        thread_local std::vector<uint8_t> in, halves;
        const uint32_t packed = sizes[e.first + n], at = n * piece, bytes = std::min(piece, e.bytes - at);
        if (in.size() < packed) in.resize(packed);
        if (!z || !ReadAt(offsets[e.first + n], in.data(), packed)) return false;
        if (split && halves.size() < piece) halves.resize(piece);
        uint8_t* out = split ? halves.data() : picture + at;
        if (ZSTD_decompressDCtx(z, out, bytes, in.data(), packed) != bytes) return false;  // this checks its checksum too
        if (!split) return true;
        const uint32_t blocks = bytes / 16;
        const uint8_t *a = out, *b = out + size_t(blocks) * 8;
        uint8_t* to = picture + at;
        for (uint32_t i = 0; i < blocks; i++, a += 8, b += 8, to += 16) std::memcpy(to, a, 8), std::memcpy(to + 8, b, 8);
        return true;
    }
#else
    bool Open(const fs::path&, size_t) { return false; }
    bool Unpack(const Entry&, uint32_t, uint8_t*) const { return false; }
#endif
};

struct Index {
    fs::path dir;
    std::unordered_map<uint64_t, uint32_t> sizes;  // hash -> width << 16 | height
    std::unordered_map<uint64_t, float> depths;    // the height maps' fourth column
    std::unordered_set<uint32_t> any;              // the sizes there are: other textures are not hashed
    Pack pack;                                     // its entries: those to be read from there, not from loose files

    const char* extension;
    size_t block;  // bytes of a 4x4 block

    explicit Index(const char* folder, const char* ext = "bc7", size_t block_bytes = 16) : extension(ext), block(block_bytes) {
        const auto t0 = Clock::now();
        fs::path at = app::ExeDir();
        std::error_code ec;
        bool list = false;
        for (int i = 0; i < 6; i++) {
            list = fs::is_regular_file(at / "assets" / folder / "index.txt", ec);
            if (pack.Open(at / "assets" / (std::string(folder) + ".pack"), block) || list) {
                dir = at / "assets" / folder;
                break;
            }
            if (!at.has_parent_path() || at.parent_path() == at) break;
            at = at.parent_path();
        }
        if (dir.empty()) return;
        for (const auto& [h, e] : pack.entries)
            if (e.size) sizes[h] = e.size, depths[h] = e.depth, any.insert(e.size);
        if (list) Loose();
        LOGI("%s: %zu pictures, %zu in the pack (%.0f ms)", folder, sizes.size(), pack.entries.size(), Ms(t0));
    }
    // the loose files that index.txt lists. One wins over the pack unless it is the very file that was packed (by its time)
    void Loose() {
        std::unordered_map<uint64_t, uint64_t> times;
        std::error_code ec;
        if (!pack.entries.empty())
            for (fs::directory_iterator i(dir, ec), end; !ec && i != end; i.increment(ec)) {
                std::error_code e;
                if (i->path().extension() == std::string(".") + extension)
                    times[std::strtoull(i->path().stem().string().c_str(), nullptr, 16)] = uint64_t(i->last_write_time(e).time_since_epoch().count());
            }
        std::ifstream f(dir / "index.txt");
        std::string line, hash;
        while (std::getline(f, line)) {
            std::istringstream row(line);
            uint32_t w, h;
            float depth = 0;
            if (!(row >> hash >> w >> h)) continue;
            const uint64_t key = std::strtoull(hash.c_str(), nullptr, 16);
            const auto packed = pack.entries.find(key);
            const auto t = times.find(key);
            if (packed != pack.entries.end() && t != times.end() && t->second != packed->second.time) pack.entries.erase(packed);
            if (row >> depth) depths[key] = depth;
            sizes[key] = w << 16 | h;
            any.insert(w << 16 | h);
        }
    }
};

const Index& Get() {
    static const Index i("ui_4k");
    return i;
}

// pictures taken before those while the game is in Turkish: comic covers of Turkish editions (tools/ui_covers.py)
const Index& Turkish() {
    static const Index i("ui_4k_tr");
    return i;
}

const Index& World() {
    static const Index i("tex_2k");
    return i;
}

const Index& Heights() {
    static const Index i("tex_pom", "bc4", 8);
    return i;
}

bool ReadLoose(const Index& ix, uint64_t h, Picture& out) {
    char name[32];
    std::snprintf(name, sizeof name, "%016llx.%s", static_cast<unsigned long long>(h), ix.extension);
    std::ifstream f(ix.dir / name, std::ios::binary);
    uint32_t head[4] = {};
    if (!f.read(reinterpret_cast<char*>(head), sizeof head) || std::memcmp(head, "USM4", 4) != 0) return false;
    out.width = head[1], out.height = head[2], out.levels = head[3];
    const uint32_t bytes = Pack::Bytes(out.width, out.height, out.levels, ix.block);
    if (!bytes) return false;
    out.data.resize(bytes);
    if (f.read(reinterpret_cast<char*>(out.data.data()), std::streamsize(bytes))) return true;
    LOGW("ui_pack: %s is cut short", name);
    return false;
}

// a picture being read. Its first task opens it, and puts one task for each further piece of it before those that wait
struct Job {
    const Index& ix;
    const uint64_t hash;
    Picture pic;
    const Pack::Entry* e = nullptr;
    std::atomic<uint32_t> left{0};
    std::atomic<bool> bad{false};
    std::function<void(Job&)> done;  // on the thread that finished it; an unreadable picture is empty (levels 0)
    const Clock::time_point begun = Clock::now();
    Job(const Index& index, uint64_t h) : ix(index), hash(h) {}
};

// The threads that read and unpack, never those of the game or the renderer. Four: two for everything (the city streams in
// at 12 MB a frame at the most, less than two unpack), two for interface pictures alone, which are waited for.
// Lives as long as the program (never destroyed: its threads may be waiting at exit)
struct Workers {
    enum Lane { kInterface, kHeight, kWorld, kLanes };
    static constexpr uint32_t kOpen = ~0u;
    struct Task {
        std::shared_ptr<Job> job;
        uint32_t piece;  // kOpen: the picture itself
    };
    std::mutex m;
    std::condition_variable any, interface_only;
    std::deque<Task> lanes[kLanes];

    Workers() {
        for (int i = 0; i < 4; i++) std::thread([this, i] { Run(i < 2 ? int(kLanes) : 1, i < 2 ? any : interface_only); }).detach();
    }
    void Wake(Lane lane) {
        any.notify_all();
        if (lane == kInterface) interface_only.notify_all();
    }
    void Add(Lane lane, std::shared_ptr<Job> job) {
        {
            std::lock_guard l(m);
            lanes[lane].push_back({std::move(job), kOpen});
        }
        Wake(lane);
    }
    void Run(int mine, std::condition_variable& cv) {
        std::unique_lock l(m);
        while (true) {
            int lane = 0;
            cv.wait(l, [&] {
                for (lane = 0; lane < mine; lane++)
                    if (!lanes[lane].empty()) return true;
                return false;
            });
            Task t = std::move(lanes[lane].front());
            lanes[lane].pop_front();
            l.unlock();
            Work(t, Lane(lane));
            t.job.reset();
            l.lock();
        }
    }
    void Work(const Task& t, Lane lane) {
        Job& j = *t.job;
        uint32_t piece = t.piece;
        if (piece == kOpen) {
            const auto it = j.ix.pack.entries.find(j.hash);
            if (it == j.ix.pack.entries.end()) {
                if (!ReadLoose(j.ix, j.hash, j.pic)) j.pic = {};
                j.done(j);
                return;
            }
            j.e = &it->second;
            j.pic.width = j.e->width, j.pic.height = j.e->height, j.pic.levels = j.e->levels;
            j.pic.data.resize(j.e->bytes);
            const uint32_t n = j.ix.pack.Pieces(*j.e);
            j.left = n;
            if (n > 1) {
                {
                    std::lock_guard l(m);
                    for (uint32_t i = n - 1; i > 0; i--) lanes[lane].push_front({t.job, i});
                }
                Wake(lane);
            }
            piece = 0;
        }
        if (!j.bad && !j.ix.pack.Unpack(*j.e, piece, j.pic.data.data())) j.bad = true;
        if (--j.left) return;
        if (j.bad) {
            LOGW("ui_pack: %016llx cannot be read from its pack", static_cast<unsigned long long>(j.hash));
            j.pic = {};
        }
        j.done(j);
    }
};
Workers& Threads() {
    static Workers* w = new Workers;
    return *w;
}

bool PackLog() { return agent::On() && agent::Knob("packlog") > 0; }

// a picture now: the caller waits
bool Read(const Index& ix, uint64_t h, Picture& out) {
    std::mutex m;
    std::condition_variable cv;
    bool ready = false;
    auto job = std::make_shared<Job>(ix, h);
    job->done = [&](Job&) {
        std::lock_guard l(m);
        ready = true;
        cv.notify_one();  // with the lock: the waiter, whose these are, cannot go before
    };
    Threads().Add(Workers::kInterface, job);
    std::unique_lock l(m);
    cv.wait(l, [&] { return ready; });
    out = std::move(job->pic);
    if (PackLog()) agent::Out("pack interface %016llx %zu KB %.2f ms", static_cast<unsigned long long>(h), out.data.size() >> 10, Ms(job->begun));
    return out.levels != 0;
}

// pictures asked for, to be taken once they are ready; never destroyed, as the threads
struct Reader {
    std::mutex m;
    std::unordered_set<uint64_t> asked;            // queued or being read
    std::unordered_map<uint64_t, Picture> ready;
    std::deque<uint64_t> order;                    // of ready
    static constexpr size_t kReady = 48;           // read but not taken (the level went away): the oldest go

    const Index& ix;
    const Workers::Lane lane;
    Reader(const Index& index, Workers::Lane l) : ix(index), lane(l) {}
    void Ask(uint64_t h) {
        auto job = std::make_shared<Job>(ix, h);
        job->done = [this](Job& j) {
            if (PackLog()) agent::Out("pack %s %016llx %zu KB %.2f ms", ix.extension, static_cast<unsigned long long>(j.hash), j.pic.data.size() >> 10, Ms(j.begun));
            std::lock_guard l(m);
            asked.erase(j.hash);
            ready[j.hash] = std::move(j.pic);
            order.push_back(j.hash);
            while (order.size() > kReady) ready.erase(order.front()), order.pop_front();
        };
        Threads().Add(lane, std::move(job));
    }
};
Reader& Files() {
    static Reader* r = new Reader(World(), Workers::kWorld);
    return *r;
}
Reader& HeightFiles() {
    static Reader* r = new Reader(Heights(), Workers::kHeight);
    return *r;
}

// FNV-1a over 8 byte words, folded: tools/ui_upscale.py's fnv
uint64_t Fnv(const uint8_t* b, size_t n) {
    uint64_t h = 0xcbf29ce484222325ull;
    for (size_t i = 0; i + 8 <= n; i += 8) {
        uint64_t w;
        std::memcpy(&w, b + i, 8);
        h = (h ^ w) * 0x100000001b3ull;
        h ^= h >> 32;
    }
    return h;
}
uint64_t Hash(const std::vector<uint8_t>& b) { return Fnv(b.data(), b.size()); }

}  // namespace

bool Available() { return !Get().sizes.empty() || !Turkish().sizes.empty(); }

bool WorldAvailable() { return !World().sizes.empty(); }

static uint64_t FindIn(const Index& ix, const gpu::TextureDesc& d, const std::vector<uint8_t>& level0) {
    const uint32_t size = d.width << 16 | d.height;
    if (d.cube || d.depth > 1 || !ix.any.count(size)) return 0;
    const uint64_t h = Hash(level0);
    auto it = ix.sizes.find(h);
    return it != ix.sizes.end() && it->second == size ? h : 0;
}

uint64_t FindWorld(const gpu::TextureDesc& d, const std::vector<uint8_t>& level0) { return FindIn(World(), d, level0); }

bool HeightAvailable() { return !Heights().sizes.empty(); }

uint64_t FindHeight(const gpu::TextureDesc& d, const std::vector<uint8_t>& level0, float& depth) {
    const uint64_t h = FindIn(Heights(), d, level0);
    if (h) depth = Heights().depths.at(h);
    return h;
}

static bool TakeFrom(Reader& r, uint64_t hash, Picture& out) {
    std::lock_guard l(r.m);
    if (auto it = r.ready.find(hash); it != r.ready.end()) {
        out = std::move(it->second);
        r.ready.erase(it);
        std::erase(r.order, hash);
        return true;
    }
    if (r.asked.insert(hash).second) r.Ask(hash);
    return false;
}

bool TakeWorld(uint64_t hash, Picture& out) { return TakeFrom(Files(), hash, out); }
bool TakeHeight(uint64_t hash, Picture& out) { return TakeFrom(HeightFiles(), hash, out); }

bool Find(const gpu::TextureDesc& d, const std::vector<uint8_t>& level0, Picture& out) {
    const Index& ix = Get();
    const uint32_t size = d.width << 16 | d.height;
    const Index* tr = app::Get().language == app::kTurkish ? &Turkish() : nullptr;
    if (d.cube || d.depth > 1 || !(ix.any.count(size) || (tr && tr->any.count(size)))) return false;
    const uint64_t h = Hash(level0);
    auto has = [&](const Index& in) {
        auto it = in.sizes.find(h);
        return it != in.sizes.end() && it->second == size;
    };
    if (tr && has(*tr) && Read(*tr, h, out)) return true;
    const bool found = has(ix);
    // "set uilog 1": every texture of a size the pack has, for finding pictures it misses
    if (agent::On() && agent::Knob("uilog") > 0)
        agent::Out("ui_4k %016llx %ux%u format %02X %s", static_cast<unsigned long long>(h), d.width, d.height, d.format,
                   found ? "found" : "not in the pack");
    if (!found) return false;
    return Read(ix, h, out);
}

void Dump(const gpu::TextureDesc& d, const std::vector<uint8_t>& level0, uint32_t pitch) {
    const fs::path dir = app::ExeDir() / "agent" / "tex";
    std::error_code ec;
    fs::create_directories(dir, ec);
    char name[96];
    std::snprintf(name, sizeof name, "%016llx_%ux%u_%02X_%d_%u_%u.bin", static_cast<unsigned long long>(Hash(level0)),
                  d.width, d.height, d.format, int(d.linear), pitch, d.levels);
    if (fs::exists(dir / name, ec)) return;
    std::ofstream(dir / name, std::ios::binary)
        .write(reinterpret_cast<const char*>(level0.data()), std::streamsize(level0.size()));
}

}  // namespace ui_pack

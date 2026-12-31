// The recording's MP4 file (mp4.h), after ISO/IEC 14496-12, -14 and -15.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <functional>

#include "app/mp4.h"

namespace app::mp4 {
namespace {

constexpr uint32_t kMovieScale = 1000;

struct Out {
    std::vector<uint8_t> v;
    Out& B(uint32_t x, int bytes) {
        for (int i = bytes - 1; i >= 0; i--) v.push_back(uint8_t(x >> (i * 8)));
        return *this;
    }
    Out& U8(uint32_t x) { return B(x, 1); }
    Out& U16(uint32_t x) { return B(x, 2); }
    Out& U32(uint32_t x) { return B(x, 4); }
    Out& U64(uint64_t x) { return U32(uint32_t(x >> 32)).U32(uint32_t(x)); }
    Out& Zero(int n) { v.insert(v.end(), size_t(n), 0); return *this; }
    Out& Tag(const char* t) { v.insert(v.end(), t, t + 4); return *this; }
    Out& Bytes(const void* p, size_t n) { auto* b = static_cast<const uint8_t*>(p); v.insert(v.end(), b, b + n); return *this; }
    void Set32(size_t at, uint32_t x) { for (int i = 0; i < 4; i++) v[at + size_t(i)] = uint8_t(x >> (24 - i * 8)); }
    void Box(const char* tag, const std::function<void()>& body) {
        const size_t at = v.size();
        U32(0).Tag(tag);
        body();
        Set32(at, uint32_t(v.size() - at));
    }
    void Full(const char* tag, uint32_t version, uint32_t flags, const std::function<void()>& body) {
        Box(tag, [&] { U32(version << 24 | flags); body(); });
    }
    void Matrix() { for (uint32_t x : {0x10000u, 0u, 0u, 0u, 0x10000u, 0u, 0u, 0u, 0x40000000u}) U32(x); }
};

uint64_t Movie(uint64_t ticks, uint32_t scale) { return ticks * kMovieScale / scale; }

void Entry(Out& o, const Track& t) {
    if (t.kind == Track::kAac) {
        o.Box("mp4a", [&] {
            o.Zero(6).U16(1).Zero(8).U16(2).U16(16).Zero(4).U32(t.scale << 16);
            o.Full("esds", 0, 0, [&] {
                const uint32_t n = uint32_t(t.config.size());
                o.U8(3).U8(3 + 2 + 13 + 2 + n + 3).U16(0).U8(0);
                o.U8(4).U8(13 + 2 + n).U8(0x40).U8(0x15).B(6144, 3).U32(192000).U32(192000);
                o.U8(5).U8(n).Bytes(t.config.data(), n);
                o.U8(6).U8(1).U8(2);
            });
        });
        return;
    }
    const bool hevc = t.kind == Track::kHevc;
    o.Box(hevc ? "hvc1" : "avc1", [&] {
        o.Zero(6).U16(1).Zero(16).U16(t.w).U16(t.h).U32(0x480000).U32(0x480000).U32(0).U16(1).Zero(32).U16(24).U16(0xFFFF);
        o.Box(hevc ? "hvcC" : "avcC", [&] { o.Bytes(t.config.data(), t.config.size()); });
        o.Box("colr", [&] { o.Tag("nclx").U16(1).U16(1).U16(1).U8(0); });  // BT.709, 16 to 235
        o.Box("pasp", [&] { o.U32(1).U32(1); });
    });
}

}  // namespace

Writer::~Writer() {
    if (file_) CloseHandle(file_);
}

bool Writer::Put(const void* p, size_t n) {
    auto* b = static_cast<const uint8_t*>(p);
    while (n) {
        DWORD done = 0;
        if (!WriteFile(file_, b, DWORD(std::min<size_t>(n, 8u << 20)), &done, nullptr) || !done) return false;
        b += done, n -= done, at_ += done;
    }
    return true;
}

// tables of the whole file, or none: then the pieces have them
static void Moov(Out& o, const std::vector<Track>& tracks, bool whole, const std::function<uint64_t(size_t)>& length,
                 const std::function<void(size_t)>& tables) {
    o.Box("moov", [&] {
        uint64_t longest = 0;
        for (size_t i = 0; i < tracks.size(); i++)
            if (tracks[i].keep) longest = std::max(longest, Movie(length(i), tracks[i].scale));
        o.Full("mvhd", 1, 0, [&] {
            o.Zero(16).U32(kMovieScale).U64(longest).U32(0x10000).U16(0x100).Zero(10);
            o.Matrix();
            o.Zero(24).U32(uint32_t(tracks.size() + 1));
        });
        for (size_t i = 0; i < tracks.size(); i++) {
            const Track& t = tracks[i];
            if (whole && !t.keep) continue;
            const bool sound = t.kind == Track::kAac;
            const uint64_t ticks = length(i), heard = ticks > t.skip ? ticks - t.skip : 0;
            o.Box("trak", [&] {
                o.Full("tkhd", 1, 3, [&] {
                    o.Zero(16).U32(uint32_t(i + 1)).U32(0).U64(Movie(heard, t.scale)).Zero(8);
                    o.U16(0).U16(sound ? 1 : 0).U16(sound ? 0x100 : 0).U16(0);
                    o.Matrix();
                    o.U32(t.w << 16).U32(t.h << 16);
                });
                o.Box("edts", [&] { o.Full("elst", 1, 0, [&] { o.U32(1).U64(Movie(heard, t.scale)).U64(t.skip).U32(0x10000); }); });
                o.Box("mdia", [&] {
                    o.Full("mdhd", 1, 0, [&] { o.Zero(16).U32(t.scale).U64(ticks).U16(0x55C4).U16(0); });
                    o.Full("hdlr", 0, 0, [&] { o.U32(0).Tag(sound ? "soun" : "vide").Zero(12).Bytes(t.name.c_str(), t.name.size() + 1); });
                    o.Box("minf", [&] {
                        if (sound) o.Full("smhd", 0, 0, [&] { o.U32(0); });
                        else o.Full("vmhd", 0, 1, [&] { o.Zero(8); });
                        o.Box("dinf", [&] { o.Full("dref", 0, 0, [&] { o.U32(1); o.Full("url ", 0, 1, [] {}); }); });
                        o.Box("stbl", [&] {
                            o.Full("stsd", 0, 0, [&] { o.U32(1); Entry(o, t); });
                            if (whole) return tables(i);
                            for (const char* none : {"stts", "stsc", "stco"}) o.Full(none, 0, 0, [&] { o.U32(0); });
                            o.Full("stsz", 0, 0, [&] { o.U32(0).U32(0); });
                        });
                    });
                });
                o.Box("udta", [&] { o.Box("name", [&] { o.Bytes(t.name.data(), t.name.size()); }); });
            });
        }
        if (!whole)
            o.Box("mvex", [&] {
                for (size_t i = 0; i < tracks.size(); i++)
                    o.Full("trex", 0, 0, [&] { o.U32(uint32_t(i + 1)).U32(1).U32(0).U32(0).U32(0); });
            });
    });
}

bool Writer::Open(const std::filesystem::path& file, std::vector<Track> t) {
    tracks = std::move(t);
    data_.assign(tracks.size(), {});
    file_ = CreateFileW(file.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file_ == INVALID_HANDLE_VALUE) return file_ = nullptr, false;
    Out o;
    o.Box("ftyp", [&] { o.Tag("isom").U32(0x200).Tag("isom").Tag("iso5").Tag("iso6").Tag("mp42").Tag(tracks[0].kind == Track::kHevc ? "hvc1" : "avc1"); });
    cover_ = o.v.size();
    o.Box("free", [&] { o.Zero(8); });  // Finish makes it a data box over all the pieces
    Moov(o, tracks, false, [](size_t) { return uint64_t(0); }, {});
    return Put(o.v.data(), o.v.size());
}

void Writer::Add(size_t track, const uint8_t* p, size_t n, uint32_t ticks, bool key) {
    Data& d = data_[track];
    d.bytes.insert(d.bytes.end(), p, p + n);
    d.samples.push_back({uint32_t(n), ticks, key});
    d.ticks += ticks;
}

bool Writer::Cut() {
    if (!file_) return false;
    Out o;
    std::vector<size_t> offsets(tracks.size(), 0);
    o.Box("moof", [&] {
        o.Full("mfhd", 0, 0, [&] { o.U32(++piece_); });
        for (size_t i = 0; i < tracks.size(); i++) {
            Data& d = data_[i];
            if (d.written == d.samples.size()) continue;
            o.Box("traf", [&] {
                o.Full("tfhd", 0, 0x020000, [&] { o.U32(uint32_t(i + 1)); });
                o.Full("tfdt", 1, 0, [&] { o.U64(d.ticks_written); });
                o.Full("trun", 0, 0x000701, [&] {
                    o.U32(uint32_t(d.samples.size() - d.written));
                    offsets[i] = o.v.size();
                    o.U32(0);
                    for (size_t k = d.written; k < d.samples.size(); k++) {
                        const Sample& s = d.samples[k];
                        o.U32(s.ticks).U32(s.size).U32(s.key ? 0x02000000 : 0x01010000);
                    }
                });
            });
        }
    });
    uint64_t in = o.v.size() + 8, total = 8;
    for (size_t i = 0; i < tracks.size(); i++) {
        Data& d = data_[i];
        if (d.written == d.samples.size()) continue;
        o.Set32(offsets[i], uint32_t(in));
        d.runs.push_back({at_ + in, uint32_t(d.written), uint32_t(d.samples.size() - d.written)});
        in += d.bytes.size(), total += d.bytes.size();
    }
    if (total == 8) return true;
    o.U32(uint32_t(total)).Tag("mdat");
    if (!Put(o.v.data(), o.v.size())) return false;
    for (Data& d : data_) {
        if (!Put(d.bytes.data(), d.bytes.size())) return false;
        d.bytes.clear();
        d.written = d.samples.size();
        d.ticks_written = d.ticks;
    }
    return true;
}

bool Writer::Safe() { return file_ && FlushFileBuffers(file_); }

double Writer::Seconds(size_t track) const { return double(data_[track].ticks) / tracks[track].scale; }

bool Writer::Finish() {
    if (!file_) return false;
    bool ok = Cut();
    const uint64_t end = at_;
    Out o;
    Moov(o, tracks, true, [&](size_t i) { return data_[i].ticks; }, [&](size_t i) {
        const Data& d = data_[i];
        o.Full("stts", 0, 0, [&] {
            const size_t at = o.v.size();
            uint32_t n = 0;
            o.U32(0);
            for (size_t k = 0; k < d.samples.size();) {
                size_t e = k;
                while (e < d.samples.size() && d.samples[e].ticks == d.samples[k].ticks) e++;
                o.U32(uint32_t(e - k)).U32(d.samples[k].ticks);
                n++, k = e;
            }
            o.Set32(at, n);
        });
        if (tracks[i].kind != Track::kAac)
            o.Full("stss", 0, 0, [&] {
                const size_t at = o.v.size();
                uint32_t n = 0;
                o.U32(0);
                for (size_t k = 0; k < d.samples.size(); k++)
                    if (d.samples[k].key) o.U32(uint32_t(k + 1)), n++;
                o.Set32(at, n);
            });
        o.Full("stsc", 0, 0, [&] {
            o.U32(uint32_t(d.runs.size()));
            for (size_t k = 0; k < d.runs.size(); k++) o.U32(uint32_t(k + 1)).U32(d.runs[k].count).U32(1);
        });
        o.Full("stsz", 0, 0, [&] {
            o.U32(0).U32(uint32_t(d.samples.size()));
            for (const Sample& s : d.samples) o.U32(s.size);
        });
        o.Full("co64", 0, 0, [&] {
            o.U32(uint32_t(d.runs.size()));
            for (const Run& r : d.runs) o.U64(r.at);
        });
    });
    // the table first and safe on the disk, then the cover: at no moment is the file without one that works
    ok = ok && Put(o.v.data(), o.v.size()) && FlushFileBuffers(file_);
    if (ok) {
        Out c;
        c.U32(1).Tag("mdat").U64(end - cover_);
        LARGE_INTEGER to{};
        to.QuadPart = LONGLONG(cover_);
        ok = SetFilePointerEx(file_, to, nullptr, FILE_BEGIN) && Put(c.v.data(), c.v.size());
    }
    CloseHandle(file_);
    file_ = nullptr;
    return ok;
}

}  // namespace app::mp4

#pragma once
// The recording's file (app/recorder.cpp). While it is written it is a fragmented MP4: a piece of about a second at a time,
// each whole in itself, so whatever was written before a crash or a power cut plays. Finish adds the ordinary table of the
// whole file at its end and covers the pieces' own headers with one box, which makes it an ordinary MP4 for every program.
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace app::mp4 {

struct Track {
    enum Kind { kAvc, kHevc, kAac } kind = kAvc;
    std::vector<uint8_t> config;  // avcC, hvcC, or AAC's two bytes
    uint32_t scale = 48000;       // ticks a second
    uint32_t w = 0, h = 0;
    uint32_t skip = 0;            // ticks at the start that are not heard (the sound encoder's run-up)
    std::string name;             // UTF-8, shown by editors
    bool keep = true;             // false at Finish: left out of the finished file
};

class Writer {
public:
    ~Writer();
    bool Open(const std::filesystem::path& file, std::vector<Track> tracks);
    // samples in order; ticks: how long this one lasts
    void Add(size_t track, const uint8_t* p, size_t n, uint32_t ticks, bool key);
    bool Cut();     // what was added goes to the file as one piece
    bool Safe();    // and out of Windows' own buffers onto the disk
    bool Finish();  // the ordinary table; the file is closed
    std::vector<Track> tracks;
    uint64_t Bytes() const { return at_; }
    double Seconds(size_t track) const;

private:
    struct Sample {
        uint32_t size, ticks;
        bool key;
    };
    struct Run {  // samples side by side in the file
        uint64_t at;
        uint32_t first, count;
    };
    struct Data {
        std::vector<uint8_t> bytes;  // not yet written
        std::vector<Sample> samples;
        std::vector<Run> runs;
        size_t written = 0;          // of samples
        uint64_t ticks = 0, ticks_written = 0;
    };
    bool Put(const void* p, size_t n);
    void* file_ = nullptr;
    uint64_t at_ = 0, cover_ = 0;
    uint32_t piece_ = 0;
    std::vector<Data> data_;
};

}  // namespace app::mp4

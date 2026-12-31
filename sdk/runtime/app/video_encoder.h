#pragma once
// The recording's picture (app/recorder.cpp): the graphics card's own encoder, found through Media Foundation, so NVIDIA,
// AMD and Intel cards work the same way. Pictures come as textures shared by the renderer's Direct3D 12 device; a second,
// small Direct3D 11 device turns them into NV12 (BT.709, 16 to 235) and hands them on. Nothing of a picture is ever read
// back by the processor. Everything but Open's caller runs on the encoding thread.
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <windows.h>

namespace app::video {

struct Format {
    uint32_t w = 0, h = 0, fps = 60;
    bool hevc = false;
    int qp = 20;              // constant quality: lower is better
    uint32_t most_mbps = 100;  // held under this by raising qp
    int care = 33;            // 0 the encoder's fastest way of working .. 100 its most careful
};

struct Packet {
    std::vector<uint8_t> data;  // length-prefixed units, without the parameter sets
    int64_t index = 0;          // the picture's number at Format::fps
    bool key = false;
};

class Encoder {
public:
    virtual ~Encoder() = default;
    // the shared textures (BGRA, w x h) and the fence the renderer raises when one is drawn; done: the fence raised here
    // when one has been read
    virtual bool Inputs(const std::vector<HANDLE>& textures, HANDLE drawn, HANDLE done) = 0;
    // texture i, once drawn reaches wait; done reaches free after it is read. False: the encoder is gone
    virtual bool Put(int i, uint64_t wait, uint64_t free, int64_t index) = 0;
    virtual bool Repeat(int64_t index) = 0;  // the last picture once more
    virtual bool Finish() = 0;               // everything still inside comes out
    virtual uint32_t Waiting() const = 0;    // pictures given and not yet encoded
    std::vector<uint8_t> config;             // avcC or hvcC, once the first packet is out
    int qp = 0;                              // now
    std::string name;                        // the encoder's
};

// null and why when this computer has no encoder for it
std::unique_ptr<Encoder> Open(LUID card, const Format& f, std::function<void(Packet&&)> out, std::string& why);

}  // namespace app::video

#pragma once
// The microphone for the recording (app/recorder.cpp), through WASAPI. It is open only between Start and Stop, so Windows
// shows it in use only then.
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace audio::microphone {

struct Device {
    std::string id, name;  // UTF-8
};
// what is plugged in, looked up beside the caller's thread every few seconds while somebody asks
std::vector<Device> Devices();

// stereo at 48000 with the time of its first sample (QueryPerformanceCounter, in seconds), from a thread of its own. id:
// Devices()'s, empty for Windows' own choice. One that is unplugged is waited for, with Windows' choice in its place
void Start(const std::string& id, std::function<void(const float*, uint32_t, double)> take);
void Stop();
bool Hears();  // a device is open

}  // namespace audio::microphone

#pragma once
// Windows' Media Foundation, looked up when a recording starts: the N editions of Windows come without it, and the game
// must start there all the same. Include after initguid.h where the GUIDs are to live.
#include <windows.h>

#include <mfapi.h>
#include <mfidl.h>
#include <mftransform.h>

namespace app::mf {

struct Calls {
    decltype(&::MFStartup) Startup;
    decltype(&::MFTEnumEx) TEnumEx;
    decltype(&::MFCreateMediaType) CreateMediaType;
    decltype(&::MFCreateAttributes) CreateAttributes;
    decltype(&::MFCreateSample) CreateSample;
    decltype(&::MFCreateMemoryBuffer) CreateMemoryBuffer;
    decltype(&::MFCreateDXGIDeviceManager) CreateDXGIDeviceManager;
    decltype(&::MFCreateVideoSampleAllocatorEx) CreateVideoSampleAllocatorEx;
};
const Calls* Get();  // null: this Windows has none

}  // namespace app::mf

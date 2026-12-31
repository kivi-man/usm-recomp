// The recording's picture encoder (video_encoder.h): Direct3D 11 and Media Foundation's hardware encoders.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <initguid.h>

#include <codecapi.h>
#include <d3d11_4.h>
#include <d3dcompiler.h>
#include <dxgi1_4.h>
#include <mferror.h>
#include <strmif.h>
#include <wrl/client.h>

#include <algorithm>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>

#include "app/mf.h"
#include "app/video_encoder.h"
#include "core/log.h"

#pragma comment(lib, "d3d11")
#pragma comment(lib, "mfuuid")
#pragma comment(lib, "strmiids")

using Microsoft::WRL::ComPtr;

namespace app::mf {

const Calls* Get() {
    static const Calls* const calls = []() -> const Calls* {
        static Calls c;
        HMODULE m = LoadLibraryExW(L"mfplat.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        auto get = [m](auto& f, const char* n) {
            f = m ? reinterpret_cast<std::remove_reference_t<decltype(f)>>(reinterpret_cast<void*>(GetProcAddress(m, n))) : nullptr;
            return f != nullptr;
        };
        if (!get(c.Startup, "MFStartup") || !get(c.TEnumEx, "MFTEnumEx") || !get(c.CreateMediaType, "MFCreateMediaType") ||
            !get(c.CreateAttributes, "MFCreateAttributes") || !get(c.CreateSample, "MFCreateSample") ||
            !get(c.CreateMemoryBuffer, "MFCreateMemoryBuffer") || !get(c.CreateDXGIDeviceManager, "MFCreateDXGIDeviceManager") ||
            !get(c.CreateVideoSampleAllocatorEx, "MFCreateVideoSampleAllocatorEx") || FAILED(c.Startup(MF_VERSION, MFSTARTUP_LITE)))
            return nullptr;
        return &c;
    }();
    return calls;
}

}  // namespace app::mf

namespace app::video {
namespace {

constexpr int kGopSeconds = 2;      // between pictures that stand alone: an editor jumps to those
constexpr int kPictures = 8;        // NV12 pictures on their way through the encoder
constexpr DWORD kStuckMs = 5000;    // an encoder that says nothing for this long is gone

// one full screen triangle; the picture into luma, and into chroma half as big. A chroma sample lies on the left one of its
// two columns and between its two rows (what players take for granted): 1 2 1 across, 1 1 down
constexpr char kHlsl[] = R"(
Texture2D<float4> t : register(t0);
float4 vs(uint i : SV_VertexID) : SV_Position { return float4(i == 1 ? 3 : -1, i == 2 ? -3 : 1, 0, 1); }
float luma(float4 p : SV_Position) : SV_Target {
    float3 c = t.Load(int3(p.xy, 0)).rgb;
    return (16 + 219 * dot(c, float3(0.2126, 0.7152, 0.0722))) / 255;
}
float2 chroma(float4 p : SV_Position) : SV_Target {
    int2 a = int2(p.xy) * 2;
    uint w, h;
    t.GetDimensions(w, h);
    float3 c = 0;
    [unroll] for (int x = -1; x <= 1; x++)
        [unroll] for (int y = 0; y <= 1; y++)
            c += t.Load(int3(clamp(a.x + x, 0, int(w) - 1), a.y + y, 0)).rgb * (x ? 0.125 : 0.25);
    float l = dot(c, float3(0.2126, 0.7152, 0.0722));
    return (128 + 224 * float2((c.b - l) / 1.8556, (c.r - l) / 1.5748)) / 255;
}
)";

// the encoder's calls for pictures and its finished ones, as they come
class Events final : public IMFAsyncCallback {
public:
    explicit Events(ComPtr<IMFMediaEventGenerator> g) : from_(std::move(g)) { from_->BeginGetEvent(this, nullptr); }
    // waits for one of either; false: none came
    bool Wait(DWORD ms) {
        std::unique_lock lock(m_);
        return cv_.wait_for(lock, std::chrono::milliseconds(ms), [&] { return changed_ || failed_; }) && (changed_ = false, true);
    }
    int Take(int& have) {
        std::lock_guard lock(m_);
        have = std::exchange(have_, 0);
        return std::exchange(need_, 0);
    }
    bool Failed() { std::lock_guard lock(m_); return failed_; }
    bool Drained() { std::lock_guard lock(m_); return drained_; }
    void Close() {
        std::lock_guard lock(m_);
        from_.Reset();
    }

    STDMETHODIMP QueryInterface(REFIID id, void** p) override {
        if (id != __uuidof(IUnknown) && id != __uuidof(IMFAsyncCallback)) return *p = nullptr, E_NOINTERFACE;
        *p = this;
        AddRef();
        return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return ULONG(InterlockedIncrement(&refs_)); }
    STDMETHODIMP_(ULONG) Release() override {
        const LONG n = InterlockedDecrement(&refs_);
        if (!n) delete this;
        return ULONG(n);
    }
    STDMETHODIMP GetParameters(DWORD*, DWORD*) override { return E_NOTIMPL; }
    STDMETHODIMP Invoke(IMFAsyncResult* r) override {
        ComPtr<IMFMediaEventGenerator> from;
        {
            std::lock_guard lock(m_);
            from = from_;
        }
        if (!from) return S_OK;
        ComPtr<IMFMediaEvent> e;
        MediaEventType type = MEUnknown;
        HRESULT status = S_OK;
        bool bad = FAILED(from->EndGetEvent(r, &e)) || FAILED(e->GetType(&type));
        if (!bad) e->GetStatus(&status);
        bad = bad || type == MEError || FAILED(status);
        {
            std::lock_guard lock(m_);
            if (type == METransformNeedInput) need_++;
            if (type == METransformHaveOutput) have_++;
            if (type == METransformDrainComplete) drained_ = true;
            failed_ = failed_ || bad;
            changed_ = true;
        }
        cv_.notify_all();
        if (!bad) from->BeginGetEvent(this, nullptr);
        return S_OK;
    }

private:
    ~Events() = default;
    LONG refs_ = 1;
    std::mutex m_;
    std::condition_variable cv_;
    ComPtr<IMFMediaEventGenerator> from_;
    int need_ = 0, have_ = 0;
    bool failed_ = false, drained_ = false, changed_ = false;
};

// ---- the coded units ----

struct Unit {
    const uint8_t* p;
    size_t n;
};
// start codes apart
std::vector<Unit> Units(const uint8_t* p, size_t n) {
    std::vector<Unit> out;
    size_t from = 0;
    bool in = false;
    for (size_t i = 0; i + 3 <= n;) {
        const uint8_t* z = static_cast<const uint8_t*>(std::memchr(p + i, 1, n - i));
        if (!z) break;
        const size_t at = size_t(z - p);
        if (at < 2 || p[at - 1] || p[at - 2]) {
            i = at + 1;
            continue;
        }
        size_t end = at - 2;
        if (end > from && !p[end - 1]) end--;
        if (in && end > from) out.push_back({p + from, end - from});
        from = at + 1, i = from, in = true;
    }
    if (in && n > from) out.push_back({p + from, n - from});
    return out;
}

void Put16(std::vector<uint8_t>& v, size_t x) { v.push_back(uint8_t(x >> 8)), v.push_back(uint8_t(x)); }

std::vector<uint8_t> Avcc(const std::vector<uint8_t>& sps, const std::vector<uint8_t>& pps) {
    std::vector<uint8_t> v{1, sps[1], sps[2], sps[3], 0xFF, 0xE1};
    Put16(v, sps.size());
    v.insert(v.end(), sps.begin(), sps.end());
    v.push_back(1);
    Put16(v, pps.size());
    v.insert(v.end(), pps.begin(), pps.end());
    if (sps[1] == 100) v.insert(v.end(), {0xFD, 0xF8, 0xF8, 0});  // High: 4:2:0, 8 bits
    return v;
}

std::vector<uint8_t> Hvcc(const std::vector<uint8_t>& vps, const std::vector<uint8_t>& sps, const std::vector<uint8_t>& pps) {
    std::vector<uint8_t> plain;  // the sequence's first bytes without the 3s put in against false start codes
    for (size_t i = 2; i < sps.size() && plain.size() < 13; i++)
        if (!(i >= 4 && sps[i] == 3 && !sps[i - 1] && !sps[i - 2])) plain.push_back(sps[i]);
    std::vector<uint8_t> v{1};
    v.insert(v.end(), plain.begin() + 1, plain.begin() + 13);  // profile, compatibility, constraints, level
    v.insert(v.end(), {0xF0, 0, 0xFC, 0xFD, 0xF8, 0xF8, 0, 0});  // 4:2:0, 8 bits, no fixed rate told
    v.push_back(uint8_t(((plain[0] >> 1 & 7) + 1) << 3 | (plain[0] & 1) << 2 | 3));
    v.push_back(3);
    int type = 32;
    for (auto* s : {&vps, &sps, &pps}) {
        v.push_back(uint8_t(0x80 | type++));
        Put16(v, 1);
        Put16(v, s->size());
        v.insert(v.end(), s->begin(), s->end());
    }
    return v;
}

// ---- the encoder ----

class Hardware final : public Encoder {
public:
    ~Hardware() override {
        if (events_) events_->Close();
        if (mft_) mft_->ProcessMessage(MFT_MESSAGE_NOTIFY_END_STREAMING, 0);
        ComPtr<IMFShutdown> off;
        if (mft_ && SUCCEEDED(mft_.As(&off))) off->Shutdown();
        last_.Reset();
        if (pool_) pool_->UninitializeSampleAllocator();
    }

    bool Start(LUID card, const Format& f, std::function<void(Packet&&)> out, std::string& why) {
        f_ = f, out_ = std::move(out), qp = f.qp;
        ComPtr<IDXGIFactory4> dxgi;
        ComPtr<IDXGIAdapter> adapter;
        CreateDXGIFactory1(IID_PPV_ARGS(&dxgi));
        if (dxgi) dxgi->EnumAdapterByLuid(card, IID_PPV_ARGS(&adapter));
        ComPtr<ID3D11Device> dev;
        ComPtr<ID3D11DeviceContext> cx;
        const UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT;
        const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_1;
        if (FAILED(D3D11CreateDevice(adapter.Get(), adapter ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
                                     &level, 1, D3D11_SDK_VERSION, &dev, nullptr, &cx)) ||
            FAILED(dev.As(&dev_)) || FAILED(cx.As(&cx_)))
            return why = "no Direct3D 11.4 device", false;
        ComPtr<ID3D11Multithread> many;
        if (SUCCEEDED(cx.As(&many))) many->SetMultithreadProtected(TRUE);  // the encoder uses it from threads of its own
        DXGI_ADAPTER_DESC desc{};
        if (adapter) adapter->GetDesc(&desc);
        UINT token = 0;
        if (FAILED(mf::Get()->CreateDXGIDeviceManager(&token, &manager_)) || FAILED(manager_->ResetDevice(dev.Get(), token)))
            return why = "no device manager", false;
        if (!Shaders()) return why = "the colour shader", false;
        return Transform(desc.VendorId, why) && Pool(why);
    }

    bool Inputs(const std::vector<HANDLE>& textures, HANDLE drawn, HANDLE done) override {
        for (HANDLE h : textures) {
            ComPtr<ID3D11Texture2D> t;
            ComPtr<ID3D11ShaderResourceView> v;
            if (FAILED(dev_->OpenSharedResource1(h, IID_PPV_ARGS(&t))) || FAILED(dev_->CreateShaderResourceView(t.Get(), nullptr, &v)))
                return false;
            in_.push_back(v);
        }
        return SUCCEEDED(dev_->OpenSharedFence(drawn, IID_PPV_ARGS(&drawn_))) && SUCCEEDED(dev_->OpenSharedFence(done, IID_PPV_ARGS(&done_)));
    }

    bool Put(int i, uint64_t wait, uint64_t free, int64_t index) override {
        ComPtr<IMFSample> s = Room();
        ComPtr<ID3D11Texture2D> t;
        UINT slice = 0;
        bool ok = s && Texture(s.Get(), t, slice);
        cx_->Wait(drawn_.Get(), wait);
        if (ok) ok = Convert(in_[size_t(i)].Get(), t.Get(), slice);
        cx_->Signal(done_.Get(), free);
        cx_->Flush();
        return ok && Give(s, index);
    }

    bool Repeat(int64_t index) override {
        if (!last_) return true;
        ComPtr<IMFSample> s = Room();
        ComPtr<ID3D11Texture2D> from, to;
        UINT a = 0, b = 0;
        if (!s || !Texture(last_.Get(), from, a) || !Texture(s.Get(), to, b)) return false;
        cx_->CopySubresourceRegion(to.Get(), b, 0, 0, 0, from.Get(), a, nullptr);
        cx_->Flush();
        return Give(s, index);
    }

    bool Finish() override {
        mft_->ProcessMessage(MFT_MESSAGE_NOTIFY_END_OF_STREAM, 0);
        if (FAILED(mft_->ProcessMessage(MFT_MESSAGE_COMMAND_DRAIN, 0))) return false;
        while (!events_->Drained()) {
            if (!events_->Wait(kStuckMs) || events_->Failed()) return Take(), false;
            if (!Take()) return false;
        }
        return Take();
    }

    uint32_t Waiting() const override { return in_flight_; }

private:
    bool Shaders() {
        ComPtr<ID3DBlob> code;
        auto make = [&](const char* entry, const char* profile) {
            code.Reset();
            return SUCCEEDED(D3DCompile(kHlsl, sizeof kHlsl - 1, nullptr, nullptr, nullptr, entry, profile, 0, 0, &code, nullptr));
        };
        return make("vs", "vs_5_0") && SUCCEEDED(dev_->CreateVertexShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &vs_)) &&
               make("luma", "ps_5_0") && SUCCEEDED(dev_->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &luma_)) &&
               make("chroma", "ps_5_0") && SUCCEEDED(dev_->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &chroma_));
    }

    void Colours(IMFMediaType* t) {
        t->SetUINT32(MF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_BT709);
        t->SetUINT32(MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_709);
        t->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709);
        t->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
        t->SetUINT32(MF_MT_VIDEO_CHROMA_SITING, MFVideoChromaSubsampling_MPEG2);
    }

    bool Set(const GUID& what, uint32_t v) {
        VARIANT x{};
        x.vt = VT_UI4, x.ulVal = v;
        return codec_ && codec_->IsSupported(&what) == S_OK && SUCCEEDED(codec_->SetValue(&what, &x));
    }

    bool Transform(uint32_t vendor, std::string& why) {
        MFT_REGISTER_TYPE_INFO want{MFMediaType_Video, f_.hevc ? MFVideoFormat_HEVC : MFVideoFormat_H264};
        IMFActivate** all = nullptr;
        UINT32 n = 0;
        mf::Get()->TEnumEx(MFT_CATEGORY_VIDEO_ENCODER, MFT_ENUM_FLAG_HARDWARE | MFT_ENUM_FLAG_SORTANDFILTER, nullptr, &want, &all, &n);
        why = f_.hevc ? "no HEVC encoder in this graphics card" : "no H.264 encoder in this graphics card";
        wchar_t maker[16];
        swprintf(maker, 16, L"VEN_%04X", vendor);
        // the card the game draws on first; a laptop's other one cannot take its pictures
        bool ok = false;
        for (int pass = 0; pass < 2 && !ok; pass++)
            for (UINT32 i = 0; i < n && !ok; i++) {
                wchar_t v[64] = L"", nm[128] = L"";
                all[i]->GetString(MFT_ENUM_HARDWARE_VENDOR_ID_Attribute, v, 64, nullptr);
                all[i]->GetString(MFT_FRIENDLY_NAME_Attribute, nm, 128, nullptr);
                if ((pass == 0) != (_wcsicmp(v, maker) == 0)) continue;
                char text[256] = {};
                WideCharToMultiByte(CP_UTF8, 0, nm, -1, text, sizeof text - 1, nullptr, nullptr);
                name = text;
                mft_.Reset(), codec_.Reset();
                if (SUCCEEDED(all[i]->ActivateObject(IID_PPV_ARGS(&mft_)))) ok = Types(why);
            }
        for (UINT32 i = 0; i < n; i++) all[i]->Release();
        CoTaskMemFree(all);
        return ok;
    }

    bool Types(std::string& why) {
        ComPtr<IMFAttributes> a;
        UINT32 async = 0;
        if (FAILED(mft_->GetAttributes(&a)) || FAILED(a->GetUINT32(MF_TRANSFORM_ASYNC, &async)) || !async) return why = name + " does not run on its own", false;
        a->SetUINT32(MF_TRANSFORM_ASYNC_UNLOCK, TRUE);
        if (FAILED(mft_->ProcessMessage(MFT_MESSAGE_SET_D3D_MANAGER, ULONG_PTR(manager_.Get())))) return why = name + " takes no Direct3D 11 pictures", false;
        mft_.As(&codec_);
        // before the types: some take these only then
        const bool constant = Set(CODECAPI_AVEncCommonRateControlMode, eAVEncCommonRateControlMode_Quality);
        Set(CODECAPI_AVEncCommonQualityVsSpeed, uint32_t(f_.care));
        Set(CODECAPI_AVEncMPVDefaultBPictureCount, 0);  // pictures in order: the file needs no second set of times
        Set(CODECAPI_AVEncMPVGOPSize, f_.fps * kGopSeconds);
        Set(CODECAPI_AVEncH264CABACEnable, TRUE);
        by_qp_ = constant && Quantizer();
        if (!by_qp_) {  // an encoder without constant quality: a rate, let out where it is needed
            Set(CODECAPI_AVEncCommonRateControlMode, eAVEncCommonRateControlMode_PeakConstrainedVBR);
            Set(CODECAPI_AVEncCommonMeanBitRate, f_.most_mbps * 600000);
            Set(CODECAPI_AVEncCommonMaxBitRate, f_.most_mbps * 1000000);
        }
        ComPtr<IMFMediaType> out, in;
        mf::Get()->CreateMediaType(&out);
        out->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        out->SetGUID(MF_MT_SUBTYPE, f_.hevc ? MFVideoFormat_HEVC : MFVideoFormat_H264);
        MFSetAttributeSize(out.Get(), MF_MT_FRAME_SIZE, f_.w, f_.h);
        MFSetAttributeRatio(out.Get(), MF_MT_FRAME_RATE, f_.fps, 1);
        MFSetAttributeRatio(out.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
        out->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        out->SetUINT32(MF_MT_AVG_BITRATE, f_.most_mbps * 600000);
        out->SetUINT32(MF_MT_MPEG2_PROFILE, f_.hevc ? uint32_t(eAVEncH265VProfile_Main_420_8) : uint32_t(eAVEncH264VProfile_High));
        Colours(out.Get());
        if (FAILED(mft_->SetOutputType(0, out.Get(), 0))) return why = name + " cannot make " + std::to_string(f_.w) + " x " + std::to_string(f_.h), false;
        mf::Get()->CreateMediaType(&in);
        in->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        in->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
        MFSetAttributeSize(in.Get(), MF_MT_FRAME_SIZE, f_.w, f_.h);
        MFSetAttributeRatio(in.Get(), MF_MT_FRAME_RATE, f_.fps, 1);
        MFSetAttributeRatio(in.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
        in->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        Colours(in.Get());
        if (FAILED(mft_->SetInputType(0, in.Get(), 0))) return why = name + " takes no NV12", false;
        in_type_ = in;
        ComPtr<IMFMediaEventGenerator> events;
        if (FAILED(mft_.As(&events))) return why = name + " has no events", false;
        events_.Attach(new Events(events));
        mft_->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
        if (FAILED(mft_->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0))) return why = name + " does not start", false;
        LOGI("recorder: %s, %ux%u at %u, %s, care %d", name.c_str(), f_.w, f_.h, f_.fps,
             by_qp_ ? ("constant quality " + std::to_string(f_.qp)).c_str() : "by rate", f_.care);
        return true;
    }

    bool Pool(std::string& why) {
        ComPtr<IMFAttributes> a;
        mf::Get()->CreateAttributes(&a, 2);
        a->SetUINT32(MF_SA_D3D11_BINDFLAGS, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE);
        a->SetUINT32(MF_SA_D3D11_USAGE, D3D11_USAGE_DEFAULT);
        if (FAILED(mf::Get()->CreateVideoSampleAllocatorEx(IID_PPV_ARGS(&pool_))) || FAILED(pool_->SetDirectXManager(manager_.Get())) ||
            FAILED(pool_->InitializeSampleAllocatorEx(3, kPictures, a.Get(), in_type_.Get())))
            return why = "no memory for the pictures", false;
        return true;
    }

    bool Quantizer() {
        VARIANT v{};  // the same for every kind of picture, 16 bits each
        v.vt = VT_UI8;
        v.ullVal = uint64_t(qp) | uint64_t(qp) << 16 | uint64_t(qp) << 32;
        if (codec_ && SUCCEEDED(codec_->SetValue(&CODECAPI_AVEncVideoEncodeQP, &v))) return true;
        // Intel and AMD: a quality from 1 to 100 will do as well
        return Set(CODECAPI_AVEncCommonQuality, uint32_t(std::clamp(100 - qp * 100 / 51 + 10, 1, 100)));
    }

    bool Texture(IMFSample* s, ComPtr<ID3D11Texture2D>& t, UINT& slice) {
        ComPtr<IMFMediaBuffer> b;
        ComPtr<IMFDXGIBuffer> d;
        return SUCCEEDED(s->GetBufferByIndex(0, &b)) && SUCCEEDED(b.As(&d)) && SUCCEEDED(d->GetResource(IID_PPV_ARGS(&t))) &&
               SUCCEEDED(d->GetSubresourceIndex(&slice));
    }

    bool Convert(ID3D11ShaderResourceView* from, ID3D11Texture2D* to, UINT slice) {
        D3D11_TEXTURE2D_DESC d{};
        to->GetDesc(&d);
        for (int plane = 0; plane < 2; plane++) {
            ComPtr<ID3D11RenderTargetView> v;
            D3D11_RENDER_TARGET_VIEW_DESC vd{};
            vd.Format = plane ? DXGI_FORMAT_R8G8_UNORM : DXGI_FORMAT_R8_UNORM;
            if (d.ArraySize > 1) {
                vd.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DARRAY;
                vd.Texture2DArray.FirstArraySlice = slice, vd.Texture2DArray.ArraySize = 1;
            } else {
                vd.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
            }
            if (FAILED(dev_->CreateRenderTargetView(to, &vd, &v))) return false;
            const D3D11_VIEWPORT vp{0, 0, float(f_.w >> plane), float(f_.h >> plane), 0, 1};
            cx_->OMSetRenderTargets(1, v.GetAddressOf(), nullptr);
            cx_->RSSetViewports(1, &vp);
            cx_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            cx_->VSSetShader(vs_.Get(), nullptr, 0);
            cx_->PSSetShader(plane ? chroma_.Get() : luma_.Get(), nullptr, 0);
            cx_->PSSetShaderResources(0, 1, &from);
            cx_->Draw(3, 0);
        }
        cx_->ClearState();
        return true;
    }

    // an empty picture, waiting for one to come back
    ComPtr<IMFSample> Room() {
        for (;;) {
            if (!Take()) return nullptr;
            ComPtr<IMFSample> s;
            const HRESULT hr = pool_->AllocateSample(&s);
            if (SUCCEEDED(hr)) return s;
            if (hr != MF_E_SAMPLEALLOCATOR_EMPTY) return nullptr;
            if (!events_->Wait(kStuckMs)) return LOGE("recorder: the encoder gives no picture back"), nullptr;
        }
    }

    bool Give(ComPtr<IMFSample> s, int64_t index) {
        s->SetSampleTime(index * 10000000 / f_.fps);
        s->SetSampleDuration(10000000 / f_.fps);
        while (need_ <= 0) {
            if (!Take()) return false;
            if (need_ <= 0 && !events_->Wait(kStuckMs)) return LOGE("recorder: the encoder asks for no picture"), false;
        }
        if (const HRESULT hr = mft_->ProcessInput(0, s.Get(), 0); FAILED(hr)) return LOGE("recorder: a picture refused, 0x%08lX", hr), false;
        need_--, in_flight_++;
        last_ = s;
        return Take();
    }

    // what is ready
    bool Take() {
        if (events_->Failed()) return LOGE("recorder: the encoder stopped"), false;
        int have = 0;
        need_ += events_->Take(have);
        ready_ += have;
        while (ready_ > 0) {
            MFT_OUTPUT_STREAM_INFO info{};
            mft_->GetOutputStreamInfo(0, &info);
            MFT_OUTPUT_DATA_BUFFER b{};
            ComPtr<IMFSample> own;
            if (!(info.dwFlags & (MFT_OUTPUT_STREAM_PROVIDES_SAMPLES | MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES))) {
                ComPtr<IMFMediaBuffer> m;
                mf::Get()->CreateSample(&own), mf::Get()->CreateMemoryBuffer(std::max<DWORD>(info.cbSize, f_.w * f_.h * 2), &m), own->AddBuffer(m.Get());
                b.pSample = own.Get();
            }
            DWORD status = 0;
            const HRESULT hr = mft_->ProcessOutput(0, 1, &b, &status);
            if (b.pEvents) b.pEvents->Release();
            if (hr == MF_E_TRANSFORM_STREAM_CHANGE) {
                ComPtr<IMFMediaType> t;
                if (FAILED(mft_->GetOutputAvailableType(0, 0, &t)) || FAILED(mft_->SetOutputType(0, t.Get(), 0))) return false;
                ready_--;
                continue;
            }
            if (FAILED(hr)) return LOGE("recorder: no picture out of the encoder, 0x%08lX", hr), false;
            ComPtr<IMFSample> s;
            if (own) s = own;
            else s.Attach(b.pSample);
            ready_--;
            in_flight_ -= in_flight_ > 0;
            Out(s.Get());
        }
        return true;
    }

    void Out(IMFSample* s) {
        ComPtr<IMFMediaBuffer> b;
        BYTE* p = nullptr;
        DWORD n = 0;
        if (FAILED(s->ConvertToContiguousBuffer(&b)) || FAILED(b->Lock(&p, nullptr, &n))) return;
        LONGLONG t = 0;
        s->GetSampleTime(&t);
        Packet out;
        out.index = (t * f_.fps + 5000000) / 10000000;
        out.data.reserve(n + 16);
        for (const Unit& u : Units(p, n)) {
            const int type = f_.hevc ? u.p[0] >> 1 & 63 : u.p[0] & 31;
            const int set = f_.hevc ? (type >= 32 && type <= 34 ? type - 32 : -1) : type == 7 ? 1 : type == 8 ? 2 : -1;
            if (set >= 0) {
                if (config.empty()) sets_[set].assign(u.p, u.p + u.n);
                continue;
            }
            if (f_.hevc ? type == 35 : type == 9) continue;  // delimiters
            out.key = out.key || (f_.hevc ? type >= 16 && type <= 21 : type == 5);
            const uint8_t size[4] = {uint8_t(u.n >> 24), uint8_t(u.n >> 16), uint8_t(u.n >> 8), uint8_t(u.n)};
            out.data.insert(out.data.end(), size, size + 4);
            out.data.insert(out.data.end(), u.p, u.p + u.n);
        }
        b->Unlock();
        if (config.empty() && sets_[1].size() > 15 && !sets_[2].empty())
            config = f_.hevc ? Hvcc(sets_[0], sets_[1], sets_[2]) : Avcc(sets_[1], sets_[2]);
        Hold(n);
        out_(std::move(out));
    }

    // over the limit the quality gives way a step at a time, and comes back when there is room again
    void Hold(size_t bytes) {
        second_ += bytes;
        if (++counted_ < f_.fps / 4) return;
        const double mbps = double(second_) * 8 * f_.fps / counted_ / 1e6;
        second_ = 0, counted_ = 0;
        const int was = qp;
        if (mbps > f_.most_mbps) qp = std::min(qp + (mbps > f_.most_mbps * 1.5 ? 3 : 1), 40);
        else if (mbps < f_.most_mbps * 0.8 && qp > f_.qp) qp--;
        if (by_qp_ && qp != was) Quantizer();
    }

    Format f_;
    std::function<void(Packet&&)> out_;
    ComPtr<ID3D11Device5> dev_;
    ComPtr<ID3D11DeviceContext4> cx_;
    ComPtr<ID3D11VertexShader> vs_;
    ComPtr<ID3D11PixelShader> luma_, chroma_;
    std::vector<ComPtr<ID3D11ShaderResourceView>> in_;
    ComPtr<ID3D11Fence> drawn_, done_;
    ComPtr<IMFDXGIDeviceManager> manager_;
    ComPtr<IMFTransform> mft_;
    ComPtr<ICodecAPI> codec_;
    ComPtr<IMFMediaType> in_type_;
    ComPtr<IMFVideoSampleAllocatorEx> pool_;
    ComPtr<Events> events_;
    ComPtr<IMFSample> last_;
    std::vector<uint8_t> sets_[3];
    int need_ = 0, ready_ = 0;
    uint32_t in_flight_ = 0, counted_ = 0;
    size_t second_ = 0;
    bool by_qp_ = false;
};

}  // namespace

std::unique_ptr<Encoder> Open(LUID card, const Format& f, std::function<void(Packet&&)> out, std::string& why) {
    if (!mf::Get()) return why = "this Windows has no Media Foundation", nullptr;
    auto e = std::make_unique<Hardware>();
    if (!e->Start(card, f, std::move(out), why)) return nullptr;
    return e;
}

}  // namespace app::video

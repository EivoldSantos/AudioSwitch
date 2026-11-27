#include "hw_device.hpp"

#include <cstdio>
#include <cstring>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d11.h>
#include <d3d11_4.h>
#include <dxgi1_6.h>

extern "C" {
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_d3d11va.h>
}
#endif

namespace audioswitch::hw {
namespace {

#ifdef _WIN32

struct Lib {
    HMODULE dxgi = nullptr;
    HMODULE d3d11 = nullptr;
    using CreateFactory2 = HRESULT(WINAPI *)(UINT, REFIID, void **);
    using CreateDevice = HRESULT(WINAPI *)(IDXGIAdapter *, D3D_DRIVER_TYPE, HMODULE, UINT, const D3D_FEATURE_LEVEL *,
                                           UINT, UINT, ID3D11Device **, D3D_FEATURE_LEVEL *, ID3D11DeviceContext **);
    CreateFactory2 create_factory2 = nullptr;
    CreateDevice create_device = nullptr;
};

Lib &libs() {
    static Lib loaded = [] {
        Lib l;
        l.dxgi = LoadLibraryW(L"dxgi.dll");
        l.d3d11 = LoadLibraryW(L"d3d11.dll");
        if (l.dxgi) {
            l.create_factory2 = reinterpret_cast<Lib::CreateFactory2>(GetProcAddress(l.dxgi, "CreateDXGIFactory2"));
        }
        if (l.d3d11) {
            l.create_device = reinterpret_cast<Lib::CreateDevice>(GetProcAddress(l.d3d11, "D3D11CreateDevice"));
        }
        return l;
    }();
    return loaded;
}

std::string wide_to_utf8(const wchar_t *text) {
    if (!text || !text[0]) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return {};
    std::string out(static_cast<size_t>(n - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), n, nullptr, nullptr);
    return out;
}

std::string luid_text(LUID value) {
    char buf[40];
    std::snprintf(buf, sizeof(buf), "%08lx:%08lx", static_cast<unsigned long>(value.HighPart),
                  static_cast<unsigned long>(value.LowPart));
    return buf;
}

std::string driver_version(IDXGIAdapter *adapter) {
    LARGE_INTEGER umd{};
    if (FAILED(adapter->CheckInterfaceSupport(__uuidof(IDXGIDevice), &umd))) return {};
    const uint64_t v = static_cast<uint64_t>(umd.QuadPart);
    const unsigned a = static_cast<unsigned>((v >> 48) & 0xFFFF);
    const unsigned b = static_cast<unsigned>((v >> 32) & 0xFFFF);
    const unsigned c = static_cast<unsigned>((v >> 16) & 0xFFFF);
    const unsigned d = static_cast<unsigned>(v & 0xFFFF);
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%u.%u.%u.%u", a, b, c, d);
    return buf;
}

AdapterInfo from_adapter(IDXGIAdapter1 *adapter) {
    AdapterInfo info;
    DXGI_ADAPTER_DESC1 desc{};
    if (FAILED(adapter->GetDesc1(&desc))) return info;
    info.name = wide_to_utf8(desc.Description);
    info.vendor_id = desc.VendorId;
    info.device_id = desc.DeviceId;
    info.subsystem_id = desc.SubSysId;
    info.revision = desc.Revision;
    info.luid = luid_text(desc.AdapterLuid);
    info.dedicated_mib = static_cast<int>(desc.DedicatedVideoMemory / (1024 * 1024));
    info.shared_mib = static_cast<int>(desc.SharedSystemMemory / (1024 * 1024));
    info.driver = driver_version(adapter);
    info.vendor = vendor_name(desc.VendorId);
    info.key = make_adapter_key(info);
    info.integrated = desc.VendorId == 0x8086 || (desc.DedicatedVideoMemory < 512ull * 1024 * 1024);
    const bool software = (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0 || desc.VendorId == 0x1414;
    info.usable = !software;
    if (software) info.unavailable_reason = "software_adapter";
    return info;
}

bool has_video(IDXGIAdapter1 *adapter) {
    auto &api = libs();
    if (!api.create_device) return false;
    ID3D11Device *device = nullptr;
    D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    HRESULT hr = api.create_device(adapter, D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_VIDEO_SUPPORT,
                                   levels, 2, D3D11_SDK_VERSION, &device, &level, nullptr);
    if (FAILED(hr)) {
        hr = api.create_device(adapter, D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_VIDEO_SUPPORT, levels + 1,
                               1, D3D11_SDK_VERSION, &device, &level, nullptr);
    }
    if (FAILED(hr) || !device) return false;
    ID3D11VideoDevice *video = nullptr;
    const bool ok = SUCCEEDED(device->QueryInterface(__uuidof(ID3D11VideoDevice), reinterpret_cast<void **>(&video))) &&
                    video;
    if (video) video->Release();
    device->Release();
    return ok;
}

#endif

}  // namespace

DeviceHandle::~DeviceHandle() {
#ifdef _WIN32
    if (video) video->Release();
    if (device) device->Release();
#endif
    video = nullptr;
    device = nullptr;
}

DeviceHandle::DeviceHandle(DeviceHandle &&other) noexcept : device(other.device), video(other.video), info(std::move(other.info)) {
    other.device = nullptr;
    other.video = nullptr;
}

DeviceHandle &DeviceHandle::operator=(DeviceHandle &&other) noexcept {
    if (this == &other) return *this;
    this->~DeviceHandle();
    device = other.device;
    video = other.video;
    info = std::move(other.info);
    other.device = nullptr;
    other.video = nullptr;
    return *this;
}

std::string vendor_name(uint32_t vendor_id) {
    switch (vendor_id) {
        case 0x10DE:
            return "nvidia";
        case 0x1002:
            return "amd";
        case 0x8086:
            return "intel";
        default:
            return "other";
    }
}

std::string make_adapter_key(const AdapterInfo &info) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%04x:%04x:%08x:%02x", info.vendor_id, info.device_id, info.subsystem_id,
                  info.revision);
    return buf;
}

bool on_battery() {
#ifdef _WIN32
    SYSTEM_POWER_STATUS status{};
    if (!GetSystemPowerStatus(&status)) return false;
    return status.ACLineStatus == 0;
#else
    return false;
#endif
}

int cpu_logical_count() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return static_cast<int>(info.dwNumberOfProcessors);
#else
    return 8;
#endif
}

std::vector<AdapterInfo> enumerate_adapters(std::string &error) {
    std::vector<AdapterInfo> out;
#ifdef _WIN32
    auto &api = libs();
    if (!api.create_factory2) {
        error = "dxgi_unavailable";
        return out;
    }
    IDXGIFactory6 *factory6 = nullptr;
    HRESULT hr = api.create_factory2(0, __uuidof(IDXGIFactory6), reinterpret_cast<void **>(&factory6));
    if (FAILED(hr) || !factory6) {
        error = "dxgi_factory";
        return out;
    }
    auto take = [&](DXGI_GPU_PREFERENCE pref, const char *role) {
        bool role_assigned = false;
        for (UINT i = 0;; ++i) {
            IDXGIAdapter1 *adapter = nullptr;
            hr = factory6->EnumAdapterByGpuPreference(i, pref, __uuidof(IDXGIAdapter1),
                                                      reinterpret_cast<void **>(&adapter));
            if (hr == DXGI_ERROR_NOT_FOUND) break;
            if (FAILED(hr) || !adapter) break;
            AdapterInfo info = from_adapter(adapter);
            if (info.usable && !has_video(adapter)) {
                info.usable = false;
                info.unavailable_reason = "no_video_device";
            }
            AdapterInfo *existing = nullptr;
            for (auto &item : out) {
                if (item.key == info.key) {
                    existing = &item;
                    break;
                }
            }
            if (!existing) {
                info.role = "other";
                out.push_back(std::move(info));
                existing = &out.back();
            }
            if (!role_assigned && existing->usable && existing->role == "other") {
                existing->role = role;
                role_assigned = true;
            }
            adapter->Release();
        }
    };
    take(DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, "high_performance");
    take(DXGI_GPU_PREFERENCE_MINIMUM_POWER, "minimum_power");
    factory6->Release();
#else
    (void)error;
#endif
    return out;
}

bool open_device(const AdapterInfo &info, DeviceHandle &out, std::string &error) {
#ifdef _WIN32
    auto &api = libs();
    if (!api.create_factory2 || !api.create_device) {
        error = "d3d11_unavailable";
        return false;
    }
    IDXGIFactory6 *factory6 = nullptr;
    if (FAILED(api.create_factory2(0, __uuidof(IDXGIFactory6), reinterpret_cast<void **>(&factory6))) || !factory6) {
        error = "dxgi_factory";
        return false;
    }
    IDXGIAdapter1 *match = nullptr;
    for (UINT i = 0; !match; ++i) {
        IDXGIAdapter1 *adapter = nullptr;
        const HRESULT hr = factory6->EnumAdapters1(i, &adapter);
        if (hr == DXGI_ERROR_NOT_FOUND) break;
        if (FAILED(hr) || !adapter) break;
        AdapterInfo current = from_adapter(adapter);
        if (current.key == info.key || current.luid == info.luid) {
            match = adapter;
            break;
        }
        adapter->Release();
    }
    factory6->Release();
    if (!match) {
        error = "adapter_unavailable";
        return false;
    }
    ID3D11Device *device = nullptr;
    D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    HRESULT hr = api.create_device(match, D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_VIDEO_SUPPORT, levels, 2,
                                   D3D11_SDK_VERSION, &device, &level, nullptr);
    if (FAILED(hr)) {
        hr = api.create_device(match, D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_VIDEO_SUPPORT, levels + 1, 1,
                               D3D11_SDK_VERSION, &device, &level, nullptr);
    }
    match->Release();
    if (FAILED(hr) || !device) {
        error = "d3d11_create";
        return false;
    }
    ID3D11Multithread *mt = nullptr;
    if (SUCCEEDED(device->QueryInterface(__uuidof(ID3D11Multithread), reinterpret_cast<void **>(&mt))) && mt) {
        mt->SetMultithreadProtected(TRUE);
        mt->Release();
    }
    ID3D11VideoDevice *video = nullptr;
    if (FAILED(device->QueryInterface(__uuidof(ID3D11VideoDevice), reinterpret_cast<void **>(&video))) || !video) {
        device->Release();
        error = "no_video_device";
        return false;
    }
    out.device = device;
    out.video = video;
    out.info = info;
    return true;
#else
    (void)info;
    error = "d3d11_unavailable";
    return false;
#endif
}

AVBufferRef *wrap_hw_device(ID3D11Device *device, std::string &error) {
#ifdef _WIN32
    if (!device) {
        error = "d3d11_create";
        return nullptr;
    }
    AVBufferRef *ref = av_hwdevice_ctx_alloc(AV_HWDEVICE_TYPE_D3D11VA);
    if (!ref) {
        error = "hwctx_alloc";
        return nullptr;
    }
    auto *hwctx = reinterpret_cast<AVHWDeviceContext *>(ref->data);
    auto *d3d = reinterpret_cast<AVD3D11VADeviceContext *>(hwctx->hwctx);
    d3d->device = device;
    device->AddRef();
    if (av_hwdevice_ctx_init(ref) < 0) {
        av_buffer_unref(&ref);
        error = "hwctx_init";
        return nullptr;
    }
    return ref;
#else
    (void)device;
    error = "hwctx_alloc";
    return nullptr;
#endif
}

}  // namespace audioswitch::hw

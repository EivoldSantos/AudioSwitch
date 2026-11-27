#include "hw_caps.hpp"
#include "hw_device.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <pdh.h>
#include <pdhmsg.h>
#include <windows.h>
#include <dxgi1_4.h>
#endif

namespace audioswitch::hw {
namespace {

#ifdef _WIN32

std::string wide_to_utf8(const wchar_t *text) {
    if (!text || !text[0]) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return {};
    std::string out(static_cast<size_t>(n - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), n, nullptr, nullptr);
    return out;
}

std::string luid_from_pdh(const wchar_t *name) {
    if (!name) return {};
    const wchar_t *p = wcsstr(name, L"luid_0x");
    if (!p) return {};
    unsigned high = 0;
    unsigned low = 0;
    if (swscanf_s(p, L"luid_0x%x_0x%x", &high, &low) < 2) return {};
    char buf[24];
    std::snprintf(buf, sizeof(buf), "%08x:%08x", high, low);
    return buf;
}

std::string engtype_from_pdh(const wchar_t *name) {
    if (!name) return {};
    const wchar_t *p = wcsstr(name, L"_engtype_");
    if (!p) return {};
    return wide_to_utf8(p + 9);
}

struct EngineSample {
    double util = 0;
    double decode = 0;
    double encode = 0;
    double copy = 0;
    double compute = 0;
};

struct PdhState {
    PDH_HQUERY query = nullptr;
    PDH_HCOUNTER engines = nullptr;
    bool ready = false;
};

PdhState &pdh() {
    static PdhState state;
    static std::once_flag once;
    std::call_once(once, [] {
        if (PdhOpenQueryW(nullptr, 0, &state.query) != ERROR_SUCCESS) return;
        if (PdhAddEnglishCounterW(state.query, L"\\GPU Engine(*)\\Utilization Percentage", 0, &state.engines) !=
            ERROR_SUCCESS) {
            PdhCloseQuery(state.query);
            state.query = nullptr;
            return;
        }
        PdhCollectQueryData(state.query);
        state.ready = true;
    });
    return state;
}

std::map<std::string, EngineSample> collect_engines() {
    std::map<std::string, EngineSample> out;
    auto &state = pdh();
    if (!state.ready || !state.query || !state.engines) return out;
    if (PdhCollectQueryData(state.query) != ERROR_SUCCESS) return out;
    DWORD size = 0;
    DWORD count = 0;
    PDH_STATUS status = PdhGetFormattedCounterArrayW(state.engines, PDH_FMT_DOUBLE, &size, &count, nullptr);
    if (status != PDH_MORE_DATA || size == 0) return out;
    std::vector<unsigned char> buffer(size);
    auto *items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W *>(buffer.data());
    status = PdhGetFormattedCounterArrayW(state.engines, PDH_FMT_DOUBLE, &size, &count, items);
    if (status != ERROR_SUCCESS) return out;
    for (DWORD i = 0; i < count; ++i) {
        if (items[i].FmtValue.CStatus != ERROR_SUCCESS) continue;
        const std::string luid = luid_from_pdh(items[i].szName);
        if (luid.empty()) continue;
        const double value = items[i].FmtValue.doubleValue;
        if (value < 0) continue;
        auto &sample = out[luid];
        const std::string type = engtype_from_pdh(items[i].szName);
        if (type == "Video Decode" || type == "VideoDecode") sample.decode = std::max(sample.decode, value);
        else if (type == "Video Encode" || type == "VideoEncode") sample.encode = std::max(sample.encode, value);
        else if (type == "Copy") sample.copy = std::max(sample.copy, value);
        else if (type == "Compute" || type == "Compute 0" || type == "Compute 1") {
            sample.compute = std::max(sample.compute, value);
        }
        sample.util = std::max(sample.util, value);
    }
    return out;
}

double cpu_utilization() {
    FILETIME idle{}, kernel{}, user{};
    if (!GetSystemTimes(&idle, &kernel, &user)) return 0;
    auto to_int = [](FILETIME value) {
        ULARGE_INTEGER n;
        n.LowPart = value.dwLowDateTime;
        n.HighPart = value.dwHighDateTime;
        return n;
    };
    const ULARGE_INTEGER i = to_int(idle);
    const ULARGE_INTEGER k = to_int(kernel);
    const ULARGE_INTEGER u = to_int(user);
    static ULARGE_INTEGER prev_idle{};
    static ULARGE_INTEGER prev_kernel{};
    static ULARGE_INTEGER prev_user{};
    static bool have = false;
    if (!have) {
        prev_idle = i;
        prev_kernel = k;
        prev_user = u;
        have = true;
        return 0;
    }
    const uint64_t idle_d = i.QuadPart - prev_idle.QuadPart;
    const uint64_t total_d = (k.QuadPart - prev_kernel.QuadPart) + (u.QuadPart - prev_user.QuadPart);
    prev_idle = i;
    prev_kernel = k;
    prev_user = u;
    if (total_d == 0) return 0;
    double busy = 1.0 - static_cast<double>(idle_d) / static_cast<double>(total_d);
    if (busy < 0) busy = 0;
    if (busy > 1) busy = 1;
    return busy * 100.0;
}

std::map<std::string, int> vram_used_by_luid(std::map<std::string, AdapterInfo> &by_luid) {
    std::map<std::string, int> used;
    HMODULE dxgi = LoadLibraryW(L"dxgi.dll");
    if (!dxgi) return used;
    auto create = reinterpret_cast<HRESULT(WINAPI *)(UINT, REFIID, void **)>(GetProcAddress(dxgi, "CreateDXGIFactory2"));
    if (!create) {
        FreeLibrary(dxgi);
        return used;
    }
    IDXGIFactory1 *factory = nullptr;
    if (FAILED(create(0, __uuidof(IDXGIFactory1), reinterpret_cast<void **>(&factory))) || !factory) {
        FreeLibrary(dxgi);
        return used;
    }
    for (UINT i = 0;; ++i) {
        IDXGIAdapter1 *adapter = nullptr;
        const HRESULT hr = factory->EnumAdapters1(i, &adapter);
        if (hr == DXGI_ERROR_NOT_FOUND) break;
        if (FAILED(hr) || !adapter) break;
        DXGI_ADAPTER_DESC1 desc{};
        if (SUCCEEDED(adapter->GetDesc1(&desc))) {
            char luid[24];
            std::snprintf(luid, sizeof(luid), "%08lx:%08lx", static_cast<unsigned long>(desc.AdapterLuid.HighPart),
                          static_cast<unsigned long>(desc.AdapterLuid.LowPart));
            AdapterInfo info;
            info.name = wide_to_utf8(desc.Description);
            info.luid = luid;
            info.dedicated_mib = static_cast<int>(desc.DedicatedVideoMemory / (1024 * 1024));
            info.shared_mib = static_cast<int>(desc.SharedSystemMemory / (1024 * 1024));
            info.vendor = vendor_name(desc.VendorId);
            info.vendor_id = desc.VendorId;
            info.device_id = desc.DeviceId;
            info.subsystem_id = desc.SubSysId;
            info.revision = desc.Revision;
            info.key = make_adapter_key(info);
            info.integrated = desc.VendorId == 0x8086 || (desc.DedicatedVideoMemory < 512ull * 1024 * 1024);
            info.usable = (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) == 0 && desc.VendorId != 0x1414;
            by_luid[info.luid] = info;
            IDXGIAdapter3 *adapter3 = nullptr;
            if (SUCCEEDED(adapter->QueryInterface(__uuidof(IDXGIAdapter3), reinterpret_cast<void **>(&adapter3))) &&
                adapter3) {
                DXGI_QUERY_VIDEO_MEMORY_INFO mem{};
                if (SUCCEEDED(adapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &mem))) {
                    used[info.luid] = static_cast<int>(mem.CurrentUsage / (1024 * 1024));
                }
                adapter3->Release();
            }
        }
        adapter->Release();
    }
    factory->Release();
    FreeLibrary(dxgi);
    return used;
}

#endif

double round1(double value) {
    if (value < 0) value = 0;
    if (value > 100) value = 100;
    return std::round(value * 10.0) / 10.0;
}

}  // namespace

json hw_usage_json() {
    json adapters = json::array();
#ifdef _WIN32
    std::map<std::string, AdapterInfo> live;
    const auto vram = vram_used_by_luid(live);
    const auto engines = collect_engines();
    auto snap = current_caps();
    auto push = [&](const AdapterInfo &info, const std::string &luid) {
        if (!info.usable && info.name.empty()) return;
        EngineSample sample;
        auto found = engines.find(luid);
        if (found != engines.end()) sample = found->second;
        int used = 0;
        auto mem = vram.find(luid);
        if (mem != vram.end()) used = mem->second;
        adapters.push_back({{"key", info.key},
                            {"name", info.name},
                            {"role", info.role},
                            {"integrated", info.integrated},
                            {"util", round1(sample.util)},
                            {"decode", round1(sample.decode)},
                            {"encode", round1(sample.encode)},
                            {"copy", round1(sample.copy)},
                            {"compute", round1(sample.compute)},
                            {"dedicatedUsedMiB", used},
                            {"dedicatedMiB", info.dedicated_mib}});
    };
    if (!snap.adapters.empty()) {
        for (const auto &item : snap.adapters) {
            if (!item.info.usable) continue;
            std::string luid = item.info.luid;
            if (luid.empty()) {
                for (const auto &pair : live) {
                    if (pair.second.key == item.info.key) {
                        luid = pair.first;
                        break;
                    }
                }
            }
            AdapterInfo info = item.info;
            auto live_item = live.find(luid);
            if (live_item != live.end()) {
                if (info.name.empty()) info.name = live_item->second.name;
                if (info.dedicated_mib <= 0) info.dedicated_mib = live_item->second.dedicated_mib;
            }
            push(info, luid);
        }
    } else {
        for (const auto &pair : live) {
            if (!pair.second.usable) continue;
            push(pair.second, pair.first);
        }
    }
    return {{"schemaVersion", 1},
            {"ok", true},
            {"cpu", round1(cpu_utilization())},
            {"adapters", adapters}};
#else
    return {{"schemaVersion", 1}, {"ok", true}, {"cpu", 0.0}, {"adapters", adapters}};
#endif
}

}  // namespace audioswitch::hw

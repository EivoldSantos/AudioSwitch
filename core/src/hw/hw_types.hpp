#pragma once

#include "json_util.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace audioswitch::hw {

enum class Backend { Cpu, D3D11va };

enum class Surface { Nv12, P010, Y210, Y410, Unknown };

enum class SwFormat { Yuv420p, Yuvj420p, Yuv420p10le, Yuv422p10le, Yuv444p10le, Other };

struct AdapterInfo {
    std::string key;
    std::string name;
    std::string vendor;
    uint32_t vendor_id = 0;
    uint32_t device_id = 0;
    uint32_t subsystem_id = 0;
    uint32_t revision = 0;
    std::string luid;
    std::string driver;
    int dedicated_mib = 0;
    int shared_mib = 0;
    std::string role;  // high_performance | minimum_power | other
    bool integrated = false;
    bool usable = false;
    std::string unavailable_reason;
};

struct DecodeCap {
    std::string codec;
    std::string profile;
    std::string chroma;
    int bit_depth = 8;
    int max_width = 0;
    int max_height = 0;
    std::string parity = "pending";  // passed | failed | pending | not_verifiable
};

struct QuarantineEntry {
    std::string codec;
    std::string profile;
    std::string chroma;
    int bit_depth = 8;
    std::string resolution_class;
    std::string reason;
    std::string at;
};

struct Measurement {
    std::string codec;
    int bit_depth = 8;
    std::string chroma;
    std::string resolution_class;
    std::string backend;
    double fps = 0;
};

struct AdapterCaps {
    AdapterInfo info;
    std::vector<DecodeCap> decode;
    std::string preview_encoder;
    std::vector<Measurement> measurements;
    std::vector<QuarantineEntry> quarantine;
};

struct StreamSpec {
    std::string codec;
    std::string profile;
    std::string chroma = "420";
    int bit_depth = 8;
    int width = 0;
    int height = 0;
    double fps = 0;
    double seek_interval = 0;
};

struct HwOptions {
    std::string mode = "auto";  // auto | cpu | gpu
    std::string adapter_key;
    bool battery_saver = true;
    int sessions_per_adapter = 0;
    bool preview = true;
    bool fast_analysis = false;
    bool gpu_compare = false;
    bool require_gpu = false;
    int cpu_logical = 0;
    std::string memory_budget = "light";  // light | balanced | max
};

struct Decision {
    Backend backend = Backend::Cpu;
    std::string adapter_key;
    std::string adapter_name;
    std::string reason = "user_cpu";
    std::string codec;
};

struct DecodeReport {
    Backend backend = Backend::Cpu;
    std::string adapter_key;
    std::string adapter_name;
    std::string reason;
    int64_t frames = 0;
    double decode_ms = 0;
    int fallbacks = 0;
    std::string sw_format;
    int extra_hw_frames = 0;
};

struct SessionCaps {
    std::vector<std::string> playable_codecs;
};

inline const char *backend_name(Backend b) { return b == Backend::D3D11va ? "d3d11va" : "cpu"; }

inline std::string resolution_class(int height) {
    if (height <= 576) return "sd";
    if (height <= 1080) return "hd";
    if (height <= 2160) return "uhd";
    return "8k";
}

inline json report_json(const DecodeReport &r) {
    return {{"backend", backend_name(r.backend)},
            {"adapter", r.adapter_key},
            {"adapterName", r.adapter_name},
            {"reason", r.reason},
            {"decodedFrames", r.frames},
            {"decodeMs", r.decode_ms},
            {"fallbacks", r.fallbacks},
            {"swFormat", r.sw_format}};
}

HwOptions &global_prefs();
SessionCaps &session_caps();
void set_global_prefs(const HwOptions &options);
std::string cache_path();
std::string app_version();
std::string ffmpeg_revision();

}  // namespace audioswitch::hw

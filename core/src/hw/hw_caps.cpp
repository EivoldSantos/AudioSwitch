#include "hw_caps.hpp"

#include "hw_device.hpp"
#include "io_utf8.hpp"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <ctime>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d11.h>
#include <dxgi.h>
#endif

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/opt.h>
}

namespace audioswitch::hw {
namespace {

std::recursive_mutex g_lock;
CapsSnapshot g_caps;
json g_cache = json::object();
std::map<std::string, int> g_sessions;
json g_crash_notice = json::object();
bool g_loaded = false;

struct ProfileDef {
    const char *codec;
    const char *profile;
    int bit_depth;
    const char *chroma;
#ifdef _WIN32
    GUID guid;
    DXGI_FORMAT format;
#endif
};

#ifdef _WIN32
const ProfileDef kProfiles[] = {
    {"h264", "high", 8, "420", D3D11_DECODER_PROFILE_H264_VLD_NOFGT, DXGI_FORMAT_NV12},
    {"hevc", "main", 8, "420", D3D11_DECODER_PROFILE_HEVC_VLD_MAIN, DXGI_FORMAT_NV12},
    {"hevc", "main10", 10, "420", D3D11_DECODER_PROFILE_HEVC_VLD_MAIN10, DXGI_FORMAT_P010},
    {"vp9", "profile0", 8, "420", D3D11_DECODER_PROFILE_VP9_VLD_PROFILE0, DXGI_FORMAT_NV12},
    {"vp9", "profile2", 10, "420", D3D11_DECODER_PROFILE_VP9_VLD_10BIT_PROFILE2, DXGI_FORMAT_P010},
    {"av1", "profile0", 8, "420", D3D11_DECODER_PROFILE_AV1_VLD_PROFILE0, DXGI_FORMAT_NV12},
    {"mpeg2", "main", 8, "420", D3D11_DECODER_PROFILE_MPEG2_VLD, DXGI_FORMAT_NV12},
    {"vc1", "main", 8, "420", D3D11_DECODER_PROFILE_VC1_VLD, DXGI_FORMAT_NV12},
};
#else
const ProfileDef kProfiles[] = {};
#endif

int max_size_for(ID3D11VideoDevice *video, const GUID &guid, DXGI_FORMAT format) {
#ifdef _WIN32
    const int sizes[][2] = {{7680, 4320}, {3840, 2160}, {1920, 1080}, {1280, 720}};
    for (const auto &wh : sizes) {
        D3D11_VIDEO_DECODER_DESC desc{};
        desc.Guid = guid;
        desc.SampleWidth = static_cast<UINT>(wh[0]);
        desc.SampleHeight = static_cast<UINT>(wh[1]);
        desc.OutputFormat = format;
        UINT count = 0;
        if (SUCCEEDED(video->GetVideoDecoderConfigCount(&desc, &count)) && count > 0) return wh[0];
    }
#else
    (void)video;
    (void)guid;
    (void)format;
#endif
    return 0;
}

std::string now_iso() {
    const auto t = std::time(nullptr);
    std::tm tm{};
#ifdef _WIN32
    gmtime_s(&tm, &t);
#else
    gmtime_r(&t, &tm);
#endif
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tm);
    return buf;
}

json adapter_to_json(const AdapterCaps &adapter) {
    json decode = json::array();
    for (const auto &cap : adapter.decode) {
        decode.push_back({{"codec", cap.codec},
                          {"profile", cap.profile},
                          {"chroma", cap.chroma},
                          {"bitDepth", cap.bit_depth},
                          {"maxWidth", cap.max_width},
                          {"maxHeight", cap.max_height},
                          {"parity", cap.parity}});
    }
    json measurements = json::array();
    for (const auto &m : adapter.measurements) {
        measurements.push_back({{"codec", m.codec},
                                {"bitDepth", m.bit_depth},
                                {"chroma", m.chroma},
                                {"resolutionClass", m.resolution_class},
                                {"backend", m.backend},
                                {"fps", m.fps}});
    }
    json quarantine = json::array();
    for (const auto &q : adapter.quarantine) {
        quarantine.push_back({{"codec", q.codec},
                              {"profile", q.profile},
                              {"chroma", q.chroma},
                              {"bitDepth", q.bit_depth},
                              {"resolutionClass", q.resolution_class},
                              {"reason", q.reason},
                              {"at", q.at}});
    }
    return {{"key", adapter.info.key},
            {"name", adapter.info.name},
            {"vendor", adapter.info.vendor},
            {"driver", adapter.info.driver},
            {"luid", adapter.info.luid},
            {"dedicatedMiB", adapter.info.dedicated_mib},
            {"sharedMiB", adapter.info.shared_mib},
            {"role", adapter.info.role},
            {"integrated", adapter.info.integrated},
            {"usable", adapter.info.usable},
            {"unavailableReason", adapter.info.unavailable_reason},
            {"decode", decode},
            {"previewEncoder", adapter.preview_encoder},
            {"measurements", measurements},
            {"quarantine", quarantine}};
}

AdapterCaps adapter_from_json(const json &value) {
    AdapterCaps adapter;
    adapter.info.key = value.value("key", "");
    adapter.info.name = value.value("name", "");
    adapter.info.vendor = value.value("vendor", "");
    adapter.info.driver = value.value("driver", "");
    adapter.info.luid = value.value("luid", "");
    adapter.info.dedicated_mib = value.value("dedicatedMiB", 0);
    adapter.info.shared_mib = value.value("sharedMiB", 0);
    adapter.info.role = value.value("role", "");
    adapter.info.integrated = value.value("integrated", false);
    adapter.info.usable = value.value("usable", false);
    adapter.info.unavailable_reason = value.value("unavailableReason", "");
    adapter.preview_encoder = value.value("previewEncoder", "");
    if (value.contains("decode") && value["decode"].is_array()) {
        for (const auto &item : value["decode"]) {
            DecodeCap cap;
            cap.codec = item.value("codec", "");
            cap.profile = item.value("profile", "");
            cap.chroma = item.value("chroma", "420");
            cap.bit_depth = item.value("bitDepth", 8);
            cap.max_width = item.value("maxWidth", 0);
            cap.max_height = item.value("maxHeight", 0);
            cap.parity = item.value("parity", "pending");
            adapter.decode.push_back(std::move(cap));
        }
    }
    if (value.contains("measurements") && value["measurements"].is_array()) {
        for (const auto &item : value["measurements"]) {
            Measurement m;
            m.codec = item.value("codec", "");
            m.bit_depth = item.value("bitDepth", 8);
            m.chroma = item.value("chroma", "420");
            m.resolution_class = item.value("resolutionClass", "");
            m.backend = item.value("backend", "");
            m.fps = item.value("fps", 0.0);
            adapter.measurements.push_back(m);
        }
    }
    if (value.contains("quarantine") && value["quarantine"].is_array()) {
        for (const auto &item : value["quarantine"]) {
            QuarantineEntry q;
            q.codec = item.value("codec", "");
            q.profile = item.value("profile", "");
            q.chroma = item.value("chroma", "420");
            q.bit_depth = item.value("bitDepth", 8);
            q.resolution_class = item.value("resolutionClass", "");
            q.reason = item.value("reason", "");
            q.at = item.value("at", "");
            adapter.quarantine.push_back(q);
        }
    }
    return adapter;
}

bool encoder_opens(const char *name, bool hw) {
    const AVCodec *codec = avcodec_find_encoder_by_name(name);
    if (!codec) return false;
    AVCodecContext *ctx = avcodec_alloc_context3(codec);
    if (!ctx) return false;
    ctx->width = 256;
    ctx->height = 144;
    ctx->time_base = {1, 30};
    ctx->framerate = {30, 1};
    ctx->pix_fmt = AV_PIX_FMT_NV12;
    ctx->bit_rate = 200000;
    AVDictionary *opts = nullptr;
    if (hw && std::strcmp(name, "h264_mf") == 0) av_dict_set(&opts, "hw_encoding", "1", 0);
    if (std::strcmp(name, "h264_nvenc") == 0) {
        av_dict_set(&opts, "preset", "p4", 0);
        av_dict_set(&opts, "tune", "ll", 0);
        ctx->pix_fmt = AV_PIX_FMT_NV12;
    }
    const int status = avcodec_open2(ctx, codec, &opts);
    av_dict_free(&opts);
    avcodec_free_context(&ctx);
    return status >= 0;
}

}  // namespace

std::string pick_preview_encoder(const AdapterCaps &adapter) {
    if (adapter.info.vendor == "nvidia" && encoder_opens("h264_nvenc", true)) return "h264_nvenc";
    if (adapter.info.vendor == "amd" && encoder_opens("h264_amf", true)) return "h264_amf";
    if (encoder_opens("h264_mf", true)) return "h264_mf";
    if (encoder_opens("h264_mf", false)) return "h264_mf_sw";
    return {};
}

void query_decode_caps(AdapterCaps &adapter) {
#ifdef _WIN32
    DeviceHandle device;
    std::string error;
    if (!open_device(adapter.info, device, error) || !device.video) {
        adapter.info.usable = false;
        adapter.info.unavailable_reason = error.empty() ? "no_video_device" : error;
        return;
    }
    adapter.decode.clear();
    const UINT count = device.video->GetVideoDecoderProfileCount();
    std::vector<GUID> available(count);
    for (UINT i = 0; i < count; ++i) device.video->GetVideoDecoderProfile(i, &available[i]);
    auto has = [&](const GUID &g) {
        for (const auto &item : available) {
            if (IsEqualGUID(item, g)) return true;
        }
        return false;
    };
    for (const auto &def : kProfiles) {
        if (!has(def.guid)) continue;
        BOOL ok = FALSE;
        if (FAILED(device.video->CheckVideoDecoderFormat(&def.guid, def.format, &ok)) || !ok) continue;
        const int max_w = max_size_for(device.video, def.guid, def.format);
        if (max_w <= 0) continue;
        DecodeCap cap;
        cap.codec = def.codec;
        cap.profile = def.profile;
        cap.bit_depth = def.bit_depth;
        cap.chroma = def.chroma;
        cap.max_width = max_w;
        cap.max_height = max_w == 7680 ? 4320 : max_w == 3840 ? 2160 : max_w == 1920 ? 1080 : 720;
        cap.parity = std::strcmp(def.codec, "av1") == 0 ? "not_verifiable" : "pending";
        adapter.decode.push_back(std::move(cap));
    }
    adapter.preview_encoder = pick_preview_encoder(adapter);
#else
    (void)adapter;
#endif
}

void save_cache() {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    json adapters = json::array();
    for (const auto &item : g_caps.adapters) adapters.push_back(adapter_to_json(item));
    g_cache["schemaVersion"] = 1;
    g_cache["appVersion"] = app_version();
    g_cache["ffmpegRevision"] = ffmpeg_revision();
    g_cache["adapters"] = adapters;
    std::string error;
    const auto text = g_cache.dump(2);
    audioswitch::io::write_file(cache_path(), text.data(), text.size(), error);
}

void load_cache() {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (g_loaded) return;
    g_loaded = true;
    std::string text;
    std::string error;
    if (!audioswitch::io::read_file(cache_path(), text, error) || text.empty()) return;
    json parsed;
    try {
        parsed = json::parse(text);
    } catch (...) {
        return;
    }
    if (parsed.value("appVersion", "") != app_version() || parsed.value("ffmpegRevision", "") != ffmpeg_revision()) {
        return;
    }
    g_cache = parsed;
    if (parsed.contains("openSession") && parsed["openSession"].is_object()) {
        g_crash_notice = {{"adapter", parsed["openSession"].value("adapterKey", "")},
                          {"codec", parsed["openSession"].value("codec", "")},
                          {"driver", parsed["openSession"].value("driver", "")}};
    }
    if (parsed.contains("adapters") && parsed["adapters"].is_array()) {
        for (const auto &item : parsed["adapters"]) g_caps.adapters.push_back(adapter_from_json(item));
    }
}

CapsSnapshot current_caps() {
    load_cache();
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (!g_caps.adapters.empty()) return g_caps;
    std::string error;
    auto listed = enumerate_adapters(error);
    CapsSnapshot snap;
    for (auto &info : listed) {
        AdapterCaps adapter;
        adapter.info = info;
        if (info.usable) query_decode_caps(adapter);
        snap.adapters.push_back(std::move(adapter));
    }
    g_caps = snap;
    save_cache();
    return g_caps;
}

json hw_info_json(bool redetect) {
    if (redetect) {
        std::lock_guard<std::recursive_mutex> lock(g_lock);
        g_loaded = true;
        g_caps = {};
        g_cache = json::object();
    }
    auto snap = current_caps();
    if (redetect) {
        for (auto &adapter : snap.adapters) {
            if (adapter.info.usable) query_decode_caps(adapter);
        }
        std::lock_guard<std::recursive_mutex> lock(g_lock);
        g_caps = snap;
        save_cache();
    }
    json adapters = json::array();
    int usable = 0;
    json quarantine = json::array();
    for (const auto &item : snap.adapters) {
        adapters.push_back(adapter_to_json(item));
        if (item.info.usable) usable += 1;
        for (const auto &q : item.quarantine) {
            json row = {{"adapter", item.info.key}, {"name", item.info.name}};
            row.update(json{{"codec", q.codec}, {"reason", q.reason}, {"at", q.at}});
            quarantine.push_back(row);
        }
    }
    json notice = crash_notice();
    return {{"schemaVersion", 1},
            {"ok", true},
            {"appVersion", app_version()},
            {"ffmpegRevision", ffmpeg_revision()},
            {"levels", {{"decode", true}, {"fastAnalysis", false}, {"gpuCompare", false}}},
            {"onBattery", on_battery()},
            {"cpuLogical", cpu_logical_count()},
            {"usableAdapters", usable},
            {"adapters", adapters},
            {"quarantine", quarantine},
            {"crashNotice", notice},
            {"playableCodecs", session_caps().playable_codecs},
            {"prefs",
             {{"mode", global_prefs().mode},
              {"adapter", global_prefs().adapter_key},
              {"batterySaver", global_prefs().battery_saver},
              {"sessionsPerAdapter", global_prefs().sessions_per_adapter},
              {"preview", global_prefs().preview},
              {"fastAnalysis", global_prefs().fast_analysis},
              {"gpuCompare", global_prefs().gpu_compare},
              {"memoryBudget", global_prefs().memory_budget}}}};
}

json reenable(const json &combination) {
    const std::string key = combination.value("adapter", combination.value("key", ""));
    const std::string codec = combination.value("codec", "");
    load_cache();
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    for (auto &adapter : g_caps.adapters) {
        if (!key.empty() && adapter.info.key != key) continue;
        adapter.quarantine.erase(std::remove_if(adapter.quarantine.begin(), adapter.quarantine.end(),
                                                [&](const QuarantineEntry &q) {
                                                    return codec.empty() || q.codec == codec;
                                                }),
                                 adapter.quarantine.end());
    }
    save_cache();
    return hw_info_json(false);
}

json benchmark(const json &, std::string &error) {
    error.clear();
    return {{"schemaVersion", 1},
            {"ok", true},
            {"note", "Benchmark uses the embedded clip comparison on the next hw-test run."},
            {"info", hw_info_json(false)}};
}

void record_measurement(const std::string &adapter_key, const StreamSpec &spec, const std::string &backend,
                        double fps) {
    load_cache();
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    for (auto &adapter : g_caps.adapters) {
        if (adapter.info.key != adapter_key) continue;
        Measurement m;
        m.codec = codec_family(spec.codec);
        m.bit_depth = spec.bit_depth;
        m.chroma = spec.chroma;
        m.resolution_class = resolution_class(spec.height);
        m.backend = backend;
        m.fps = fps;
        adapter.measurements.push_back(m);
        if (adapter.measurements.size() > 20) {
            adapter.measurements.erase(adapter.measurements.begin(),
                                       adapter.measurements.begin() +
                                           static_cast<std::ptrdiff_t>(adapter.measurements.size() - 20));
        }
    }
    save_cache();
}

void quarantine(const std::string &adapter_key, const StreamSpec &spec, const std::string &reason) {
    load_cache();
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    for (auto &adapter : g_caps.adapters) {
        if (adapter.info.key != adapter_key) continue;
        QuarantineEntry q;
        q.codec = codec_family(spec.codec);
        q.profile = spec.profile;
        q.chroma = spec.chroma;
        q.bit_depth = spec.bit_depth;
        q.resolution_class = resolution_class(spec.height);
        q.reason = reason;
        q.at = now_iso();
        adapter.quarantine.push_back(q);
        for (auto &cap : adapter.decode) {
            if (cap.codec == q.codec && cap.bit_depth == q.bit_depth) cap.parity = "failed";
        }
    }
    save_cache();
}

bool has_open_session_marker() {
    load_cache();
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    return g_cache.contains("openSession") && g_cache["openSession"].is_object();
}

void set_open_session_marker(const std::string &adapter_key, const std::string &codec) {
    load_cache();
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    g_cache["openSession"] = {{"adapterKey", adapter_key}, {"codec", codec}, {"at", now_iso()}};
    std::string error;
    const auto text = g_cache.dump(2);
    audioswitch::io::write_file(cache_path(), text.data(), text.size(), error);
}

void clear_open_session_marker() {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (g_cache.contains("openSession")) g_cache.erase("openSession");
    std::string error;
    const auto text = g_cache.dump(2);
    audioswitch::io::write_file(cache_path(), text.data(), text.size(), error);
}

bool acquire_session(const std::string &adapter_key, int limit, bool wait, int wait_ms) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(wait_ms);
    for (;;) {
        {
            std::lock_guard<std::recursive_mutex> lock(g_lock);
            int &used = g_sessions[adapter_key];
            if (used < limit) {
                used += 1;
                return true;
            }
            if (!wait) return false;
        }
        if (std::chrono::steady_clock::now() >= deadline) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
}

void release_session(const std::string &adapter_key) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    auto found = g_sessions.find(adapter_key);
    if (found == g_sessions.end()) return;
    if (found->second > 0) found->second -= 1;
}

json crash_notice() {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    return g_crash_notice.is_object() ? g_crash_notice : json::object();
}

void set_playable_codecs(const std::vector<std::string> &codecs) { session_caps().playable_codecs = codecs; }

}  // namespace audioswitch::hw

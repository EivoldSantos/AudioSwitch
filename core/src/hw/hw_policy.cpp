#include "hw_policy.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <mutex>

namespace audioswitch::hw {
namespace {

std::mutex g_test_lock;
CapsSnapshot g_test;
bool g_has_test = false;

HwOptions g_prefs;
SessionCaps g_session;

std::string lower(std::string text) {
    for (char &c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

const AdapterCaps *find_adapter(const CapsSnapshot &caps, const std::string &key) {
    for (const auto &item : caps.adapters) {
        if (item.info.key == key) return &item;
    }
    return nullptr;
}

const AdapterCaps *by_role(const CapsSnapshot &caps, const std::string &role) {
    for (const auto &item : caps.adapters) {
        if (item.info.usable && item.info.role == role) return &item;
    }
    return nullptr;
}

double measured_fps(const AdapterCaps &adapter, const StreamSpec &spec, const std::string &backend) {
    std::vector<double> values;
    const std::string cls = resolution_class(spec.height);
    for (const auto &m : adapter.measurements) {
        if (m.codec == spec.codec && m.bit_depth == spec.bit_depth && m.chroma == spec.chroma &&
            m.resolution_class == cls && m.backend == backend) {
            values.push_back(m.fps);
        }
    }
    if (values.empty()) return 0;
    std::sort(values.begin(), values.end());
    return values[values.size() / 2];
}

}  // namespace

HwOptions &global_prefs() { return g_prefs; }
SessionCaps &session_caps() { return g_session; }
void set_global_prefs(const HwOptions &options) { g_prefs = options; }

std::string codec_family(const std::string &codec) {
    const std::string c = lower(codec);
    if (c == "h264" || c == "avc" || c == "avc1") return "h264";
    if (c == "hevc" || c == "h265" || c == "hvc1" || c == "hev1") return "hevc";
    if (c == "av1" || c == "av01") return "av1";
    if (c == "vp9" || c == "vp09") return "vp9";
    if (c == "mpeg2video" || c == "mpeg2") return "mpeg2";
    if (c == "vc1" || c == "wmv3") return c == "wmv3" ? "wmv3" : "vc1";
    return c;
}

int default_sessions(const AdapterInfo &info, const HwOptions &options) {
    if (options.sessions_per_adapter > 0) return options.sessions_per_adapter;
    const int base = info.integrated ? 1 : 2;
    if (options.memory_budget == "max") return std::min(8, base * 2);
    return base;
}

int extra_hw_frames_for(int width, int height, int bit_depth, int dedicated_mib, const std::string &budget) {
    if (budget.empty() || budget == "light") return 4;
    const int aligned_w = std::max(16, (width + 15) & ~15);
    const int aligned_h = std::max(16, (height + 15) & ~15);
    const int sample = bit_depth > 8 ? 2 : 1;
    const int bytes = std::max(1, aligned_w * aligned_h * 3 / 2 * sample);
    const double frac = budget == "max" ? 0.70 : 0.45;
    // DXVA addresses at most 127 surfaces; FFmpeg adds up to ~20 of its own for H.264/HEVC references.
    const int cap = budget == "max" ? 100 : 48;
    const int64_t target = static_cast<int64_t>(std::max(256, dedicated_mib)) * 1024 * 1024 * frac;
    int extra = static_cast<int>(target / bytes) - 16;
    if (extra < 8) extra = 8;
    if (extra > cap) extra = cap;
    return extra;
}

int decode_lookahead_for(const std::string &budget) {
    if (budget == "max") return 32;
    if (budget == "balanced") return 12;
    return 0;
}

bool combination_allowed(const AdapterCaps &adapter, const StreamSpec &spec, std::string &reason) {
    if (!adapter.info.usable) {
        reason = "adapter_unavailable";
        return false;
    }
    const std::string family = codec_family(spec.codec);
    const std::string cls = resolution_class(spec.height);
    for (const auto &q : adapter.quarantine) {
        if (q.codec == family && q.bit_depth == spec.bit_depth && q.chroma == spec.chroma &&
            (q.resolution_class.empty() || q.resolution_class == cls)) {
            reason = "quarantined";
            return false;
        }
    }
    bool found = false;
    for (const auto &cap : adapter.decode) {
        if (cap.codec != family) continue;
        if (spec.bit_depth && cap.bit_depth != spec.bit_depth) continue;
        if (!spec.chroma.empty() && cap.chroma != spec.chroma) continue;
        if (spec.width > cap.max_width || spec.height > cap.max_height) continue;
        found = true;
        if (cap.parity == "failed") {
            reason = "parity_failed";
            return false;
        }
        if (cap.parity == "not_verifiable" && family == "av1") {
            reason = "unsupported_codec";
            return false;
        }
        return true;
    }
    reason = found ? "unsupported_profile" : "unsupported_profile";
    return false;
}

std::string pick_adapter(const StreamSpec &spec, const HwOptions &options, const CapsSnapshot &caps,
                         const RuntimeState &runtime, std::string &reason) {
    if (!options.adapter_key.empty()) {
        if (const auto *fixed = find_adapter(caps, options.adapter_key)) {
            std::string local;
            if (combination_allowed(*fixed, spec, local)) return fixed->info.key;
            reason = local;
        } else {
            reason = "adapter_unavailable";
        }
    }
    const bool battery = runtime.on_battery && options.battery_saver;
    const AdapterCaps *preferred = by_role(caps, battery ? "minimum_power" : "high_performance");
    const AdapterCaps *other = by_role(caps, battery ? "high_performance" : "minimum_power");
    std::string local;
    if (preferred && combination_allowed(*preferred, spec, local)) return preferred->info.key;
    if (other && combination_allowed(*other, spec, local)) return other->info.key;
    for (const auto &item : caps.adapters) {
        if (combination_allowed(item, spec, local)) return item.info.key;
    }
    if (reason.empty()) reason = local.empty() ? "unsupported_profile" : local;
    return {};
}

Decision decide(const StreamSpec &spec, const HwOptions &options, const CapsSnapshot &caps,
                const RuntimeState &runtime) {
    Decision out;
    out.codec = codec_family(spec.codec);
    const std::string mode = options.mode.empty() ? "auto" : options.mode;
    if (mode == "cpu") {
        out.reason = "user_cpu";
        return out;
    }
    if (spec.seek_interval > 30.0) {
        out.reason = "heuristic";
        return out;
    }
    std::string reason;
    const std::string key = pick_adapter(spec, options, caps, runtime, reason);
    if (key.empty()) {
        out.reason = reason.empty() ? "unsupported_profile" : reason;
        return out;
    }
    const AdapterCaps *adapter = find_adapter(caps, key);
    if (!adapter) {
        out.reason = "adapter_unavailable";
        return out;
    }
    const int limit = default_sessions(adapter->info, options);
    if (runtime.gpu_sessions_in_use >= limit) {
        if (mode == "gpu") {
            out.reason = "busy";
        } else {
            out.reason = "busy";
            return out;
        }
    }
    const double gpu_fps = measured_fps(*adapter, spec, "d3d11va");
    const double cpu_fps = measured_fps(*adapter, spec, "cpu");
    bool use_gpu = true;
    std::string why = "heuristic";
    bool has_discrete = false;
    for (const auto &item : caps.adapters) {
        if (item.info.usable && !item.info.integrated) has_discrete = true;
    }
    if (gpu_fps > 0 && cpu_fps > 0) {
        use_gpu = gpu_fps >= 0.9 * cpu_fps;
        why = use_gpu ? "measured" : "measured_slower";
    } else {
        const std::string family = codec_family(spec.codec);
        const int cores = options.cpu_logical > 0 ? options.cpu_logical : runtime.cpu_logical;
        const bool heavy = family == "hevc" || family == "av1" || family == "vp9" || spec.bit_depth >= 10 ||
                           spec.height > 1080;
        const bool light1080 = (family == "h264" || family == "mpeg2" || family == "vc1" || family == "wmv3") &&
                               spec.bit_depth <= 8 && spec.height <= 1080;
        if (heavy) {
            use_gpu = true;
            why = "heuristic";
        } else if (light1080 && cores >= 8 && !has_discrete) {
            use_gpu = false;
            why = "heuristic";
        } else {
            use_gpu = true;
            why = "heuristic";
        }
    }
    if (mode == "gpu") {
        use_gpu = true;
        why = "user_gpu";
    } else if (!options.adapter_key.empty()) {
        use_gpu = true;
        why = "pinned_adapter";
    }
    if (!use_gpu) {
        out.reason = why;
        return out;
    }
    out.backend = Backend::D3D11va;
    out.adapter_key = adapter->info.key;
    out.adapter_name = adapter->info.name;
    out.reason = why;
    return out;
}

std::vector<SceneWorkShare> plan_scene_shares(const std::string &memory_budget, const std::string &hw_mode,
                                              const std::string &preferred_key, bool preferred_supports,
                                              const std::string &aux_key, bool aux_supports) {
    std::vector<SceneWorkShare> out;
    auto skip = [&](const char *role, const std::string &key, const char *why) {
        SceneWorkShare row;
        row.role = role;
        row.adapter_key = key;
        row.hwaccel = std::string(role) == "cpu" ? "cpu" : "gpu";
        row.reason = why;
        row.skipped = true;
        out.push_back(std::move(row));
    };
    auto take = [&](const char *role, const std::string &key, const char *accel, double weight, const char *why) {
        SceneWorkShare row;
        row.role = role;
        row.adapter_key = key;
        row.hwaccel = accel;
        row.weight = weight;
        row.reason = why;
        out.push_back(std::move(row));
    };
    const std::string mode = hw_mode.empty() ? "auto" : hw_mode;
    const std::string budget = memory_budget.empty() ? "light" : memory_budget;
    if (mode == "cpu" || !preferred_supports) {
        if (!preferred_supports && mode != "cpu") skip("preferred", preferred_key, "unsupported_profile");
        take("cpu", {}, "cpu", 1.0, mode == "cpu" ? "user_cpu" : "preferred_unsupported");
        if (!aux_key.empty() && !aux_supports) skip("auxiliary", aux_key, "unsupported_profile");
        return out;
    }
    if (budget == "light") {
        take("preferred", preferred_key, "gpu", 1.0, "profile_light_primary_only");
        if (!aux_key.empty()) skip("auxiliary", aux_key, aux_supports ? "profile_light_keeps_aux_idle" : "unsupported_profile");
        skip("cpu", {}, "profile_light_keeps_cpu_off_ref");
        return out;
    }
    const bool use_aux = aux_supports && !aux_key.empty();
    const bool use_cpu = budget == "max";
    if (!use_aux) skip("auxiliary", aux_key, aux_key.empty() ? "no_aux_adapter" : "unsupported_profile");
    if (!use_cpu) skip("cpu", {}, "profile_balanced_cpu_reserved_for_audio");
    if (use_aux && use_cpu) {
        take("preferred", preferred_key, "gpu", 0.58, "profile_max_primary");
        take("auxiliary", aux_key, "gpu", 0.27, "profile_max_aux_codec_ok");
        take("cpu", {}, "cpu", 0.15, "profile_max_cpu_tail");
    } else if (use_aux) {
        take("preferred", preferred_key, "gpu", 0.72, "profile_balanced_primary");
        take("auxiliary", aux_key, "gpu", 0.28, "profile_balanced_aux_codec_ok");
    } else if (use_cpu) {
        take("preferred", preferred_key, "gpu", 0.78, "profile_max_primary_no_aux");
        take("cpu", {}, "cpu", 0.22, "profile_max_cpu_tail");
    } else {
        take("preferred", preferred_key, "gpu", 1.0, "profile_primary_only");
    }
    return out;
}

void set_test_snapshot(const CapsSnapshot &caps) {
    std::lock_guard<std::mutex> lock(g_test_lock);
    g_test = caps;
    g_has_test = true;
}

const CapsSnapshot *test_snapshot() {
    std::lock_guard<std::mutex> lock(g_test_lock);
    return g_has_test ? &g_test : nullptr;
}

void clear_test_snapshot() {
    std::lock_guard<std::mutex> lock(g_test_lock);
    g_has_test = false;
    g_test = {};
}

}  // namespace audioswitch::hw

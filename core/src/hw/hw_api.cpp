#include "audioswitch.h"

#include "hw_caps.hpp"
#include "hw_policy.hpp"
#include "hw_types.hpp"
#include "json_util.hpp"

#include <vector>

namespace {
using audioswitch::copy_json;
using audioswitch::failure;
using audioswitch::guarded;
using audioswitch::hw::global_prefs;
using audioswitch::hw::hw_info_json;
using audioswitch::hw::hw_usage_json;
using audioswitch::json;
using audioswitch::hw::HwOptions;
using audioswitch::hw::reenable;
using audioswitch::hw::set_global_prefs;
using audioswitch::hw::set_playable_codecs;

HwOptions prefs_from_json(const json &value) {
    HwOptions options = global_prefs();
    if (!value.is_object()) return options;
    if (value.contains("mode") && value["mode"].is_string()) options.mode = value["mode"].get<std::string>();
    if (value.contains("hwaccel") && value["hwaccel"].is_string()) options.mode = value["hwaccel"].get<std::string>();
    if (value.contains("adapter") && value["adapter"].is_string()) options.adapter_key = value["adapter"].get<std::string>();
    if (value.contains("gpuAdapter") && value["gpuAdapter"].is_string()) {
        options.adapter_key = value["gpuAdapter"].get<std::string>();
    }
    if (value.contains("batterySaver") && value["batterySaver"].is_boolean()) {
        options.battery_saver = value["batterySaver"].get<bool>();
    }
    if (value.contains("sessionsPerAdapter") && value["sessionsPerAdapter"].is_number_integer()) {
        options.sessions_per_adapter = value["sessionsPerAdapter"].get<int>();
    }
    if (value.contains("preview") && value["preview"].is_boolean()) options.preview = value["preview"].get<bool>();
    if (value.contains("fastAnalysis") && value["fastAnalysis"].is_boolean()) {
        options.fast_analysis = value["fastAnalysis"].get<bool>();
    }
    if (value.contains("gpuCompare") && value["gpuCompare"].is_boolean()) {
        options.gpu_compare = value["gpuCompare"].get<bool>();
    }
    if (value.contains("requireGpu") && value["requireGpu"].is_boolean()) {
        options.require_gpu = value["requireGpu"].get<bool>();
    }
    if (value.contains("memoryBudget") && value["memoryBudget"].is_string()) {
        const auto budget = value["memoryBudget"].get<std::string>();
        if (budget == "max" || budget == "balanced" || budget == "light") options.memory_budget = budget;
    }
    return options;
}

}  // namespace

extern "C" char *as_hw_info(const char *options_json) {
    return guarded([&] {
        json request = json::object();
        if (options_json && options_json[0]) request = json::parse(options_json);
        set_global_prefs(prefs_from_json(request.contains("gpu") ? request["gpu"] : request));
        return hw_info_json(false);
    });
}

extern "C" char *as_hw_redetect(void) {
    return guarded([] { return hw_info_json(true); });
}

extern "C" char *as_hw_benchmark(const char *options_json) {
    return guarded([&] {
        json request = json::object();
        if (options_json && options_json[0]) request = json::parse(options_json);
        std::string error;
        auto result = audioswitch::hw::benchmark(request, error);
        if (!error.empty()) return failure("hw_benchmark", error);
        return result;
    });
}

extern "C" char *as_hw_reenable(const char *combination_json) {
    return guarded([&] {
        json request = json::object();
        if (combination_json && combination_json[0]) request = json::parse(combination_json);
        return reenable(request);
    });
}

extern "C" char *as_hw_usage(void) {
    return guarded([] { return hw_usage_json(); });
}

extern "C" char *as_set_session_caps(const char *json_text) {
    return guarded([&] {
        json request = json::object();
        if (json_text && json_text[0]) request = json::parse(json_text);
        std::vector<std::string> codecs;
        if (request.contains("playableCodecs") && request["playableCodecs"].is_array()) {
            for (const auto &item : request["playableCodecs"]) {
                if (item.is_string()) codecs.push_back(item.get<std::string>());
            }
        }
        set_playable_codecs(codecs);
        if (request.contains("gpu")) set_global_prefs(prefs_from_json(request["gpu"]));
        return json{{"schemaVersion", 1}, {"ok", true}, {"playableCodecs", codecs}};
    });
}

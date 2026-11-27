#include "audioswitch.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <stdexcept>
#include <utility>

#include "hw/hw_policy.hpp"
#include "json_util.hpp"
#include "visual.hpp"

namespace {
using audioswitch::failure;
using audioswitch::guarded;
using audioswitch::json;
namespace visual = audioswitch::visual;

std::string required_string(const json &request, const char *key) {
    const auto found = request.find(key);
    if (found == request.end() || !found->is_string() || found->get<std::string>().empty()) {
        throw std::invalid_argument(std::string("Field '") + key + "' must be a non-empty string");
    }
    return found->get<std::string>();
}

std::string frame_name(int number) {
    char text[32];
    std::snprintf(text, sizeof(text), "frame_%06d.png", number);
    return text;
}

std::string hex64(uint64_t value) {
    char text[32];
    std::snprintf(text, sizeof(text), "%016llx", static_cast<unsigned long long>(value));
    return text;
}

// CRC-32 (polinomio 0xEDB88320), o mesmo de zlib.crc32, para comparar quadros com o oraculo.
uint32_t crc32(const std::vector<uint8_t> &bytes) {
    static const auto table = [] {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            t[i] = c;
        }
        return t;
    }();
    uint32_t crc = 0xFFFFFFFFu;
    for (const uint8_t byte : bytes) crc = table[(crc ^ byte) & 0xFF] ^ (crc >> 8);
    return crc ^ 0xFFFFFFFFu;
}

std::string hex32(uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "%08x", value);
    return text;
}

json parse_request(const char *text) {
    if (!text) throw std::invalid_argument("Request is empty");
    return json::parse(text);
}

visual::UniformOptions parse_uniform_options(const json &request) {
    visual::UniformOptions options;
    options.interval = request.value("uniformInterval", request.value("interval", 0.0));
    options.match_threshold = request.value("uniformMatchThreshold", request.value("matchThreshold", 0.7));
    options.crop_center = request.value("cropCenter", 0.70);
    options.min_variance = request.value("minVariance", 150.0);
    options.min_laplacian = request.value("minLaplacian", 40.0);
    options.min_edge_pixels = request.value("minEdgePixels", 300.0);
    return options;
}

visual::AudioBounds parse_audio_bounds(const json &request) {
    const auto found = request.find("audio");
    if (found == request.end() || !found->is_object()) {
        throw std::invalid_argument("Field 'audio' must be an object with refStart/refEnd/foreignStart/foreignEnd");
    }
    visual::AudioBounds audio;
    const auto number = [&](const char *key) {
        const auto value = found->find(key);
        if (value == found->end() || !value->is_number()) {
            throw std::invalid_argument(std::string("Field 'audio.") + key + "' must be a number");
        }
        return value->get<double>();
    };
    audio.ref_start = number("refStart");
    audio.ref_end = number("refEnd");
    audio.foreign_start = number("foreignStart");
    audio.foreign_end = number("foreignEnd");
    return audio;
}

std::vector<std::pair<double, double>> parse_existing_anchors(const json &request) {
    std::vector<std::pair<double, double>> existing;
    const auto found = request.find("anchors");
    if (found == request.end() || found->is_null()) return existing;
    if (!found->is_array()) throw std::invalid_argument("Field 'anchors' must be an array");
    for (const auto &item : *found) {
        if (!item.is_object() || !item.contains("ref") || !item.contains("foreign") || !item["ref"].is_number() ||
            !item["foreign"].is_number()) {
            throw std::invalid_argument("Each anchor must have numeric 'ref' and 'foreign'");
        }
        existing.emplace_back(item["ref"].get<double>(), item["foreign"].get<double>());
    }
    return existing;
}

json uniform_stats_json(const visual::UniformStats &stats) {
    return {{"attempted", stats.attempted},
            {"qualityRejected", stats.quality_rejected},
            {"noMatch", stats.no_match},
            {"accepted", stats.accepted}};
}

json find_anchors(const char *request_json) {
    json request;
    try {
        request = parse_request(request_json);
    } catch (const std::exception &error) {
        return failure("invalid_request", error.what());
    }
    visual::SceneRequest ref_request;
    visual::SceneRequest foreign_request;
    visual::MatchOptions options;
    visual::UniformOptions uniform;
    try {
        ref_request.path = required_string(request, "ref");
        foreign_request.path = required_string(request, "foreign");
        ref_request.threshold = foreign_request.threshold = request.value("sceneThreshold", 0.25);
        options.match_threshold = request.value("matchThreshold", 0.7);
        options.similarity_threshold = request.value("similarityThreshold", 4);
        options.precise = request.value("precise", false);
        options.keep_aspect = request.value("keepAspect", false);
        uniform = parse_uniform_options(request);
        const auto hwaccel = request.value("hwaccel", std::string("auto"));
        const auto gpu_adapter = request.value("gpuAdapter", std::string());
        const auto require_gpu = request.value("requireGpu", false);
        ref_request.hwaccel = foreign_request.hwaccel = hwaccel;
        ref_request.gpu_adapter = foreign_request.gpu_adapter = gpu_adapter;
        ref_request.require_gpu = foreign_request.require_gpu = require_gpu;
    } catch (const std::exception &error) {
        return failure("invalid_request", error.what());
    }
    ref_request.keep_aspect = foreign_request.keep_aspect = options.keep_aspect;
    ref_request.with_detail = options.similarity_threshold >= 0;

    auto ref = visual::extract_scene_frames(ref_request);
    if (!ref.error.empty()) return failure("extract_failed", "Failed to extract reference frames: " + ref.error);
    auto foreign = visual::extract_scene_frames(foreign_request);
    if (!foreign.error.empty()) return failure("extract_failed", "Failed to extract foreign frames: " + foreign.error);

    options.ref_duration = ref.duration;
    auto result = visual::find_anchors(ref.frames, foreign.frames, options);

    json stats = {{"refFrames", result.stats.ref_frames},         {"foreignFrames", result.stats.foreign_frames},
                  {"skipped", result.stats.skipped},              {"initialPairs", result.stats.initial_pairs},
                  {"afterSimilarity", result.stats.after_similarity}, {"afterTemporal", result.stats.after_temporal},
                  {"refDuration", ref.duration}};
    stats["firstAnchorOffset"] = result.stats.first_anchor_offset ? json(*result.stats.first_anchor_offset) : json(nullptr);
    if (!result.error.empty()) {
        auto error = failure("no_anchors", result.error);
        error["stats"] = stats;
        return error;
    }
    json anchors = json::array();
    for (const auto &pair : result.pairs) {
        anchors.push_back({{"ref", pair.ref_time},
                           {"foreign", pair.foreign_time},
                           {"origin", "visual"},
                           {"refFrame", frame_name(pair.ref_number)},
                           {"foreignFrame", frame_name(pair.foreign_number)},
                           {"score", pair.score}});
    }

    if (uniform.interval > 0.0) {
        visual::AudioBounds audio;
        try {
            audio = parse_audio_bounds(request);
        } catch (const std::exception &error) {
            return failure("invalid_request", error.what());
        }
        std::vector<std::pair<double, double>> existing;
        for (const auto &pair : result.pairs) existing.emplace_back(pair.ref_time, pair.foreign_time);
        auto sampled = visual::sample_uniform(ref_request.path, foreign_request.path, existing, audio, uniform);
        if (!sampled.error.empty()) return failure("extract_failed", sampled.error);
        stats["uniform"] = uniform_stats_json(sampled.stats);
        for (const auto &pair : sampled.pairs) {
            anchors.push_back({{"ref", pair.ref_time},
                               {"foreign", pair.foreign_time},
                               {"origin", "visual"},
                               {"refFrame", pair.ref_name},
                               {"foreignFrame", pair.foreign_name},
                               {"score", pair.score}});
        }
        std::stable_sort(anchors.begin(), anchors.end(),
                         [](const json &a, const json &b) { return a["ref"].get<double>() < b["ref"].get<double>(); });
    }
    return {{"schemaVersion", 1}, {"ok", true}, {"anchors", std::move(anchors)}, {"stats", std::move(stats)}};
}

json uniform_samples(const char *request_json) {
    json request;
    visual::UniformOptions options;
    visual::AudioBounds audio;
    std::string ref_path;
    std::string foreign_path;
    std::vector<std::pair<double, double>> existing;
    try {
        request = parse_request(request_json);
        ref_path = required_string(request, "ref");
        foreign_path = required_string(request, "foreign");
        options = parse_uniform_options(request);
        if (options.interval <= 0.0) throw std::invalid_argument("Field 'interval' must be > 0");
        audio = parse_audio_bounds(request);
        existing = parse_existing_anchors(request);
    } catch (const std::exception &error) {
        return failure("invalid_request", error.what());
    }
    auto sampled = visual::sample_uniform(ref_path, foreign_path, existing, audio, options);
    if (!sampled.error.empty()) return failure("extract_failed", sampled.error);
    json anchors = json::array();
    for (const auto &pair : sampled.pairs) {
        anchors.push_back({{"ref", pair.ref_time},
                           {"foreign", pair.foreign_time},
                           {"origin", "visual"},
                           {"refFrame", pair.ref_name},
                           {"foreignFrame", pair.foreign_name},
                           {"score", pair.score}});
    }
    return {{"schemaVersion", 1},
            {"ok", true},
            {"anchors", std::move(anchors)},
            {"stats", uniform_stats_json(sampled.stats)}};
}

json grab_one(const char *request_json) {
    json request;
    visual::GrabRequest grab;
    try {
        request = parse_request(request_json);
        grab.path = required_string(request, "path");
        if (!request.contains("time") || !request["time"].is_number()) {
            throw std::invalid_argument("Field 'time' must be a number");
        }
        grab.time = request["time"].get<double>();
        grab.width = request.value("width", 854);
        grab.height = request.value("height", 480);
        grab.hwaccel = request.value("hwaccel", std::string("auto"));
        grab.gpu_adapter = request.value("gpuAdapter", std::string());
        grab.require_gpu = request.value("requireGpu", false);
    } catch (const std::exception &error) {
        return failure("invalid_request", error.what());
    }
    const auto result = visual::grab_frame(grab);
    if (!result.error.empty()) return failure("extract_failed", result.error);
    return {{"schemaVersion", 1},
            {"ok", true},
            {"width", result.gray.width},
            {"height", result.gray.height},
            {"matchCrc32", hex32(crc32(result.gray.pixels))}};
}

json scene_frames(const char *request_json) {
    json request;
    visual::SceneRequest scene;
    try {
        request = parse_request(request_json);
        scene.path = required_string(request, "path");
        scene.threshold = request.value("threshold", 0.25);
        scene.keep_aspect = request.value("keepAspect", false);
        scene.with_detail = request.value("withDetail", false);
        scene.dump_dir = request.value("dumpDir", std::string());
        scene.hwaccel = request.value("hwaccel", std::string("auto"));
        scene.gpu_adapter = request.value("gpuAdapter", std::string());
        scene.require_gpu = request.value("requireGpu", false);
    } catch (const std::exception &error) {
        return failure("invalid_request", error.what());
    }
    const auto result = visual::extract_scene_frames(scene);
    if (!result.error.empty()) return failure("extract_failed", result.error);
    json frames = json::array();
    for (const auto &frame : result.frames) {
        json item = {{"number", frame.number},
                     {"time", frame.time},
                     {"width", frame.match.width},
                     {"height", frame.match.height},
                     {"matchCrc32", hex32(crc32(frame.match.pixels))}};
        if (frame.has_detail) {
            item["hash"] = hex64(frame.hash);
            item["pngSize"] = frame.png_size;
        }
        frames.push_back(std::move(item));
    }
    return {{"schemaVersion", 1},
            {"ok", true},
            {"duration", result.duration},
            {"hwBackend", result.hw_backend},
            {"hwAdapter", result.hw_adapter},
            {"hwReason", result.hw_reason},
            {"memoryBudget", audioswitch::hw::global_prefs().memory_budget},
            {"frames", std::move(frames)}};
}

}  // namespace

extern "C" char *as_find_anchors(const char *request_json) {
    return guarded([&] { return find_anchors(request_json); });
}

extern "C" char *as_scene_frames(const char *request_json) {
    return guarded([&] { return scene_frames(request_json); });
}

extern "C" char *as_uniform_samples(const char *request_json) {
    return guarded([&] { return uniform_samples(request_json); });
}

extern "C" char *as_grab_frame(const char *request_json) {
    return guarded([&] { return grab_one(request_json); });
}

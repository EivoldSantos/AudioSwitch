#include "audioswitch.h"

#include <stdexcept>

#include "audio.hpp"
#include "json_util.hpp"

namespace {
using audioswitch::failure;
using audioswitch::guarded;
using audioswitch::json;
namespace audio = audioswitch::audio;

std::vector<std::pair<double, double>> parse_anchors(const json &request) {
    std::vector<std::pair<double, double>> anchors;
    const auto found = request.find("anchors");
    if (found == request.end()) return anchors;
    if (!found->is_array()) throw std::invalid_argument("Field 'anchors' must be an array");
    for (const auto &item : *found) {
        if (item.is_array() && item.size() >= 2) {
            anchors.emplace_back(item[0].get<double>(), item[1].get<double>());
        } else if (item.is_object()) {
            anchors.emplace_back(item.at("ref").get<double>(), item.at("foreign").get<double>());
        } else {
            throw std::invalid_argument("Anchor must be an object or [ref, foreign]");
        }
    }
    return anchors;
}

json extract_audio(const char *text) {
    if (!text) return failure("invalid_request", "Request is empty");
    json request = json::parse(text);
    audio::ExtractAudioRequest input;
    input.path = request.at("path").get<std::string>();
    input.output = request.value("output", std::string());
    input.stream_index = request.value("streamIndex", -1);
    input.sample_rate = request.value("sampleRate", audio::kDefaultRate);
    input.channels = request.value("channels", audio::kDefaultChannels);
    const auto result = audio::extract_audio(input);
    if (!result.ok) return failure("extract_failed", result.error);
    return {{"schemaVersion", 1},
            {"ok", true},
            {"streamIndex", result.stream_index},
            {"language", result.language},
            {"codec", result.codec},
            {"sampleRate", result.pcm.rate},
            {"channels", result.pcm.channels},
            {"frames", result.pcm.frames()},
            {"duration", result.pcm.rate ? static_cast<double>(result.pcm.frames()) / result.pcm.rate : 0},
            {"output", input.output}};
}

json sync_audio(const char *text) {
    if (!text) return failure("invalid_request", "Request is empty");
    json request = json::parse(text);
    audio::SyncRequest input;
    input.foreign_wav = request.at("foreignWav").get<std::string>();
    input.output = request.value("output", std::string());
    input.anchors = parse_anchors(request);
    input.first_adjust_ms = request.value("firstAdjustMs", 0.0);
    input.last_adjust_ms = request.value("lastAdjustMs", 0.0);
    input.max_iterations = request.value("maxIterations", 3);
    input.target_precision_ms = request.value("targetPrecisionMs", 5.0);
    const auto result = audio::sync_audio(input);
    if (!result.ok) return failure("sync_failed", result.error);
    json segments = json::array();
    for (const auto &seg : result.segments) {
        segments.push_back({{"index", seg.index},
                            {"target", seg.target},
                            {"duration", seg.duration},
                            {"speed", seg.speed},
                            {"iterations", seg.iterations},
                            {"diffMs", seg.diff_ms},
                            {"corrected", seg.corrected}});
    }
    return {{"schemaVersion", 1},
            {"ok", true},
            {"duration", result.duration},
            {"contentDuration", result.content_duration},
            {"expected", result.expected},
            {"delaySeconds", result.delay_seconds},
            {"delayMs", result.delay_ms},
            {"sampleRate", result.sample_rate},
            {"channels", result.channels},
            {"samples", result.samples},
            {"output", input.output},
            {"segments", std::move(segments)}};
}

json extract_subtitles(const char *text) {
    if (!text) return failure("invalid_request", "Request is empty");
    json request = json::parse(text);
    audio::ExtractSubtitlesRequest input;
    input.path = request.at("path").get<std::string>();
    input.output_dir = request.value("outputDir", std::string());
    input.anchors = parse_anchors(request);
    input.remap = request.value("remap", true);
    const auto result = audio::extract_subtitles(input);
    if (!result.ok) return failure("extract_failed", result.error);
    json files = json::array();
    for (const auto &file : result.files) {
        files.push_back({{"path", file.path},
                         {"language", file.language},
                         {"codec", file.codec},
                         {"format", file.format},
                         {"originalIndex", file.original_index},
                         {"passthrough", file.passthrough},
                         {"kept", file.kept},
                         {"dropped", file.dropped}});
    }
    json dropped = json::array();
    for (const auto &item : result.dropped) {
        dropped.push_back({{"index", item.index},
                           {"start", item.start},
                           {"end", item.end},
                           {"reason", item.reason},
                           {"preview", item.preview}});
    }
    return {{"schemaVersion", 1}, {"ok", true}, {"files", std::move(files)}, {"dropped", std::move(dropped)}};
}

}  // namespace

extern "C" char *as_extract_audio(const char *request_json) {
    return guarded([&] { return extract_audio(request_json); });
}

extern "C" char *as_sync_audio(const char *request_json) {
    return guarded([&] { return sync_audio(request_json); });
}

extern "C" char *as_extract_subtitles(const char *request_json) {
    return guarded([&] { return extract_subtitles(request_json); });
}

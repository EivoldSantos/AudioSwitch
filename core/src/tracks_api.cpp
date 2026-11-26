#include "audioswitch.h"

#include <stdexcept>

#include "json_util.hpp"
#include "subtitles.hpp"
#include "tracks.hpp"
#include "wav.hpp"

namespace {
using audioswitch::failure;
using audioswitch::guarded;
using audioswitch::json;
namespace sub = audioswitch::subtitles;
namespace tr = audioswitch::tracks;
namespace wav = audioswitch::audio;

std::vector<std::pair<double, double>> parse_anchors(const json &request) {
    std::vector<std::pair<double, double>> anchors;
    const auto found = request.find("anchors");
    if (found == request.end()) return anchors;
    if (!found->is_array()) throw std::invalid_argument("Field 'anchors' must be an array");
    for (const auto &item : *found) {
        if (item.is_array() && item.size() >= 2) {
            anchors.emplace_back(item[0].get<double>(), item[1].get<double>());
            continue;
        }
        if (!item.is_object()) throw std::invalid_argument("Anchor must be an object or [ref, foreign]");
        anchors.emplace_back(item.at("ref").get<double>(), item.at("foreign").get<double>());
    }
    return anchors;
}

json dropped_json(const std::vector<sub::Dropped> &dropped) {
    json out = json::array();
    for (const auto &item : dropped) {
        out.push_back({{"index", item.index},
                       {"start", item.start},
                       {"end", item.end},
                       {"reason", item.reason},
                       {"preview", item.preview}});
    }
    return out;
}

json remap_subtitles(const char *text) {
    if (!text) return failure("invalid_request", "Request is empty");
    json request = json::parse(text);
    if (!request.is_object()) throw std::invalid_argument("Request must be a JSON object");
    const auto anchors = parse_anchors(request);
    sub::Kind kind = sub::Kind::Srt;
    if (request.contains("format") && request["format"].is_string()) {
        const auto format = request["format"].get<std::string>();
        if (format == "ass" || format == "ssa") kind = sub::Kind::Ass;
        else if (format == "bitmap" || format == "pgs" || format == "vobsub") kind = sub::Kind::Bitmap;
        else kind = sub::Kind::Srt;
    }
    std::string content;
    if (request.contains("text") && request["text"].is_string()) {
        content = request["text"].get<std::string>();
    } else if (request.contains("path") && request["path"].is_string()) {
        const auto path = request["path"].get<std::string>();
        const auto codec = request.value("codec", std::string());
        kind = sub::detect_kind(path, codec);
        std::string error;
        content = sub::read_text_file(path, error);
        if (!error.empty()) return failure("read_failed", error);
    } else {
        return failure("invalid_request", "Field 'path' or 'text' is required");
    }
    auto result = sub::remap_text(content, kind, anchors);
    if (!result.ok) return failure(result.error_code.c_str(), result.error_message);
    if (request.contains("output") && request["output"].is_string()) {
        const auto output = request["output"].get<std::string>();
        if (!output.empty()) {
            std::string error;
            if (!sub::write_text_file(output, result.output, error)) return failure("write_failed", error);
        }
    }
    return {{"schemaVersion", 1},
            {"ok", true},
            {"format", sub::kind_name(result.kind)},
            {"passthrough", result.passthrough},
            {"kept", result.cues.size()},
            {"dropped", dropped_json(result.dropped)},
            {"text", result.output}};
}

json audio_bounds(const char *text) {
    if (!text) return failure("invalid_request", "Request is empty");
    json request = json::parse(text);
    if (!request.is_object() || !request.contains("path") || !request["path"].is_string()) {
        return failure("invalid_request", "Field 'path' is required");
    }
    const double threshold = request.value("thresholdDb", -40.0);
    const auto result = wav::audio_bounds_file(request["path"].get<std::string>(), threshold);
    if (!result.ok) return failure("bounds_failed", result.error);
    return {{"schemaVersion", 1},
            {"ok", true},
            {"found", result.found},
            {"start", result.start},
            {"end", result.end},
            {"startSample", result.start_sample},
            {"endSample", result.end_sample},
            {"sampleRate", result.rate},
            {"channels", result.channels}};
}

tr::Stream parse_stream(const json &item) {
    tr::Stream stream;
    stream.index = item.value("index", -1);
    stream.type = item.value("type", item.value("codec_type", std::string()));
    stream.codec = item.value("codec", item.value("codec_name", std::string()));
    if (item.contains("language") && !item["language"].is_null()) {
        stream.language = item["language"].is_string() ? item["language"].get<std::string>() : "";
    } else if (item.contains("tags") && item["tags"].is_object() && item["tags"].contains("language")) {
        stream.language = item["tags"]["language"].get<std::string>();
    }
    if (item.contains("title") && item["title"].is_string()) stream.title = item["title"].get<std::string>();
    return stream;
}

json select_tracks(const char *text) {
    if (!text) return failure("invalid_request", "Request is empty");
    json request = json::parse(text);
    if (!request.is_object()) throw std::invalid_argument("Request must be a JSON object");
    tr::SelectRequest input;
    if (request.contains("streams") && request["streams"].is_array()) {
        for (const auto &item : request["streams"]) input.streams.push_back(parse_stream(item));
    }
    input.foreign_tracks = request.value("foreignTracks", std::string());
    input.ref_lang = request.value("refLang", std::string());
    input.foreign_lang = request.value("foreignLang", std::string());
    if (request.contains("primaryIndex") && request["primaryIndex"].is_number_integer()) {
        input.primary_index = request["primaryIndex"].get<int>();
    }
    if (request.contains("refStreamIndex") && request["refStreamIndex"].is_number_integer()) {
        input.ref_stream_index = request["refStreamIndex"].get<int>();
    }
    if (request.contains("foreignStreamIndex") && request["foreignStreamIndex"].is_number_integer()) {
        input.foreign_stream_index = request["foreignStreamIndex"].get<int>();
    }
    const auto result = tr::select_tracks(input);
    if (!result.ok) return failure(result.error_code.c_str(), result.error_message);
    json tracks = json::array();
    for (const auto &track : result.tracks) {
        json item = {{"streamIndex", track.stream_index}};
        if (track.language.empty()) item["language"] = nullptr;
        else item["language"] = track.language;
        tracks.push_back(std::move(item));
    }
    json out = {{"schemaVersion", 1},
                {"ok", true},
                {"tracks", std::move(tracks)},
                {"warnings", result.warnings},
                {"refFallback", result.ref_fallback},
                {"foreignFallback", result.foreign_fallback}};
    if (result.ref_index) out["refIndex"] = *result.ref_index;
    else out["refIndex"] = nullptr;
    if (result.foreign_index) out["foreignIndex"] = *result.foreign_index;
    else out["foreignIndex"] = nullptr;
    return out;
}

}  // namespace

extern "C" char *as_remap_subtitles(const char *request_json) {
    return guarded([&] { return remap_subtitles(request_json); });
}

extern "C" char *as_audio_bounds(const char *request_json) {
    return guarded([&] { return audio_bounds(request_json); });
}

extern "C" char *as_select_tracks(const char *request_json) {
    return guarded([&] { return select_tracks(request_json); });
}

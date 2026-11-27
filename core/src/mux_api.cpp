#include "audioswitch.h"

#include <stdexcept>

#include "json_util.hpp"
#include "mux.hpp"

namespace {
using audioswitch::failure;
using audioswitch::guarded;
using audioswitch::json;
namespace mux = audioswitch::mux;

std::vector<mux::AddedTrack> parse_tracks(const json &request, const char *field) {
    std::vector<mux::AddedTrack> tracks;
    const auto found = request.find(field);
    if (found == request.end()) return tracks;
    if (!found->is_array()) throw std::invalid_argument(std::string("Field '") + field + "' must be an array");
    for (const auto &item : *found) {
        mux::AddedTrack track;
        track.path = item.at("path").get<std::string>();
        track.language = item.value("language", std::string("und"));
        tracks.push_back(std::move(track));
    }
    return tracks;
}

json mux_result(const mux::MuxResult &result) {
    if (!result.ok) {
        json body = failure(result.error_code.empty() ? "mux_failed" : result.error_code.c_str(), result.error);
        body["preservation"] = result.preservation;
        body["route"] = result.route;
        if (!result.inventory.is_null()) body["inventory"] = result.inventory;
        return body;
    }
    return {{"schemaVersion", 1},
            {"ok", true},
            {"route", result.route},
            {"output", result.output},
            {"preservation", result.preservation},
            {"inventory", result.inventory}};
}

json run_mux(const char *text) {
    if (!text) return failure("invalid_request", "Request is empty");
    json request = json::parse(text);
    mux::MuxRequest input;
    input.reference = request.at("reference").get<std::string>();
    input.output = request.at("output").get<std::string>();
    input.audio = parse_tracks(request, "audio");
    input.subtitles = parse_tracks(request, "subtitles");
    input.codec = request.value("codec", std::string("aac"));
    input.bitrate = request.value("bitrate", std::string("192k"));
    input.overwrite = request.value("overwrite", false);
    input.clean_track_names = request.value("cleanTrackNames", false);
    input.verify_reentrancy = request.value("verifyReentrancy", false);
    input.upmix_codec = request.value("upmixCodec", std::string("eac3"));
    input.upmix_bitrate = request.value("upmixBitrate", 640);
    input.upmix_work_dir = request.value("upmixWorkDir", std::string());
    if (request.contains("upmix") && request["upmix"].is_array()) {
        for (const auto &item : request["upmix"]) {
            mux::UpmixTrack track;
            track.source.path = item.at("path").get<std::string>();
            track.source.language = item.value("language", std::string("und"));
            track.source.title = item.value("title", std::string());
            track.stream_index = item.value("streamIndex", -1);
            input.upmix.push_back(std::move(track));
        }
    }
    if (input.upmix_work_dir.empty() && !input.upmix.empty()) {
        const auto slash = input.output.find_last_of("\\/");
        input.upmix_work_dir = slash == std::string::npos ? std::string(".") : input.output.substr(0, slash);
    }
    return mux_result(mux::mux(input));
}

json run_publish(const char *text) {
    if (!text) return failure("invalid_request", "Request is empty");
    json request = json::parse(text);
    mux::PublishRequest input;
    input.staging = request.at("staging").get<std::string>();
    input.destination = request.at("destination").get<std::string>();
    input.overwrite = request.value("overwrite", false);
    const auto result = mux::publish(input);
    if (!result.ok) {
        return failure(result.error_code.empty() ? "publish_failed" : result.error_code.c_str(), result.error);
    }
    return {{"schemaVersion", 1}, {"ok", true}, {"destination", result.destination}};
}

json run_extract_synced(const char *text) {
    if (!text) return failure("invalid_request", "Request is empty");
    json request = json::parse(text);
    mux::ExtractSyncedRequest input;
    input.output_video = request.at("output").get<std::string>();
    input.reference = request.at("reference").get<std::string>();
    input.audio_count = request.value("audioCount", 0);
    input.subtitle_count = request.value("subtitleCount", 0);
    const auto result = mux::extract_synced(input);
    if (!result.ok) {
        return failure(result.error_code.empty() ? "extract_failed" : result.error_code.c_str(), result.error);
    }
    json files = json::array();
    for (const auto &file : result.files) {
        files.push_back({{"path", file.path},
                         {"language", file.language},
                         {"type", file.type},
                         {"codec", file.codec},
                         {"index", file.index}});
    }
    return {{"schemaVersion", 1}, {"ok", true}, {"files", std::move(files)}};
}

}  // namespace

extern "C" char *as_mux(const char *request_json) {
    return guarded([&] { return run_mux(request_json); });
}

extern "C" char *as_publish(const char *request_json) {
    return guarded([&] { return run_publish(request_json); });
}

extern "C" char *as_extract_synced(const char *request_json) {
    return guarded([&] { return run_extract_synced(request_json); });
}

extern "C" char *as_preview(const char *request_json) {
    return guarded([&] {
        if (!request_json) return failure("invalid_request", "Request is empty");
        json request = json::parse(request_json);
        mux::PreviewRequest body;
        body.path = request.at("path").get<std::string>();
        body.output = request.at("output").get<std::string>();
        if (request.contains("audio") && request["audio"].is_string()) body.audio = request["audio"].get<std::string>();
        if (request.contains("audioStream") && request["audioStream"].is_number()) {
            body.audio_stream = request["audioStream"].get<int>();
        }
        if (request.contains("subtitle") && request["subtitle"].is_string()) {
            body.subtitle = request["subtitle"].get<std::string>();
        }
        if (request.contains("speechStart") && request["speechStart"].is_number()) {
            body.speech_start = request["speechStart"].get<double>();
        }
        if (request.contains("speechEnd") && request["speechEnd"].is_number()) {
            body.speech_end = request["speechEnd"].get<double>();
        }
        if (request.contains("dbThreshold") && request["dbThreshold"].is_number()) {
            body.db_threshold = request["dbThreshold"].get<double>();
        }
        body.map_audio = request.value("mapAudio", false);
        if (request.contains("anchors") && request["anchors"].is_array()) body.anchors = request["anchors"];
        if (request.contains("jobId") && request["jobId"].is_string()) body.job_id = request["jobId"].get<std::string>();
        if (request.contains("batchId") && request["batchId"].is_string()) {
            body.batch_id = request["batchId"].get<std::string>();
        }
        auto result = mux::preview(body);
        if (!result.ok) {
            return failure(result.error_code.empty() ? "preview_failed" : result.error_code.c_str(), result.error);
        }
        json clips = json::array();
        for (const auto &clip : result.clips) {
            clips.push_back({{"start", clip.start}, {"duration", clip.duration}});
        }
        return json{{"schemaVersion", 1},
                    {"ok", true},
                    {"output", result.output},
                    {"duration", result.duration},
                    {"audioStream", result.audio_stream},
                    {"audioCodec", result.audio_codec},
                    {"audioLanguage", result.audio_language},
                    {"clips", std::move(clips)}};
    });
}

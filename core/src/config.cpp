#include "config.hpp"

namespace audioswitch {
namespace {

std::string str(const json &value, const char *key, const std::string &fallback = {}) {
    if (!value.contains(key) || value[key].is_null()) return fallback;
    if (value[key].is_string()) return value[key].get<std::string>();
    if (value[key].is_number_integer()) return std::to_string(value[key].get<int>());
    return fallback;
}

bool flag(const json &value, const char *key, bool fallback) {
    if (!value.contains(key) || value[key].is_null()) return fallback;
    if (value[key].is_boolean()) return value[key].get<bool>();
    return fallback;
}

double num(const json &value, const char *key, double fallback) {
    if (!value.contains(key) || value[key].is_null()) return fallback;
    if (value[key].is_number()) return value[key].get<double>();
    if (value[key].is_string()) {
        try {
            return std::stod(value[key].get<std::string>());
        } catch (...) {
            return fallback;
        }
    }
    return fallback;
}

int integer(const json &value, const char *key, int fallback) {
    if (!value.contains(key) || value[key].is_null()) return fallback;
    if (value[key].is_number_integer()) return value[key].get<int>();
    if (value[key].is_number()) return static_cast<int>(value[key].get<double>());
    if (value[key].is_string()) {
        try {
            return std::stoi(value[key].get<std::string>());
        } catch (...) {
            return fallback;
        }
    }
    return fallback;
}

}  // namespace

JobConfig default_job_config() { return {}; }

JobConfig job_config_from_json(const json &value) {
    JobConfig config;
    if (!value.is_object()) return config;
    config.schema_version = integer(value, "schemaVersion", 1);
    config.kind = str(value, "kind", "single");
    config.ref = str(value, "ref");
    config.foreign = str(value, "foreign");
    config.output = str(value, "output");
    config.subtitle = str(value, "subtitle");
    config.ref_dir = str(value, "refDir");
    config.foreign_dir = str(value, "foreignDir");
    config.output_dir = str(value, "outputDir");
    config.overwrite = flag(value, "overwrite", false);
    config.ref_lang = str(value, "refLang", "eng");
    config.foreign_lang = str(value, "foreignLang");
    config.ref_stream_idx = str(value, "refStreamIdx");
    config.foreign_stream_idx = str(value, "foreignStreamIdx");
    config.foreign_tracks = str(value, "foreignTracks", "primary");
    if (value.contains("diagnosticTracks") && value["diagnosticTracks"].is_array()) {
        for (const auto &item : value["diagnosticTracks"]) {
            if (!item.is_object()) continue;
            JobConfig::TrackPick pick;
            pick.role = str(item, "role");
            pick.index = integer(item, "index", -1);
            if ((pick.role == "ref" || pick.role == "foreign") && pick.index >= 0) {
                config.diagnostic_tracks.push_back(std::move(pick));
            }
        }
    }
    if (value.contains("outputTracks") && value["outputTracks"].is_array()) {
        for (const auto &item : value["outputTracks"]) {
            if (!item.is_object()) continue;
            JobConfig::TrackPick pick;
            pick.role = str(item, "role");
            pick.index = integer(item, "index", -1);
            if ((pick.role == "ref" || pick.role == "foreign") && pick.index >= 0) {
                config.output_tracks.push_back(std::move(pick));
            }
        }
    }
    if (value.contains("trackMeta") && value["trackMeta"].is_array()) {
        for (const auto &item : value["trackMeta"]) {
            if (!item.is_object()) continue;
            JobConfig::TrackMeta meta;
            meta.role = str(item, "role");
            meta.index = integer(item, "index", -1);
            if ((meta.role != "ref" && meta.role != "foreign") || meta.index < 0) continue;
            if (item.contains("language") && !item["language"].is_null()) {
                meta.has_language = true;
                meta.language = str(item, "language");
            }
            if (item.contains("title") && !item["title"].is_null()) {
                meta.has_title = true;
                meta.title = str(item, "title");
            }
            config.track_meta.push_back(std::move(meta));
        }
    }
    config.upmix_enabled = flag(value, "upmixEnabled", false);
    config.upmix_keep_stereo = flag(value, "upmixKeepStereo", true);
    config.upmix_codec = str(value, "upmixCodec", "eac3");
    config.upmix_bitrate = integer(value, "upmixBitrate", 640);
    if (value.contains("upmixTracks") && value["upmixTracks"].is_array()) {
        for (const auto &item : value["upmixTracks"]) {
            if (!item.is_object()) continue;
            JobConfig::TrackPick pick{str(item, "role"), integer(item, "index", -1)};
            if ((pick.role == "ref" || pick.role == "foreign") && pick.index >= 0) {
                config.upmix_tracks.push_back(std::move(pick));
            }
        }
    }
    config.skip_diagnostic = flag(value, "skipDiagnostic", false);
    config.auto_detect = flag(value, "autoDetect", true);
    config.output_audio = str(value, "outputAudio");
    config.output_csv = str(value, "outputCsv");
    config.qc_dir = str(value, "qcDir");
    config.no_subtitles = flag(value, "noSubtitles", false);
    config.scene_threshold = num(value, "sceneThreshold", 0.25);
    config.match_threshold = num(value, "matchThreshold", 0.7);
    config.similarity_threshold = integer(value, "similarityThreshold", 4);
    config.force_sync_points = str(value, "forceSyncPoints");
    config.force_sync_only = flag(value, "forceSyncOnly", false);
    config.precise = flag(value, "precise", false);
    config.keep_aspect = flag(value, "keepAspect", false);
    config.uniform_interval = num(value, "uniformInterval", 0);
    config.uniform_ref_aspect = str(value, "uniformRefAspect");
    config.uniform_foreign_aspect = str(value, "uniformForeignAspect");
    config.uniform_crop_center = num(value, "uniformCropCenter", 0.7);
    config.uniform_match_threshold = num(value, "uniformMatchThreshold", 0.7);
    config.uniform_min_variance = num(value, "uniformMinVariance", 150);
    config.uniform_min_blur = num(value, "uniformMinBlur", 40);
    config.uniform_min_edges = num(value, "uniformMinEdges", 300);
    config.db_threshold = num(value, "dbThreshold", -40);
    config.min_segment_duration = num(value, "minSegmentDuration", 5);
    config.first_segment_adjust = num(value, "firstSegmentAdjust", 0);
    config.last_segment_adjust = num(value, "lastSegmentAdjust", 0);
    config.mux_codec = str(value, "muxCodec", "aac");
    config.mux_bitrate = str(value, "muxBitrate", "192k");
    config.clean_track_names = flag(value, "cleanTrackNames", false);
    config.extract_audio = flag(value, "extractAudio", false);
    config.extract_subtitles = flag(value, "extractSubtitles", false);
    config.delete_after_extract = flag(value, "deleteAfterExtract", false);
    config.use_cache = flag(value, "useCache", true);
    config.low_memory = flag(value, "lowMemory", false);
    config.max_workers = integer(value, "maxWorkers", 0);
    config.review_before_render = flag(value, "reviewBeforeRender", false);
    config.db_path = str(value, "dbPath");
    config.work_dir = str(value, "workDir");
    config.job_id = str(value, "jobId");
    config.batch_id = str(value, "batchId");
    config.display_id = str(value, "displayId");
    config.pause_after = str(value, "pauseAfter");
    config.hwaccel = str(value, "hwaccel", "inherit");
    config.gpu_adapter = str(value, "gpuAdapter");
    config.require_gpu = flag(value, "requireGpu", false);
    config.fast_analysis = flag(value, "fastAnalysis", false);
    config.gpu_compare = flag(value, "gpuCompare", false);
    return config;
}

json picks_json(const std::vector<JobConfig::TrackPick> &picks) {
    json out = json::array();
    for (const auto &pick : picks) {
        out.push_back({{"role", pick.role}, {"index", pick.index}});
    }
    return out;
}

json meta_json(const std::vector<JobConfig::TrackMeta> &items) {
    json out = json::array();
    for (const auto &item : items) {
        json row = {{"role", item.role}, {"index", item.index}};
        if (item.has_language) row["language"] = item.language;
        if (item.has_title) row["title"] = item.title;
        out.push_back(std::move(row));
    }
    return out;
}

json job_config_to_json(const JobConfig &config) {
    return {{"schemaVersion", config.schema_version},
            {"kind", config.kind},
            {"ref", config.ref},
            {"foreign", config.foreign},
            {"output", config.output},
            {"subtitle", config.subtitle},
            {"refDir", config.ref_dir},
            {"foreignDir", config.foreign_dir},
            {"outputDir", config.output_dir},
            {"overwrite", config.overwrite},
            {"refLang", config.ref_lang},
            {"foreignLang", config.foreign_lang},
            {"refStreamIdx", config.ref_stream_idx},
            {"foreignStreamIdx", config.foreign_stream_idx},
            {"foreignTracks", config.foreign_tracks},
            {"diagnosticTracks", picks_json(config.diagnostic_tracks)},
            {"outputTracks", picks_json(config.output_tracks)},
            {"trackMeta", meta_json(config.track_meta)},
            {"upmixEnabled", config.upmix_enabled},
            {"upmixKeepStereo", config.upmix_keep_stereo},
            {"upmixCodec", config.upmix_codec},
            {"upmixBitrate", config.upmix_bitrate},
            {"upmixTracks", picks_json(config.upmix_tracks)},
            {"skipDiagnostic", config.skip_diagnostic},
            {"autoDetect", config.auto_detect},
            {"outputAudio", config.output_audio},
            {"outputCsv", config.output_csv},
            {"qcDir", config.qc_dir},
            {"noSubtitles", config.no_subtitles},
            {"sceneThreshold", config.scene_threshold},
            {"matchThreshold", config.match_threshold},
            {"similarityThreshold", config.similarity_threshold},
            {"forceSyncPoints", config.force_sync_points},
            {"forceSyncOnly", config.force_sync_only},
            {"precise", config.precise},
            {"keepAspect", config.keep_aspect},
            {"uniformInterval", config.uniform_interval},
            {"uniformRefAspect", config.uniform_ref_aspect},
            {"uniformForeignAspect", config.uniform_foreign_aspect},
            {"uniformCropCenter", config.uniform_crop_center},
            {"uniformMatchThreshold", config.uniform_match_threshold},
            {"uniformMinVariance", config.uniform_min_variance},
            {"uniformMinBlur", config.uniform_min_blur},
            {"uniformMinEdges", config.uniform_min_edges},
            {"dbThreshold", config.db_threshold},
            {"minSegmentDuration", config.min_segment_duration},
            {"firstSegmentAdjust", config.first_segment_adjust},
            {"lastSegmentAdjust", config.last_segment_adjust},
            {"muxCodec", config.mux_codec},
            {"muxBitrate", config.mux_bitrate},
            {"cleanTrackNames", config.clean_track_names},
            {"extractAudio", config.extract_audio},
            {"extractSubtitles", config.extract_subtitles},
            {"deleteAfterExtract", config.delete_after_extract},
            {"useCache", config.use_cache},
            {"lowMemory", config.low_memory},
            {"maxWorkers", config.max_workers},
            {"reviewBeforeRender", config.review_before_render},
            {"dbPath", config.db_path},
            {"workDir", config.work_dir},
            {"jobId", config.job_id},
            {"batchId", config.batch_id},
            {"displayId", config.display_id},
            {"pauseAfter", config.pause_after},
            {"hwaccel", config.hwaccel},
            {"gpuAdapter", config.gpu_adapter},
            {"requireGpu", config.require_gpu},
            {"fastAnalysis", config.fast_analysis},
            {"gpuCompare", config.gpu_compare}};
}

}  // namespace audioswitch

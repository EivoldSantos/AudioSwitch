#pragma once

#include "json_util.hpp"

#include <string>
#include <vector>

namespace audioswitch {

struct JobConfig {
    int schema_version = 1;
    std::string kind = "single";
    std::string ref;
    std::string foreign;
    std::string output;
    std::string subtitle;
    std::string ref_dir;
    std::string foreign_dir;
    std::string output_dir;
    bool overwrite = false;
    std::string ref_lang = "eng";
    std::string foreign_lang;
    std::string ref_stream_idx;
    std::string foreign_stream_idx;
    std::string foreign_tracks = "primary";
    struct TrackPick {
        std::string role;
        int index = -1;
    };
    struct TrackMeta {
        std::string role;
        int index = -1;
        std::string language;
        std::string title;
        bool has_language = false;
        bool has_title = false;
    };
    std::vector<TrackPick> diagnostic_tracks;
    std::vector<TrackPick> output_tracks;
    std::vector<TrackMeta> track_meta;
    bool skip_diagnostic = false;
    bool auto_detect = true;
    std::string output_audio;
    std::string output_csv;
    std::string qc_dir;
    bool no_subtitles = false;
    double scene_threshold = 0.25;
    double match_threshold = 0.7;
    int similarity_threshold = 4;
    std::string force_sync_points;
    bool force_sync_only = false;
    bool precise = false;
    bool keep_aspect = false;
    double uniform_interval = 0;
    std::string uniform_ref_aspect;
    std::string uniform_foreign_aspect;
    double uniform_crop_center = 0.7;
    double uniform_match_threshold = 0.7;
    double uniform_min_variance = 150;
    double uniform_min_blur = 40;
    double uniform_min_edges = 300;
    double db_threshold = -40;
    double min_segment_duration = 5;
    double first_segment_adjust = 0;
    double last_segment_adjust = 0;
    bool upmix_enabled = false;
    bool upmix_keep_stereo = true;
    std::string upmix_codec = "eac3";
    int upmix_bitrate = 640;
    std::vector<TrackPick> upmix_tracks;
    std::string mux_codec = "aac";
    std::string mux_bitrate = "192k";
    bool clean_track_names = false;
    bool extract_audio = false;
    bool extract_subtitles = false;
    bool delete_after_extract = false;
    bool use_cache = true;
    bool low_memory = false;
    int max_workers = 0;
    bool review_before_render = false;
    std::string db_path;
    std::string work_dir;
    std::string job_id;
    std::string batch_id;
    std::string display_id;
    std::string pause_after;
    std::string hwaccel = "inherit";
    std::string gpu_adapter;
    bool require_gpu = false;
    bool fast_analysis = false;
    bool gpu_compare = false;
};

JobConfig default_job_config();
JobConfig job_config_from_json(const json &value);
json job_config_to_json(const JobConfig &config);

}  // namespace audioswitch

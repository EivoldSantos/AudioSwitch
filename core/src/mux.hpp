#pragma once

// Mux in-process via libavformat, inventario, extracao pos-mux e commit atomico.
// MKV/MKA/MKS e outros contêineres usam a mesma rota; perda de preservacao e
// relatada antes de publicar. A secao Matroska fica serializada (mutex).

#include "commit.hpp"

#include <nlohmann/json.hpp>

#include <functional>
#include <string>
#include <vector>

namespace audioswitch::mux {

using json = nlohmann::json;

struct AddedTrack {
    std::string path;
    std::string language;
    std::string title;
    double start_seconds = 0;
};

struct TrackStamp {
    int index = -1;
    std::string language;
    std::string title;
    bool stamp_language = false;
    bool stamp_title = false;
};

struct UpmixTrack {
    AddedTrack source;
    int stream_index = -1;  // -1 selects the synced WAV's only audio stream.
};

struct MuxRequest {
    std::string reference;
    std::string output;
    std::vector<AddedTrack> audio;
    std::vector<AddedTrack> subtitles;
    std::string codec = "aac";
    std::string bitrate = "192k";
    bool overwrite = false;
    bool clean_track_names = false;
    bool filter_reference_audio = false;
    std::vector<int> keep_reference_audio;
    std::vector<TrackStamp> reference_stamps;
    std::vector<UpmixTrack> upmix;
    std::string upmix_codec = "eac3";
    int upmix_bitrate = 640;
    std::string upmix_work_dir;
    bool verify_reentrancy = false;
    std::function<bool()> cancel;
    std::function<void(const char *, double)> progress;
};

struct ExtractSyncedRequest {
    std::string output_video;
    std::string reference;
    int audio_count = 0;
    int subtitle_count = 0;
    int retained_reference_audio_count = -1;
    std::function<void(double)> progress;
};

struct ExtractedFile {
    std::string path;
    std::string language;
    std::string type;
    std::string codec;
    int index = -1;
};

struct ExtractSyncedResult {
    bool ok = false;
    std::string error;
    std::string error_code;
    std::vector<ExtractedFile> files;
};

struct MuxResult {
    bool ok = false;
    std::string error;
    std::string error_code;
    std::string route = "libavformat";
    std::string output;
    std::vector<std::string> preservation;
    json inventory = json::object();
};

MuxResult mux(const MuxRequest &request);
ExtractSyncedResult extract_synced(const ExtractSyncedRequest &request);
json inspect_media(const std::string &path);

struct PreviewClip {
    double start = 0;
    double duration = 10;
};

struct PreviewRequest {
    std::string path;
    std::string output;
    std::string audio;
    int audio_stream = -1;
    std::string subtitle;
    double speech_start = 0;
    double speech_end = 0;
    double db_threshold = -40;
    bool map_audio = false;
    json anchors = json::array();
    std::string job_id;
    std::string batch_id;
};

struct PreviewResult {
    bool ok = false;
    std::string error;
    std::string error_code;
    std::string output;
    double duration = 0;
    int audio_stream = -1;
    std::string audio_codec;
    std::string audio_language;
    std::vector<PreviewClip> clips;
};

PreviewResult preview(const std::string &source, const std::string &output);
PreviewResult preview(const PreviewRequest &request);

}  // namespace audioswitch::mux

#pragma once

// Selecao de faixas de audio. Porta find_audio_stream_index_by_lang,
// parse_foreign_tracks_arg e validate_language_code do AVSync.py v18.1.

#include <optional>
#include <string>
#include <vector>

namespace audioswitch::tracks {

struct Stream {
    int index = -1;
    std::string type;     // "audio", "video", "subtitle", "attachment"
    std::string codec;
    std::string language;  // vazio ou "und" = sem idioma
    std::string title;
};

struct Selected {
    int stream_index = -1;
    std::string language;  // vazio quando o legado guarda None
    std::string title;
};

struct SelectRequest {
    std::vector<Stream> streams;
    std::string foreign_tracks;  // vazio = so a primaria; "all" / "primary" / "1,2"
    std::optional<int> primary_index;
    std::string ref_lang;
    std::string foreign_lang;
    std::optional<int> ref_stream_index;
    std::optional<int> foreign_stream_index;
};

struct SelectResult {
    bool ok = false;
    std::string error_code;
    std::string error_message;
    std::optional<int> ref_index;
    std::optional<int> foreign_index;
    bool ref_fallback = false;
    bool foreign_fallback = false;
    std::vector<Selected> tracks;
    std::vector<std::string> warnings;
};

bool valid_language(const std::string &code);
std::optional<int> find_audio_by_lang(const std::vector<Stream> &streams, const std::string &lang,
                                      bool *fallback);
SelectResult select_tracks(const SelectRequest &request);

struct Pick {
    std::string role;
    int index = -1;
};

struct PlanRequest {
    std::vector<Stream> ref_streams;
    std::vector<Stream> foreign_streams;
    std::vector<Pick> diagnostic;
    std::vector<Pick> output;
    bool skip_diagnostic = false;
    std::string output_path;
    std::string mux_codec = "aac";
};

struct PlanWarning {
    std::string role;
    int index = -1;
    std::string code;
    std::string message;
};

struct PlanResult {
    bool ok = false;
    std::string error_code;
    std::string error_message;
    std::vector<PlanWarning> warnings;
    int ref_index = -1;
    int matching_foreign_index = -1;
    std::vector<Selected> sync_tracks;
    std::vector<int> mux_foreign_indices;
    std::vector<int> keep_reference_audio;
    bool filter_reference_audio = false;
};

bool audio_codec_fits_container(const std::string &codec, const std::string &output_path, bool copied);
PlanResult plan_tracks(const PlanRequest &request);

}  // namespace audioswitch::tracks

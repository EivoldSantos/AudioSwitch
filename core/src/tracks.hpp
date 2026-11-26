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

}  // namespace audioswitch::tracks

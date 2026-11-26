#include "tracks.hpp"

#include <algorithm>
#include <cctype>
#include <sstream>

namespace audioswitch::tracks {
namespace {

std::string to_lower(std::string text) {
    for (char &c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

bool is_audio(const Stream &stream) { return stream.type == "audio"; }

std::string language_or_und(const Stream &stream) {
    return stream.language.empty() ? std::string("und") : stream.language;
}

std::optional<std::string> stored_language(const Stream &stream) {
    const auto lang = language_or_und(stream);
    if (to_lower(lang) == "und") return std::nullopt;
    return lang;
}

std::vector<Stream> audio_streams(const std::vector<Stream> &streams) {
    std::vector<Stream> out;
    for (const auto &stream : streams) {
        if (is_audio(stream)) out.push_back(stream);
    }
    return out;
}

}  // namespace

bool valid_language(const std::string &code) {
    if (code.empty()) return false;
    auto text = code;
    size_t a = 0, b = text.size();
    while (a < b && std::isspace(static_cast<unsigned char>(text[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(text[b - 1]))) --b;
    text = to_lower(text.substr(a, b - a));
    if (text.size() != 3) return false;
    for (char c : text) {
        if (!std::isalpha(static_cast<unsigned char>(c))) return false;
    }
    return true;
}

std::optional<int> find_audio_by_lang(const std::vector<Stream> &streams, const std::string &lang,
                                      bool *fallback) {
    if (fallback) *fallback = false;
    if (streams.empty()) return std::nullopt;
    const auto wanted = to_lower(lang);
    for (const auto &stream : streams) {
        if (!is_audio(stream)) continue;
        if (to_lower(language_or_und(stream)) == wanted) return stream.index;
    }
    if (fallback) *fallback = true;
    for (const auto &stream : streams) {
        if (is_audio(stream)) return stream.index;
    }
    return std::nullopt;
}

SelectResult select_tracks(const SelectRequest &request) {
    SelectResult result;
    const auto audios = audio_streams(request.streams);
    if (audios.empty()) {
        result.error_code = "no_audio";
        result.error_message = "No audio streams found";
        return result;
    }

    bool ref_fallback = false;
    if (request.ref_stream_index) {
        result.ref_index = *request.ref_stream_index;
    } else if (!request.ref_lang.empty()) {
        result.ref_index = find_audio_by_lang(request.streams, request.ref_lang, &ref_fallback);
        result.ref_fallback = ref_fallback;
        if (ref_fallback && result.ref_index) {
            result.warnings.push_back("Language tag '" + request.ref_lang +
                                      "' not found. Looking for first available audio stream.");
        }
    } else {
        result.ref_index = audios.front().index;
    }

    bool foreign_fallback = false;
    if (request.foreign_stream_index) {
        result.foreign_index = *request.foreign_stream_index;
    } else if (!request.foreign_lang.empty()) {
        result.foreign_index = find_audio_by_lang(request.streams, request.foreign_lang, &foreign_fallback);
        result.foreign_fallback = foreign_fallback;
        if (foreign_fallback && result.foreign_index) {
            result.warnings.push_back("Language tag '" + request.foreign_lang +
                                      "' not found. Looking for first available audio stream.");
        }
    } else {
        result.foreign_index = audios.front().index;
    }

    const int primary = request.primary_index.value_or(result.foreign_index.value_or(audios.front().index));
    const auto spec = to_lower(request.foreign_tracks);

    auto push_stream = [&](const Stream &stream) {
        Selected selected;
        selected.stream_index = stream.index;
        const auto lang = stored_language(stream);
        selected.language = lang.value_or("");
        result.tracks.push_back(std::move(selected));
    };

    auto find_index = [&](int index) -> const Stream * {
        for (const auto &stream : audios) {
            if (stream.index == index) return &stream;
        }
        return nullptr;
    };

    if (spec.empty() || spec == "primary") {
        if (const auto *stream = find_index(primary)) {
            push_stream(*stream);
        } else {
            push_stream(audios.front());
        }
    } else if (spec == "all") {
        for (const auto &stream : audios) push_stream(stream);
        if (request.primary_index) {
            std::stable_sort(result.tracks.begin(), result.tracks.end(),
                             [&](const Selected &a, const Selected &b) {
                                 const int ap = a.stream_index == *request.primary_index ? 0 : 1;
                                 const int bp = b.stream_index == *request.primary_index ? 0 : 1;
                                 return ap < bp;
                             });
        }
    } else {
        std::stringstream parts(request.foreign_tracks);
        std::string token;
        while (std::getline(parts, token, ',')) {
            size_t a = 0, b = token.size();
            while (a < b && std::isspace(static_cast<unsigned char>(token[a]))) ++a;
            while (b > a && std::isspace(static_cast<unsigned char>(token[b - 1]))) --b;
            token = token.substr(a, b - a);
            if (token.empty()) continue;
            try {
                const int index = std::stoi(token);
                if (const auto *stream = find_index(index)) {
                    push_stream(*stream);
                } else {
                    result.warnings.push_back("Stream index " + token +
                                              " not found as audio stream in foreign video. Skipping.");
                }
            } catch (...) {
                result.warnings.push_back("Invalid stream index '" + token + "' in --foreign_tracks. Skipping.");
            }
        }
        if (request.primary_index) {
            std::stable_sort(result.tracks.begin(), result.tracks.end(),
                             [&](const Selected &a, const Selected &b) {
                                 const int ap = a.stream_index == *request.primary_index ? 0 : 1;
                                 const int bp = b.stream_index == *request.primary_index ? 0 : 1;
                                 return ap < bp;
                             });
        }
    }

    if (result.tracks.empty()) {
        result.error_code = "no_valid_tracks";
        result.error_message = "No valid foreign audio tracks selected via --foreign_tracks.";
        return result;
    }
    if (!result.foreign_index) result.foreign_index = result.tracks.front().stream_index;
    result.ok = result.ref_index.has_value() && result.foreign_index.has_value();
    if (!result.ok) {
        result.error_code = "stream_not_found";
        result.error_message = "Could not determine audio stream index.";
    }
    return result;
}

}  // namespace audioswitch::tracks

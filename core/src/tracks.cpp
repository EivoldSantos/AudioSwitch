#include "tracks.hpp"

#include <algorithm>
#include <cctype>
#include <set>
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

namespace {

std::string extension_of(const std::string &path) {
    const auto slash = path.find_last_of("\\/");
    const auto name = slash == std::string::npos ? path : path.substr(slash + 1);
    const auto dot = name.find_last_of('.');
    if (dot == std::string::npos || dot == 0) return {};
    return to_lower(name.substr(dot));
}

const Stream *find_audio(const std::vector<Stream> &streams, int index) {
    for (const auto &stream : streams) {
        if (stream.index == index && is_audio(stream)) return &stream;
    }
    return nullptr;
}

std::string role_label(const std::string &role) { return role == "ref" ? "reference" : "foreign"; }

}  // namespace

bool audio_codec_fits_container(const std::string &codec, const std::string &output_path, bool copied) {
    const auto ext = extension_of(output_path);
    const auto name = to_lower(codec);
    if (ext.empty() || ext == ".mkv" || ext == ".mka" || ext == ".mks") return true;
    if (!copied) {
        return name == "aac" || name == "ac3" || name == "eac3" || name == "mp3" || name.empty();
    }
    if (ext == ".mp4" || ext == ".m4v" || ext == ".m4a") {
        return name == "aac" || name == "ac3" || name == "eac3" || name == "mp3" || name == "alac" ||
               name == "mp4a" || name == "mp4als";
    }
    return true;
}

PlanResult plan_tracks(const PlanRequest &request) {
    PlanResult result;
    auto fail = [&](const char *code, const std::string &message) {
        result.ok = false;
        result.error_code = code;
        result.error_message = message;
        return result;
    };

    const auto ref_audios = audio_streams(request.ref_streams);
    const auto foreign_audios = audio_streams(request.foreign_streams);
    if (ref_audios.empty()) return fail("no_ref_audio", "Reference has no audio streams");
    if (foreign_audios.empty()) return fail("no_foreign_audio", "Foreign file has no audio streams");

    auto resolve = [&](const Pick &pick, bool for_output) -> const Stream * {
        const bool ref = pick.role == "ref";
        const auto &streams = ref ? request.ref_streams : request.foreign_streams;
        const auto *found = find_audio(streams, pick.index);
        if (!found) {
            result.warnings.push_back({pick.role, pick.index, "missing_stream",
                                       "Audio stream " + std::to_string(pick.index) + " was not found in the " +
                                           role_label(pick.role) + " file"});
            return nullptr;
        }
        if (for_output && !audio_codec_fits_container(found->codec, request.output_path, ref)) {
            result.warnings.push_back({pick.role, pick.index, "incompatible_codec",
                                       "Codec " + found->codec + " of " + role_label(pick.role) + " stream " +
                                           std::to_string(pick.index) + " may not fit the output container"});
            if (ref && (extension_of(request.output_path) == ".mp4" || extension_of(request.output_path) == ".m4v")) {
                result.error_code = "incompatible_codec";
                result.error_message = result.warnings.back().message;
            }
        }
        return found;
    };

    std::set<std::pair<std::string, int>> seen_output;
    std::vector<Pick> unique_output;
    for (const auto &pick : request.output) {
        if (pick.role != "ref" && pick.role != "foreign") continue;
        if (pick.index < 0) continue;
        if (!seen_output.insert({pick.role, pick.index}).second) continue;
        unique_output.push_back(pick);
    }
    if (unique_output.empty()) {
        return fail("no_output_audio", "Select at least one audio track for the final file");
    }

    std::set<std::pair<std::string, int>> seen_diag;
    std::vector<Pick> unique_diag;
    for (const auto &pick : request.diagnostic) {
        if (pick.role != "ref" && pick.role != "foreign") continue;
        if (pick.index < 0) continue;
        if (!seen_diag.insert({pick.role, pick.index}).second) continue;
        unique_diag.push_back(pick);
    }
    if (unique_diag.empty() && !request.skip_diagnostic) {
        result.warnings.push_back({"", -1, "no_diagnostic",
                                   "No diagnostic tracks selected; preview will be skipped"});
    }

    for (const auto &pick : unique_diag) {
        if (!resolve(pick, false)) {
            return fail("missing_stream", result.warnings.empty() ? "Diagnostic track is missing"
                                                                  : result.warnings.back().message);
        }
    }

    std::set<int> mux_foreign;
    std::set<int> keep_ref;
    for (const auto &pick : unique_output) {
        const auto *found = resolve(pick, true);
        if (!found) {
            return fail("missing_stream", result.warnings.empty() ? "Output track is missing"
                                                                  : result.warnings.back().message);
        }
        if (!result.error_code.empty()) return fail(result.error_code.c_str(), result.error_message);
        if (pick.role == "foreign") {
            Selected selected;
            selected.stream_index = found->index;
            selected.language = stored_language(*found).value_or("");
            selected.title = found->title;
            if (mux_foreign.insert(found->index).second) {
                result.sync_tracks.push_back(selected);
                result.mux_foreign_indices.push_back(found->index);
            }
        } else {
            keep_ref.insert(found->index);
        }
    }
    if (result.sync_tracks.empty() && keep_ref.empty()) {
        return fail("no_output_audio", "Select at least one audio track for the final file");
    }

    result.keep_reference_audio.assign(keep_ref.begin(), keep_ref.end());
    result.filter_reference_audio = true;

    auto first_ref = [&](const std::vector<Pick> &picks) -> int {
        for (const auto &pick : picks) {
            if (pick.role == "ref" && find_audio(request.ref_streams, pick.index)) return pick.index;
        }
        return -1;
    };
    result.ref_index = first_ref(unique_diag);
    if (result.ref_index < 0) result.ref_index = first_ref(unique_output);
    if (result.ref_index < 0) result.ref_index = ref_audios.front().index;

    auto first_foreign = [&](const std::vector<Pick> &picks) -> int {
        for (const auto &pick : picks) {
            if (pick.role == "foreign" && find_audio(request.foreign_streams, pick.index)) return pick.index;
        }
        return -1;
    };
    result.matching_foreign_index = first_foreign(unique_output);
    if (result.matching_foreign_index < 0) result.matching_foreign_index = first_foreign(unique_diag);
    if (result.matching_foreign_index < 0) result.matching_foreign_index = foreign_audios.front().index;

    result.ok = result.ref_index >= 0;
    if (!result.ok) return fail("no_ref_audio", "Reference audio track was not found");
    return result;
}

}  // namespace audioswitch::tracks

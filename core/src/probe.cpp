#include "audioswitch.h"

#include <cctype>
#include <memory>
#include <string>
#include <unordered_map>

#include "json_util.hpp"
#include "probe.hpp"

extern "C" {
#include <libavcodec/codec_desc.h>
#include <libavformat/avformat.h>
#include <libavutil/error.h>
}

namespace {
using audioswitch::failure;
using audioswitch::json;

struct CloseInput {
    void operator()(AVFormatContext *input) const { avformat_close_input(&input); }
};

json ffmpeg_failure(const char *code, int status) {
    char message[AV_ERROR_MAX_STRING_SIZE]{};
    av_strerror(status, message, sizeof(message));
    return failure(code, message);
}

std::string trim_copy(std::string text) {
    size_t a = 0, b = text.size();
    while (a < b && std::isspace(static_cast<unsigned char>(text[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(text[b - 1]))) --b;
    return text.substr(a, b - a);
}

std::string to_lower(std::string text) {
    for (char &c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

const char *iso1_to_iso2(const std::string &code) {
    static const std::unordered_map<std::string, const char *> map = {
        {"aa", "aar"}, {"ab", "abk"}, {"af", "afr"}, {"ak", "aka"}, {"am", "amh"}, {"ar", "ara"},
        {"as", "asm"}, {"ay", "aym"}, {"az", "aze"}, {"be", "bel"}, {"bg", "bul"}, {"bh", "bih"},
        {"bn", "ben"}, {"bo", "bod"}, {"br", "bre"}, {"bs", "bos"}, {"ca", "cat"}, {"cs", "ces"},
        {"cy", "cym"}, {"da", "dan"}, {"de", "deu"}, {"dv", "div"}, {"el", "ell"}, {"en", "eng"},
        {"eo", "epo"}, {"es", "spa"}, {"et", "est"}, {"eu", "eus"}, {"fa", "fas"}, {"fi", "fin"},
        {"fr", "fra"}, {"ga", "gle"}, {"gd", "gla"}, {"gl", "glg"}, {"gn", "grn"}, {"gu", "guj"},
        {"ha", "hau"}, {"he", "heb"}, {"hi", "hin"}, {"hr", "hrv"}, {"hu", "hun"}, {"hy", "hye"},
        {"id", "ind"}, {"is", "isl"}, {"it", "ita"}, {"ja", "jpn"}, {"jv", "jav"}, {"ka", "kat"},
        {"kk", "kaz"}, {"km", "khm"}, {"kn", "kan"}, {"ko", "kor"}, {"ku", "kur"}, {"ky", "kir"},
        {"la", "lat"}, {"lb", "ltz"}, {"lo", "lao"}, {"lt", "lit"}, {"lv", "lav"}, {"mk", "mkd"},
        {"ml", "mal"}, {"mn", "mon"}, {"mr", "mar"}, {"ms", "msa"}, {"mt", "mlt"}, {"my", "mya"},
        {"ne", "nep"}, {"nl", "nld"}, {"no", "nor"}, {"or", "ori"}, {"pa", "pan"}, {"pl", "pol"},
        {"ps", "pus"}, {"pt", "por"}, {"qu", "que"}, {"ro", "ron"}, {"ru", "rus"}, {"sa", "san"},
        {"sd", "snd"}, {"si", "sin"}, {"sk", "slk"}, {"sl", "slv"}, {"so", "som"}, {"sq", "sqi"},
        {"sr", "srp"}, {"sv", "swe"}, {"sw", "swa"}, {"ta", "tam"}, {"te", "tel"}, {"th", "tha"},
        {"tl", "tgl"}, {"tr", "tur"}, {"uk", "ukr"}, {"ur", "urd"}, {"uz", "uzb"}, {"vi", "vie"},
        {"xh", "xho"}, {"yi", "yid"}, {"zh", "zho"}, {"zu", "zul"},
    };
    const auto found = map.find(code);
    return found == map.end() ? nullptr : found->second;
}

std::string metadata_text(const AVDictionary *tags, std::initializer_list<const char *> keys) {
    for (const char *key : keys) {
        auto *entry = av_dict_get(tags, key, nullptr, 0);
        if (!entry || !entry->value || !entry->value[0]) continue;
        const auto text = trim_copy(entry->value);
        if (!text.empty()) return text;
    }
    return {};
}

json language_tag(const AVDictionary *tags) {
    auto raw = to_lower(metadata_text(tags, {"language", "lang", "LANGUAGE"}));
    if (raw.empty()) return json(nullptr);
    if (raw == "und" || raw == "unk" || raw == "unknown") return json(nullptr);
    if (raw.size() == 2) {
        if (const char *mapped = iso1_to_iso2(raw)) return json(mapped);
    }
    if (raw.size() > 3 && raw[2] == '-') raw = raw.substr(0, 2);
    if (raw.size() == 2) {
        if (const char *mapped = iso1_to_iso2(raw)) return json(mapped);
    }
    if (raw.size() >= 3) return json(raw.substr(0, 3));
    return json(nullptr);
}

bool generic_handler(const std::string &name) {
    const auto lower = to_lower(name);
    return lower == "soundhandler" || lower == "sound handler" || lower == "videohandler" ||
           lower == "video handler" || lower == "subtitlehandler" || lower == "subtitle handler" ||
           lower.find("iso sound handler") != std::string::npos ||
           lower.find("core media audio") != std::string::npos ||
           lower.find("core media video") != std::string::npos;
}

json stream_title(const AVDictionary *tags) {
    auto title = metadata_text(tags, {"title", "TITLE", "name", "NAME"});
    if (!title.empty()) return json(title);
    auto handler = metadata_text(tags, {"handler_name", "HANDLER_NAME"});
    if (!handler.empty() && !generic_handler(handler)) return json(handler);
    return json(nullptr);
}

json metadata(const AVDictionary *tags, const char *key) {
    auto *entry = av_dict_get(tags, key, nullptr, 0);
    return entry ? json(entry->value) : json(nullptr);
}

}  // namespace

namespace audioswitch {

json probe_media(const std::string &path) {
    if (path.empty()) {
        return failure("invalid_path", "Media path is empty");
    }
    AVFormatContext *raw = nullptr;
    AVDictionary *options = nullptr;
    av_dict_set(&options, "protocol_whitelist", "file", 0);
    int status = avformat_open_input(&raw, path.c_str(), nullptr, &options);
    av_dict_free(&options);
    if (status < 0) {
        return ffmpeg_failure("open_failed", status);
    }
    std::unique_ptr<AVFormatContext, CloseInput> input(raw);
    status = avformat_find_stream_info(input.get(), nullptr);
    if (status < 0) {
        return ffmpeg_failure("probe_failed", status);
    }
    json streams = json::array();
    for (unsigned i = 0; i < input->nb_streams; ++i) {
        const auto *stream = input->streams[i];
        const auto *codec = stream->codecpar;
        const auto *description = avcodec_descriptor_get(codec->codec_id);
        const auto *type = av_get_media_type_string(codec->codec_type);
        char layout[128] = {};
        if (codec->ch_layout.order != AV_CHANNEL_ORDER_UNSPEC)
            av_channel_layout_describe(&codec->ch_layout, layout, sizeof(layout));
        streams.push_back({{"index", stream->index},
                           {"type", type ? type : "unknown"},
                           {"codec", description ? description->name : "unknown"},
                           {"title", stream_title(stream->metadata)},
                           {"language", language_tag(stream->metadata)},
                           {"default", (stream->disposition & AV_DISPOSITION_DEFAULT) != 0},
                           {"forced", (stream->disposition & AV_DISPOSITION_FORCED) != 0},
                           {"width", codec->width},
                           {"height", codec->height},
                           {"channels", codec->ch_layout.nb_channels},
                           {"channelLayout", layout},
                           {"startSeconds", stream->start_time != AV_NOPTS_VALUE
                                                ? stream->start_time * av_q2d(stream->time_base)
                                                : 0.0},
                           {"sampleRate", codec->sample_rate},
                           {"filename", metadata(stream->metadata, "filename")},
                           {"mimetype", metadata(stream->metadata, "mimetype")}});
    }
    json chapters = json::array();
    for (unsigned i = 0; i < input->nb_chapters; ++i) {
        const AVChapter *ch = input->chapters[i];
        chapters.push_back({{"start", ch->start * av_q2d(ch->time_base)},
                            {"end", ch->end * av_q2d(ch->time_base)},
                            {"title", metadata(ch->metadata, "title")}});
    }
    json duration = nullptr;
    if (input->duration != AV_NOPTS_VALUE) {
        duration = static_cast<double>(input->duration) / AV_TIME_BASE;
    }
    return {{"schemaVersion", 1},
            {"ok", true},
            {"durationSeconds", duration},
            {"format", input->iformat->name},
            {"chapterCount", input->nb_chapters},
            {"chapters", std::move(chapters)},
            {"streams", std::move(streams)}};
}

}  // namespace audioswitch

extern "C" char *as_probe_media(const char *path_utf8) {
    return audioswitch::guarded([&] { return audioswitch::probe_media(path_utf8 ? path_utf8 : ""); });
}

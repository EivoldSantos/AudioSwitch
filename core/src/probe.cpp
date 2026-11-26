#include "audioswitch.h"

#include <memory>
#include <string>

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
        streams.push_back({{"index", stream->index},
                           {"type", type ? type : "unknown"},
                           {"codec", description ? description->name : "unknown"},
                           {"title", metadata(stream->metadata, "title")},
                           {"language", metadata(stream->metadata, "language")},
                           {"default", (stream->disposition & AV_DISPOSITION_DEFAULT) != 0},
                           {"forced", (stream->disposition & AV_DISPOSITION_FORCED) != 0},
                           {"width", codec->width},
                           {"height", codec->height},
                           {"channels", codec->ch_layout.nb_channels},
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

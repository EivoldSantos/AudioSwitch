#include "audioswitch.h"

#include <cstdlib>
#include <cstring>
#include <exception>
#include <memory>
#include <string>

#include <nlohmann/json.hpp>

extern "C" {
#include <libavcodec/codec_desc.h>
#include <libavformat/avformat.h>
#include <libavutil/error.h>
}

namespace {
using nlohmann::json;

struct CloseInput {
    void operator()(AVFormatContext *input) const {
        avformat_close_input(&input);
    }
};

json failure(const char *code, const char *message) {
    return {{"schemaVersion", 1}, {"ok", false},
            {"error", {{"code", code}, {"message", message}}}};
}

json ffmpeg_failure(const char *code, int status) {
    char message[AV_ERROR_MAX_STRING_SIZE]{};
    av_strerror(status, message, sizeof(message));
    return failure(code, message);
}

json metadata(const AVDictionary *tags, const char *key) {
    auto *entry = av_dict_get(tags, key, nullptr, 0);
    return entry ? json(entry->value) : json(nullptr);
}

json probe(const char *path) {
    if (!path || !*path) {
        return failure("invalid_path", "Media path is empty");
    }
    AVFormatContext *raw = nullptr;
    AVDictionary *options = nullptr;
    av_dict_set(&options, "protocol_whitelist", "file", 0);
    int status = avformat_open_input(&raw, path, nullptr, &options);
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
        streams.push_back({
            {"index", stream->index}, {"type", type ? type : "unknown"},
            {"codec", description ? description->name : "unknown"},
            {"title", metadata(stream->metadata, "title")},
            {"language", metadata(stream->metadata, "language")},
            {"default", (stream->disposition & AV_DISPOSITION_DEFAULT) != 0},
            {"forced", (stream->disposition & AV_DISPOSITION_FORCED) != 0},
            {"width", codec->width}, {"height", codec->height},
            {"channels", codec->ch_layout.nb_channels}, {"sampleRate", codec->sample_rate}
        });
    }
    json duration = nullptr;
    if (input->duration != AV_NOPTS_VALUE) {
        duration = static_cast<double>(input->duration) / AV_TIME_BASE;
    }
    return {{"schemaVersion", 1}, {"ok", true},
            {"durationSeconds", duration}, {"format", input->iformat->name},
            {"chapterCount", input->nb_chapters}, {"streams", std::move(streams)}};
}

char *copy_json(const json &value) {
    const auto text = value.dump(-1, ' ', false, json::error_handler_t::replace);
    auto *buffer = static_cast<char *>(std::malloc(text.size() + 1));
    if (buffer) {
        std::memcpy(buffer, text.c_str(), text.size() + 1);
    }
    return buffer;
}
}  // namespace

extern "C" char *as_probe_media(const char *path_utf8) {
    try {
        return copy_json(probe(path_utf8));
    } catch (...) {
        try {
            return copy_json(failure("internal_error", "Native media probe failed"));
        } catch (...) {
            return nullptr;
        }
    }
}

extern "C" void as_string_free(char *value) {
    std::free(value);
}

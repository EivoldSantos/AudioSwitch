#include "mux.hpp"

#include "audio.hpp"
#include "ffmpeg_util.hpp"
#include "io_utf8.hpp"
#include "preview_select.hpp"
#include "subtitles.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <mutex>
#include <utility>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavcodec/codec_desc.h>
#include <libavformat/avformat.h>
#include <libavutil/audio_fifo.h>
#include <libavutil/channel_layout.h>
#include <libavutil/hash.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
}

// Forca o linker a puxar muxers/encoders do FFmpeg estatico (MSVC /OPT:REF).
extern "C" const char ff_matroska_muxer;
extern "C" const char ff_mp4_muxer;
extern "C" const char ff_ipod_muxer;
extern "C" const char ff_ac3_muxer;
extern "C" const char ff_aac_encoder;
extern "C" const char ff_ac3_encoder;
volatile const void *audioswitch_keep_mux[] = {
    &ff_matroska_muxer, &ff_mp4_muxer, &ff_ipod_muxer, &ff_ac3_muxer, &ff_aac_encoder, &ff_ac3_encoder};

namespace audioswitch::mux {
namespace {

using audioswitch::visual::ffutil::av_message;
using audioswitch::visual::ffutil::CodecPtr;
using audioswitch::visual::ffutil::FormatPtr;
using audioswitch::visual::ffutil::FramePtr;
using audioswitch::visual::ffutil::PacketPtr;
using audioswitch::visual::ffutil::read_frame;

std::mutex g_mux_lock;

struct OutputDeleter {
    void operator()(AVFormatContext *c) const {
        if (!c) return;
        if (c->pb && c->oformat && !(c->oformat->flags & AVFMT_NOFILE)) avio_closep(&c->pb);
        avformat_free_context(c);
    }
};
using OutputPtr = std::unique_ptr<AVFormatContext, OutputDeleter>;

struct SwrDeleter {
    void operator()(SwrContext *c) const { swr_free(&c); }
};
struct FifoDeleter {
    void operator()(AVAudioFifo *f) const { av_audio_fifo_free(f); }
};
struct HashDeleter {
    void operator()(AVHashContext *h) const { av_hash_freep(&h); }
};

std::string lower(std::string text) {
    for (char &c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

std::string extension(const std::string &path) {
    const auto slash = path.find_last_of("\\/");
    const auto name = slash == std::string::npos ? path : path.substr(slash + 1);
    const auto dot = name.find_last_of('.');
    if (dot == std::string::npos || dot == 0) return {};
    return lower(name.substr(dot));
}

bool is_matroska(const std::string &path) {
    const auto ext = extension(path);
    return ext == ".mkv" || ext == ".mka" || ext == ".mks";
}

bool is_mp4_family(const std::string &path) {
    const auto ext = extension(path);
    return ext == ".mp4" || ext == ".m4v" || ext == ".m4a";
}

bool is_text_subtitle(const std::string &path) {
    const auto ext = extension(path);
    return ext == ".srt" || ext == ".ass" || ext == ".ssa" || ext == ".vtt";
}

int parse_bitrate(const std::string &text) {
    if (text.empty()) return 192000;
    char *end = nullptr;
    double value = std::strtod(text.c_str(), &end);
    while (end && *end == ' ') ++end;
    if (end && (*end == 'k' || *end == 'K')) value *= 1000.0;
    else if (end && (*end == 'm' || *end == 'M')) value *= 1000000.0;
    if (value <= 0) return 192000;
    return static_cast<int>(value);
}

json metadata_value(const AVDictionary *tags, const char *key) {
    auto *entry = av_dict_get(tags, key, nullptr, 0);
    return entry ? json(entry->value) : json(nullptr);
}

std::string sha256_bytes(const uint8_t *data, int size) {
    if (!data || size <= 0) return {};
    AVHashContext *raw = nullptr;
    if (av_hash_alloc(&raw, "SHA256") < 0) return {};
    std::unique_ptr<AVHashContext, HashDeleter> hash(raw);
    av_hash_init(hash.get());
    av_hash_update(hash.get(), data, static_cast<size_t>(size));
    uint8_t out[AV_HASH_MAX_SIZE];
    av_hash_final(hash.get(), out);
    static const char hex[] = "0123456789abcdef";
    std::string text;
    text.resize(64);
    for (int i = 0; i < 32; ++i) {
        text[static_cast<size_t>(i) * 2] = hex[out[i] >> 4];
        text[static_cast<size_t>(i) * 2 + 1] = hex[out[i] & 0xf];
    }
    return text;
}

void copy_chapters(AVFormatContext *from, AVFormatContext *to) {
    if (!from->nb_chapters) return;
    to->chapters = static_cast<AVChapter **>(av_calloc(from->nb_chapters, sizeof(*to->chapters)));
    if (!to->chapters) return;
    for (unsigned i = 0; i < from->nb_chapters; ++i) {
        const AVChapter *src = from->chapters[i];
        auto *dst = static_cast<AVChapter *>(av_mallocz(sizeof(AVChapter)));
        if (!dst) break;
        dst->id = src->id;
        dst->time_base = src->time_base;
        dst->start = src->start;
        dst->end = src->end;
        av_dict_copy(&dst->metadata, src->metadata, 0);
        to->chapters[to->nb_chapters++] = dst;
    }
}

bool open_input(const std::string &path, FormatPtr &out, std::string &error) {
    AVFormatContext *raw = nullptr;
    AVDictionary *options = nullptr;
    av_dict_set(&options, "protocol_whitelist", "file", 0);
    const int status = avformat_open_input(&raw, path.c_str(), nullptr, &options);
    av_dict_free(&options);
    if (status < 0) {
        error = "Cannot open " + path + ": " + av_message(status);
        return false;
    }
    out.reset(raw);
    const int probe = avformat_find_stream_info(out.get(), nullptr);
    if (probe < 0) {
        error = "Cannot probe " + path + ": " + av_message(probe);
        return false;
    }
    return true;
}

int first_stream(const AVFormatContext *ctx, AVMediaType type) {
    for (unsigned i = 0; i < ctx->nb_streams; ++i) {
        if (ctx->streams[i]->codecpar->codec_type == type) return static_cast<int>(i);
    }
    return -1;
}

void write_preview_progress(const std::string &output, double percent, const char *stage) {
    if (output.empty()) return;
    char value[32];
    std::snprintf(value, sizeof(value), "%.1f", std::min(100.0, std::max(0.0, percent)));
    const std::string body =
        std::string("{\"percent\":") + value + ",\"stage\":\"" + (stage ? stage : "") + "\"}";
    std::string error;
    io::write_file(output + ".progress", body.data(), body.size(), error);
}

bool encode_wav(const std::string &wav_path, const std::string &out_path, AVCodecID codec_id, int bitrate,
                std::string &error, const std::function<void(double)> &progress = {}) {
    FormatPtr input;
    if (!open_input(wav_path, input, error)) return false;
    const int in_index = first_stream(input.get(), AVMEDIA_TYPE_AUDIO);
    if (in_index < 0) {
        error = "WAV has no audio stream";
        return false;
    }
    AVStream *in_stream = input->streams[in_index];
    const AVCodec *decoder = avcodec_find_decoder(in_stream->codecpar->codec_id);
    const AVCodec *encoder = avcodec_find_encoder(codec_id);
    if (!decoder || !encoder) {
        error = "Encoder or decoder is missing from this FFmpeg build";
        return false;
    }
    CodecPtr dec(avcodec_alloc_context3(decoder));
    CodecPtr enc(avcodec_alloc_context3(encoder));
    if (!dec || !enc) {
        error = "Cannot allocate codec context";
        return false;
    }
    int status = avcodec_parameters_to_context(dec.get(), in_stream->codecpar);
    if (status < 0 || (status = avcodec_open2(dec.get(), decoder, nullptr)) < 0) {
        error = "Cannot open WAV decoder: " + av_message(status);
        return false;
    }

    if (dec->ch_layout.order == AV_CHANNEL_ORDER_UNSPEC || !dec->ch_layout.nb_channels) {
        av_channel_layout_default(&enc->ch_layout, dec->ch_layout.nb_channels ? dec->ch_layout.nb_channels : 2);
    } else {
        av_channel_layout_copy(&enc->ch_layout, &dec->ch_layout);
    }
    enc->sample_rate = dec->sample_rate ? dec->sample_rate : 48000;
    enc->bit_rate = bitrate;
    enc->time_base = {1, enc->sample_rate};
    const AVSampleFormat *fmts = nullptr;
    int fmt_count = 0;
    if (avcodec_get_supported_config(enc.get(), encoder, AV_CODEC_CONFIG_SAMPLE_FORMAT, 0,
                                     reinterpret_cast<const void **>(&fmts), &fmt_count) >= 0 &&
        fmts && fmt_count > 0) {
        enc->sample_fmt = fmts[0];
    } else {
        enc->sample_fmt = AV_SAMPLE_FMT_FLTP;
    }
    if (codec_id == AV_CODEC_ID_AAC) enc->profile = AV_PROFILE_AAC_LOW;

    AVFormatContext *raw_out = nullptr;
    const char *format_name = codec_id == AV_CODEC_ID_AAC ? "ipod" : codec_id == AV_CODEC_ID_AC3 ? "ac3" : nullptr;
    status = avformat_alloc_output_context2(&raw_out, nullptr, format_name, out_path.c_str());
    if (status < 0 || !raw_out) {
        error = "Cannot allocate encoder output: " + av_message(status);
        return false;
    }
    OutputPtr output(raw_out);
    if (output->oformat->flags & AVFMT_GLOBALHEADER) enc->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    status = avcodec_open2(enc.get(), encoder, nullptr);
    if (status < 0) {
        error = "Cannot open encoder (" + std::string(encoder->name) + ", " +
                std::to_string(enc->sample_rate) + " Hz, ch=" + std::to_string(enc->ch_layout.nb_channels) +
                "): " + av_message(status);
        return false;
    }

    AVStream *out_stream = avformat_new_stream(output.get(), nullptr);
    if (!out_stream) {
        error = "Cannot create encoded audio stream";
        return false;
    }
    status = avcodec_parameters_from_context(out_stream->codecpar, enc.get());
    if (status < 0) {
        error = "Cannot copy encoder parameters: " + av_message(status);
        return false;
    }
    out_stream->time_base = enc->time_base;
    if (!(output->oformat->flags & AVFMT_NOFILE)) {
        status = avio_open(&output->pb, out_path.c_str(), AVIO_FLAG_WRITE);
        if (status < 0) {
            error = "Cannot create encoded file: " + av_message(status);
            return false;
        }
    }
    status = avformat_write_header(output.get(), nullptr);
    if (status < 0) {
        error = "Cannot write encoded header: " + av_message(status);
        return false;
    }

    SwrContext *swr_raw = nullptr;
    status = swr_alloc_set_opts2(&swr_raw, &enc->ch_layout, enc->sample_fmt, enc->sample_rate, &dec->ch_layout,
                                 dec->sample_fmt, dec->sample_rate, 0, nullptr);
    std::unique_ptr<SwrContext, SwrDeleter> swr(swr_raw);
    if (status < 0 || swr_init(swr.get()) < 0) {
        error = "Cannot init resampler for encoder";
        return false;
    }
    const int frame_size = enc->frame_size > 0 ? enc->frame_size : 1024;
    std::unique_ptr<AVAudioFifo, FifoDeleter> fifo(av_audio_fifo_alloc(enc->sample_fmt, enc->ch_layout.nb_channels,
                                                                       frame_size * 8));
    if (!fifo) {
        error = "Cannot allocate audio FIFO";
        return false;
    }

    FramePtr decoded(av_frame_alloc());
    FramePtr converted(av_frame_alloc());
    PacketPtr in_packet(av_packet_alloc());
    PacketPtr out_packet(av_packet_alloc());
    if (!decoded || !converted || !in_packet || !out_packet) {
        error = "Cannot allocate encode frames";
        return false;
    }
    int64_t next_pts = 0;
    double total_seconds = 0;
    if (input->duration > 0) total_seconds = static_cast<double>(input->duration) / AV_TIME_BASE;
    auto last_report = std::chrono::steady_clock::now() - std::chrono::seconds(1);
    auto report = [&](double fraction) {
        if (!progress) return;
        const auto now = std::chrono::steady_clock::now();
        if (fraction < 1 && now - last_report < std::chrono::milliseconds(200)) return;
        last_report = now;
        progress(std::min(1.0, std::max(0.0, fraction)));
    };
    if (progress) progress(0);

    auto write_frame = [&](AVFrame *frame) -> bool {
        status = avcodec_send_frame(enc.get(), frame);
        if (status < 0) {
            error = "Encoder send failed: " + av_message(status);
            return false;
        }
        while (true) {
            status = avcodec_receive_packet(enc.get(), out_packet.get());
            if (status == AVERROR(EAGAIN) || status == AVERROR_EOF) return true;
            if (status < 0) {
                error = "Encoder receive failed: " + av_message(status);
                return false;
            }
            av_packet_rescale_ts(out_packet.get(), enc->time_base, out_stream->time_base);
            out_packet->stream_index = out_stream->index;
            status = av_interleaved_write_frame(output.get(), out_packet.get());
            av_packet_unref(out_packet.get());
            if (status < 0) {
                error = "Cannot write encoded packet: " + av_message(status);
                return false;
            }
        }
    };

    auto drain_fifo = [&](bool flush) -> bool {
        while (av_audio_fifo_size(fifo.get()) >= frame_size || (flush && av_audio_fifo_size(fifo.get()) > 0)) {
            const int take = flush ? std::min(frame_size, av_audio_fifo_size(fifo.get())) : frame_size;
            av_frame_unref(converted.get());
            converted->format = enc->sample_fmt;
            converted->sample_rate = enc->sample_rate;
            converted->nb_samples = take;
            av_channel_layout_copy(&converted->ch_layout, &enc->ch_layout);
            if (av_frame_get_buffer(converted.get(), 0) < 0) {
                error = "Cannot allocate encoder frame";
                return false;
            }
            if (av_audio_fifo_read(fifo.get(), reinterpret_cast<void **>(converted->data), take) < take) {
                error = "Audio FIFO read failed";
                return false;
            }
            converted->pts = next_pts;
            next_pts += take;
            if (!write_frame(converted.get())) return false;
        }
        return true;
    };

    auto convert_decoded = [&](AVFrame *frame) -> bool {
        if (!frame) {
            int pending = swr_get_delay(swr.get(), enc->sample_rate);
            if (pending > 0) {
                av_frame_unref(converted.get());
                converted->format = enc->sample_fmt;
                converted->sample_rate = enc->sample_rate;
                converted->nb_samples = pending;
                av_channel_layout_copy(&converted->ch_layout, &enc->ch_layout);
                if (av_frame_get_buffer(converted.get(), 0) < 0) return true;
                const int got = swr_convert(swr.get(), converted->data, pending, nullptr, 0);
                if (got > 0) av_audio_fifo_write(fifo.get(), reinterpret_cast<void **>(converted->data), got);
            }
            return drain_fifo(true) && write_frame(nullptr);
        }
        const int out_samples = swr_get_out_samples(swr.get(), frame->nb_samples);
        av_frame_unref(converted.get());
        converted->format = enc->sample_fmt;
        converted->sample_rate = enc->sample_rate;
        converted->nb_samples = std::max(out_samples, 1);
        av_channel_layout_copy(&converted->ch_layout, &enc->ch_layout);
        if (av_frame_get_buffer(converted.get(), 0) < 0) {
            error = "Cannot allocate resample frame";
            return false;
        }
        const int got = swr_convert(swr.get(), converted->data, converted->nb_samples,
                                    const_cast<const uint8_t **>(frame->extended_data), frame->nb_samples);
        if (got < 0) {
            error = "Resample failed: " + av_message(got);
            return false;
        }
        if (got > 0) av_audio_fifo_write(fifo.get(), reinterpret_cast<void **>(converted->data), got);
        return drain_fifo(false);
    };

    for (;;) {
        const int read_status = read_frame(input.get(), in_packet.get(), error);
        if (read_status == 0) break;
        if (read_status < 0) return false;
        if (in_packet->stream_index != in_index) {
            av_packet_unref(in_packet.get());
            continue;
        }
        status = avcodec_send_packet(dec.get(), in_packet.get());
        av_packet_unref(in_packet.get());
        if (status < 0) {
            error = "WAV decode send failed: " + av_message(status);
            return false;
        }
        while (avcodec_receive_frame(dec.get(), decoded.get()) >= 0) {
            if (!convert_decoded(decoded.get())) return false;
            av_frame_unref(decoded.get());
        }
        if (total_seconds > 0 && enc->sample_rate > 0) report((static_cast<double>(next_pts) / enc->sample_rate) / total_seconds);
    }
    avcodec_send_packet(dec.get(), nullptr);
    while (avcodec_receive_frame(dec.get(), decoded.get()) >= 0) {
        if (!convert_decoded(decoded.get())) return false;
        av_frame_unref(decoded.get());
    }
    if (!convert_decoded(nullptr)) return false;
    report(1);
    status = av_write_trailer(output.get());
    if (status < 0) {
        error = "Cannot finish encoded file: " + av_message(status);
        return false;
    }
    return true;
}

bool copy_stream_params(AVStream *from, AVStream *to, bool clean_titles) {
    const int status = avcodec_parameters_copy(to->codecpar, from->codecpar);
    if (status < 0) return false;
    to->codecpar->codec_tag = 0;
    to->time_base = from->time_base;
    to->disposition = from->disposition;
    to->avg_frame_rate = from->avg_frame_rate;
    av_dict_copy(&to->metadata, from->metadata, 0);
    if (clean_titles) av_dict_set(&to->metadata, "title", nullptr, 0);
    return true;
}

struct CopyInput {
    FormatPtr ctx;
    std::vector<int> map;
    std::string language;
    bool stamp_language = false;
};

const char *muxer_name(const std::string &path) {
    if (is_matroska(path)) return "matroska";
    const auto ext = extension(path);
    if (ext == ".m4a") return "ipod";
    if (ext == ".mp4" || ext == ".m4v") return "mp4";
    if (ext == ".ac3") return "ac3";
    if (ext == ".wav") return "wav";
    if (ext == ".srt") return "srt";
    if (ext == ".ass") return "ass";
    if (ext == ".ssa") return "ass";
    return nullptr;
}

bool remux(const std::string &reference, const std::vector<AddedTrack> &audio_files,
           const std::vector<AddedTrack> &sub_files, const std::string &staging, const std::string &final_output,
           bool clean_titles, bool skip_attachments, std::vector<std::string> &preservation, std::string &error) {
    std::vector<CopyInput> inputs;
    CopyInput ref;
    if (!open_input(reference, ref.ctx, error)) return false;
    inputs.push_back(std::move(ref));
    for (const auto &track : audio_files) {
        CopyInput item;
        item.language = track.language;
        item.stamp_language = true;
        if (!open_input(track.path, item.ctx, error)) return false;
        inputs.push_back(std::move(item));
    }
    for (const auto &track : sub_files) {
        CopyInput item;
        item.language = track.language;
        item.stamp_language = true;
        if (!open_input(track.path, item.ctx, error)) return false;
        inputs.push_back(std::move(item));
    }

    AVFormatContext *raw_out = nullptr;
    int status = avformat_alloc_output_context2(&raw_out, nullptr, muxer_name(final_output), staging.c_str());
    if (status < 0 || !raw_out) {
        error = "Cannot allocate muxer: " + av_message(status);
        return false;
    }
    OutputPtr output(raw_out);
    av_dict_copy(&output->metadata, inputs[0].ctx->metadata, 0);
    if (clean_titles) av_dict_set(&output->metadata, "title", nullptr, 0);
    copy_chapters(inputs[0].ctx.get(), output.get());

    for (size_t file = 0; file < inputs.size(); ++file) {
        auto &item = inputs[file];
        item.map.assign(item.ctx->nb_streams, -1);
        for (unsigned i = 0; i < item.ctx->nb_streams; ++i) {
            AVStream *in_stream = item.ctx->streams[i];
            const auto type = in_stream->codecpar->codec_type;
            if (file > 0) {
                const bool want_audio = file <= audio_files.size();
                if (want_audio && type != AVMEDIA_TYPE_AUDIO) continue;
                if (!want_audio && type != AVMEDIA_TYPE_SUBTITLE) continue;
                if (want_audio && first_stream(item.ctx.get(), AVMEDIA_TYPE_AUDIO) != static_cast<int>(i)) continue;
                if (!want_audio && first_stream(item.ctx.get(), AVMEDIA_TYPE_SUBTITLE) != static_cast<int>(i)) continue;
            } else if (skip_attachments && type == AVMEDIA_TYPE_ATTACHMENT) {
                preservation.push_back("attachment_dropped:" + std::to_string(i));
                continue;
            }
            AVStream *out_stream = avformat_new_stream(output.get(), nullptr);
            if (!out_stream || !copy_stream_params(in_stream, out_stream, clean_titles)) {
                error = "Cannot copy stream parameters";
                return false;
            }
            if (item.stamp_language && !item.language.empty()) {
                av_dict_set(&out_stream->metadata, "language", item.language.c_str(), 0);
                out_stream->disposition |= AV_DISPOSITION_DEFAULT;
            }
            item.map[i] = out_stream->index;
        }
    }

    if (!(output->oformat->flags & AVFMT_NOFILE)) {
        status = avio_open(&output->pb, staging.c_str(), AVIO_FLAG_WRITE);
        if (status < 0) {
            error = "Cannot create staging file: " + av_message(status);
            return false;
        }
    }
    status = avformat_write_header(output.get(), nullptr);
    if (status < 0) {
        error = "Mux header failed: " + av_message(status);
        return false;
    }

    PacketPtr packet(av_packet_alloc());
    if (!packet) {
        error = "Cannot allocate packet";
        return false;
    }
    for (auto &item : inputs) {
        for (;;) {
            const int read_status = read_frame(item.ctx.get(), packet.get(), error);
            if (read_status == 0) break;
            if (read_status < 0) return false;
            const int in_index = packet->stream_index;
            if (in_index < 0 || in_index >= static_cast<int>(item.map.size()) || item.map[in_index] < 0) {
                av_packet_unref(packet.get());
                continue;
            }
            AVStream *in_stream = item.ctx->streams[in_index];
            AVStream *out_stream = output->streams[item.map[in_index]];
            av_packet_rescale_ts(packet.get(), in_stream->time_base, out_stream->time_base);
            packet->stream_index = out_stream->index;
            packet->pos = -1;
            status = av_interleaved_write_frame(output.get(), packet.get());
            av_packet_unref(packet.get());
            if (status < 0) {
                error = "Mux write failed: " + av_message(status);
                return false;
            }
        }
    }
    status = av_write_trailer(output.get());
    if (status < 0) {
        error = "Mux trailer failed: " + av_message(status);
        return false;
    }
    return true;
}

std::string unique_sidecar(const std::string &base, const std::string &lang, const std::string &ext) {
    std::string path = base + "." + lang + ext;
    int n = 2;
    while (file_exists(path)) {
        path = base + "." + lang + "." + std::to_string(n) + ext;
        ++n;
    }
    return path;
}

std::string sidecar_ext(AVMediaType type, const std::string &codec) {
    if (type == AVMEDIA_TYPE_AUDIO) {
        if (codec == "aac") return ".m4a";
        if (codec == "ac3") return ".ac3";
        if (codec == "eac3") return ".eac3";
        if (codec == "flac") return ".flac";
        if (codec == "opus") return ".opus";
        if (codec == "mp3") return ".mp3";
        if (codec.rfind("pcm_", 0) == 0) return ".wav";
        return ".mka";
    }
    if (codec == "subrip" || codec == "srt") return ".srt";
    if (codec == "ass") return ".ass";
    if (codec == "ssa") return ".ssa";
    if (codec == "webvtt") return ".vtt";
    if (codec == "hdmv_pgs_subtitle") return ".sup";
    return ".mks";
}

bool extract_one(const std::string &source, int index, const std::string &dest, const std::string &language,
                 std::string &error) {
    FormatPtr input;
    if (!open_input(source, input, error)) return false;
    if (index < 0 || index >= static_cast<int>(input->nb_streams)) {
        error = "Stream index out of range";
        return false;
    }
    AVFormatContext *raw_out = nullptr;
    int status = avformat_alloc_output_context2(&raw_out, nullptr, muxer_name(dest), dest.c_str());
    if (status < 0 || !raw_out) {
        error = "Cannot allocate extract muxer: " + av_message(status);
        return false;
    }
    OutputPtr output(raw_out);
    AVStream *in_stream = input->streams[index];
    AVStream *out_stream = avformat_new_stream(output.get(), nullptr);
    if (!out_stream || !copy_stream_params(in_stream, out_stream, false)) {
        error = "Cannot copy extracted stream";
        return false;
    }
    if (!language.empty()) av_dict_set(&out_stream->metadata, "language", language.c_str(), 0);
    if (!(output->oformat->flags & AVFMT_NOFILE)) {
        status = avio_open(&output->pb, dest.c_str(), AVIO_FLAG_WRITE);
        if (status < 0) {
            error = "Cannot create extract file: " + av_message(status);
            return false;
        }
    }
    status = avformat_write_header(output.get(), nullptr);
    if (status < 0) {
        error = "Extract header failed: " + av_message(status);
        return false;
    }
    PacketPtr packet(av_packet_alloc());
    if (!packet) {
        error = "Cannot allocate packet";
        return false;
    }
    for (;;) {
        const int read_status = read_frame(input.get(), packet.get(), error);
        if (read_status == 0) break;
        if (read_status < 0) return false;
        if (packet->stream_index != index) {
            av_packet_unref(packet.get());
            continue;
        }
        av_packet_rescale_ts(packet.get(), in_stream->time_base, out_stream->time_base);
        packet->stream_index = out_stream->index;
        packet->pos = -1;
        status = av_interleaved_write_frame(output.get(), packet.get());
        av_packet_unref(packet.get());
        if (status < 0) {
            error = "Extract write failed: " + av_message(status);
            return false;
        }
    }
    status = av_write_trailer(output.get());
    if (status < 0) {
        error = "Extract trailer failed: " + av_message(status);
        return false;
    }
    return true;
}

}  // namespace

json inspect_media(const std::string &path) {
    FormatPtr input;
    std::string error;
    if (!open_input(path, input, error)) return {{"ok", false}, {"error", error}};
    json streams = json::array();
    int attachments = 0;
    for (unsigned i = 0; i < input->nb_streams; ++i) {
        const AVStream *stream = input->streams[i];
        const AVCodecParameters *codec = stream->codecpar;
        const AVCodecDescriptor *description = avcodec_descriptor_get(codec->codec_id);
        const char *type = av_get_media_type_string(codec->codec_type);
        json item = {{"index", stream->index},
                     {"type", type ? type : "unknown"},
                     {"codec", description ? description->name : "unknown"},
                     {"title", metadata_value(stream->metadata, "title")},
                     {"language", metadata_value(stream->metadata, "language")},
                     {"default", (stream->disposition & AV_DISPOSITION_DEFAULT) != 0},
                     {"forced", (stream->disposition & AV_DISPOSITION_FORCED) != 0},
                     {"width", codec->width},
                     {"height", codec->height},
                     {"channels", codec->ch_layout.nb_channels},
                     {"sampleRate", codec->sample_rate},
                     {"filename", metadata_value(stream->metadata, "filename")},
                     {"mimetype", metadata_value(stream->metadata, "mimetype")}};
        if (codec->codec_type == AVMEDIA_TYPE_ATTACHMENT) {
            ++attachments;
            item["sha256"] = sha256_bytes(codec->extradata, codec->extradata_size);
        }
        streams.push_back(std::move(item));
    }
    json chapters = json::array();
    for (unsigned i = 0; i < input->nb_chapters; ++i) {
        const AVChapter *ch = input->chapters[i];
        chapters.push_back({{"start", ch->start * av_q2d(ch->time_base)},
                            {"end", ch->end * av_q2d(ch->time_base)},
                            {"title", metadata_value(ch->metadata, "title")}});
    }
    json duration = nullptr;
    if (input->duration != AV_NOPTS_VALUE) {
        duration = static_cast<double>(input->duration) / AV_TIME_BASE;
    }
    return {{"ok", true},
            {"container", input->iformat && input->iformat->name ? input->iformat->name : ""},
            {"duration", duration},
            {"chapterCount", static_cast<int>(input->nb_chapters)},
            {"attachmentCount", attachments},
            {"chapters", std::move(chapters)},
            {"streams", std::move(streams)}};
}

MuxResult mux(const MuxRequest &request) {
    std::lock_guard<std::mutex> lock(g_mux_lock);
    av_log_set_level(AV_LOG_ERROR);
    MuxResult result;
    result.output = request.output;
    if (request.reference.empty() || request.output.empty()) {
        result.error_code = "invalid_request";
        result.error = "Reference and output paths are required";
        return result;
    }
    if (is_mp4_family(request.output)) {
        for (const auto &sub : request.subtitles) {
            if (is_text_subtitle(sub.path)) {
                result.error_code = "incompatible_container";
                result.error = "Text subtitles cannot be copied into MP4";
                result.preservation.push_back("subtitle_rejected:mp4");
                return result;
            }
        }
    }

    std::vector<AddedTrack> encoded = request.audio;
    std::vector<std::string> temps;
    const std::string codec = lower(request.codec);
    auto cleanup_temps = [&] {
        for (const auto &path : temps) remove_file(path);
    };
    if (codec != "copy" && codec != "pcm_s16le") {
        AVCodecID codec_id = AV_CODEC_ID_NONE;
        std::string ext;
        if (codec == "aac") {
            codec_id = AV_CODEC_ID_AAC;
            ext = ".m4a";
        } else if (codec == "ac3") {
            codec_id = AV_CODEC_ID_AC3;
            ext = ".ac3";
        } else {
            result.error_code = "unsupported_codec";
            result.error = "Unsupported foreign codec: " + request.codec;
            return result;
        }
        const int bitrate = parse_bitrate(request.bitrate);
        for (auto &track : encoded) {
            const std::string temp = track.path + ext;
            temps.push_back(temp);
            remove_file(temp);
            std::string error;
            if (!encode_wav(track.path, temp, codec_id, bitrate, error)) {
                cleanup_temps();
                result.error_code = "encode_failed";
                result.error = error;
                return result;
            }
            track.path = temp;
        }
    }

    const std::string staging = staging_path(request.output);
    remove_file(staging);
    auto run_remux = [&](bool skip_attachments) {
        std::string error;
        const bool ok = remux(request.reference, encoded, request.subtitles, staging, request.output,
                              request.clean_track_names, skip_attachments, result.preservation, error);
        if (!ok) result.error = error;
        return ok;
    };

    bool ok = run_remux(false);
    if (!ok && is_matroska(request.output)) {
        remove_file(staging);
        result.preservation.push_back("retry_without_attachments:" + result.error);
        result.error.clear();
        ok = run_remux(true);
    }
    if (!ok) {
        remove_file(staging);
        cleanup_temps();
        result.error_code = result.error.find("incompatible") != std::string::npos ? "incompatible_container"
                                                                                   : "mux_failed";
        return result;
    }

    if (request.verify_reentrancy) {
        const std::string staging2 = staging + ".2";
        remove_file(staging2);
        std::string error;
        const bool again = remux(request.reference, encoded, request.subtitles, staging2, request.output,
                                 request.clean_track_names, false, result.preservation, error);
        const json first = inspect_media(staging);
        const json second = inspect_media(staging2);
        remove_file(staging2);
        if (!again || first["streams"].size() != second["streams"].size() ||
            first["chapterCount"] != second["chapterCount"]) {
            remove_file(staging);
            cleanup_temps();
            result.error_code = "reentrancy_failed";
            result.error = again ? "Second mux inventory diverged" : error;
            return result;
        }
        result.preservation.push_back("reentrancy_ok");
    }

    result.inventory = inspect_media(staging);
    PublishRequest publish_request;
    publish_request.staging = staging;
    publish_request.destination = request.output;
    publish_request.overwrite = request.overwrite;
    const auto published = publish(publish_request);
    if (!published.ok) {
        remove_file(staging);
        cleanup_temps();
        result.error_code = published.error_code;
        result.error = published.error;
        return result;
    }
    cleanup_temps();
    result.inventory = inspect_media(request.output);
    result.ok = true;
    return result;
}

ExtractSyncedResult extract_synced(const ExtractSyncedRequest &request) {
    ExtractSyncedResult result;
    if (request.output_video.empty() || request.reference.empty()) {
        result.error_code = "invalid_request";
        result.error = "Output and reference paths are required";
        return result;
    }
    const json ref = inspect_media(request.reference);
    const json out = inspect_media(request.output_video);
    if (ref["ok"] != true || out["ok"] != true) {
        result.error_code = "probe_failed";
        result.error = "Cannot inspect media for post-mux extract";
        return result;
    }
    auto of_type = [](const json &inventory, const char *type) {
        std::vector<json> found;
        for (const auto &stream : inventory["streams"]) {
            if (stream.value("type", "") == type) found.push_back(stream);
        }
        return found;
    };
    const auto slash = request.output_video.find_last_of('.');
    const std::string base =
        slash == std::string::npos ? request.output_video : request.output_video.substr(0, slash);

    auto extract_kind = [&](const char *type, int count) -> bool {
        if (count <= 0) return true;
        const auto ref_streams = of_type(ref, type);
        const auto out_streams = of_type(out, type);
        const int start = static_cast<int>(ref_streams.size());
        if (static_cast<int>(out_streams.size()) < start + count) {
            result.error_code = "extract_mismatch";
            result.error = std::string("Expected ") + std::to_string(count) + " synced " + type + " track(s)";
            return false;
        }
        for (int i = 0; i < count; ++i) {
            const auto &stream = out_streams[static_cast<size_t>(start + i)];
            std::string lang = "und";
            if (stream.contains("language") && stream["language"].is_string()) {
                lang = lower(stream["language"].get<std::string>());
                if (lang.empty()) lang = "und";
            }
            const std::string codec = stream.value("codec", "unknown");
            const AVMediaType media = std::strcmp(type, "audio") == 0 ? AVMEDIA_TYPE_AUDIO : AVMEDIA_TYPE_SUBTITLE;
            const std::string dest = unique_sidecar(base, lang.empty() ? "und" : lang, sidecar_ext(media, codec));
            std::string error;
            if (!extract_one(request.output_video, stream["index"].get<int>(), dest, lang, error)) {
                result.error_code = "extract_failed";
                result.error = error;
                return false;
            }
            ExtractedFile file;
            file.path = dest;
            file.language = lang;
            file.type = type;
            file.codec = codec;
            file.index = stream["index"].get<int>();
            result.files.push_back(std::move(file));
        }
        return true;
    };

    if (!extract_kind("audio", request.audio_count) || !extract_kind("subtitle", request.subtitle_count)) {
        return result;
    }
    result.ok = true;
    return result;
}

namespace {

double packet_time(const AVStream *stream, int64_t ts) {
    if (!stream || ts == AV_NOPTS_VALUE) return -1;
    return ts * av_q2d(stream->time_base);
}

double speech_ratio(const audio::Pcm &pcm, double threshold_db) {
    if (!pcm.rate || pcm.samples.empty() || pcm.channels <= 0) return 0;
    const double threshold = std::pow(10.0, threshold_db / 20.0);
    const int hop = std::max(1, pcm.rate / 50);
    int voiced = 0;
    int total = 0;
    for (int64_t i = 0; i + hop <= pcm.frames(); i += hop) {
        double peak = 0;
        for (int n = 0; n < hop; ++n) {
            for (int c = 0; c < pcm.channels; ++c) {
                peak = std::max(peak, std::fabs(static_cast<double>(pcm.samples[(i + n) * pcm.channels + c]) / 32768.0));
            }
        }
        ++total;
        if (peak >= threshold) ++voiced;
    }
    return total ? static_cast<double>(voiced) / total : 0;
}

std::vector<preview::CueHint> load_preview_cues(const std::string &path) {
    std::vector<preview::CueHint> hints;
    if (path.empty() || !file_exists(path)) return hints;
    std::string error;
    const std::string text = subtitles::read_text_file(path, error);
    if (text.empty()) return hints;
    if (subtitles::detect_kind(path, "") == subtitles::Kind::Ass) {
        for (const auto &cue : subtitles::parse_ass(text).dialogues) {
            preview::CueHint hint;
            hint.start = cue.start;
            hint.end = cue.end;
            const auto comma1 = cue.rest.find(',');
            if (comma1 != std::string::npos) {
                const auto comma2 = cue.rest.find(',', comma1 + 1);
                if (comma2 != std::string::npos) hint.speaker = cue.rest.substr(comma1 + 1, comma2 - comma1 - 1);
            }
            hints.push_back(std::move(hint));
        }
        return hints;
    }
    for (const auto &cue : subtitles::parse_srt(text)) hints.push_back({cue.start, cue.end, {}});
    return hints;
}

double keyframe_time(AVFormatContext *ctx, int index, double t0) {
    AVStream *stream = ctx->streams[index];
    const int64_t ts = static_cast<int64_t>(t0 / av_q2d(stream->time_base));
    if (av_seek_frame(ctx, index, ts, AVSEEK_FLAG_BACKWARD) < 0) {
        av_seek_frame(ctx, -1, static_cast<int64_t>(t0 * AV_TIME_BASE), AVSEEK_FLAG_BACKWARD);
    }
    PacketPtr packet(av_packet_alloc());
    if (!packet) return t0;
    for (;;) {
        std::string ignored;
        const int read_status = read_frame(ctx, packet.get(), ignored);
        if (read_status <= 0) break;
        if (packet->stream_index != index) {
            av_packet_unref(packet.get());
            continue;
        }
        if (!(packet->flags & AV_PKT_FLAG_KEY)) {
            av_packet_unref(packet.get());
            continue;
        }
        const int64_t pts = packet->pts != AV_NOPTS_VALUE ? packet->pts : packet->dts;
        av_packet_unref(packet.get());
        const double t = packet_time(stream, pts);
        return t >= 0 ? t : t0;
    }
    return t0;
}

int64_t seconds_to_ts(double seconds, AVRational time_base) {
    return av_rescale_q(static_cast<int64_t>(std::llround(seconds * 1000000.0)), AVRational{1, 1000000}, time_base);
}

bool copy_video_clip(AVFormatContext *from, int in_index, AVFormatContext *out_ctx, AVStream *to, double origin,
                     double duration, double timeline, std::string &error) {
    AVStream *origin_st = from->streams[in_index];
    const int64_t seek_ts = static_cast<int64_t>(origin / av_q2d(origin_st->time_base));
    av_seek_frame(from, in_index, seek_ts, AVSEEK_FLAG_BACKWARD);
    PacketPtr packet(av_packet_alloc());
    if (!packet) {
        error = "Cannot allocate packet";
        return false;
    }
    const double end = origin + duration;
    bool started = false;
    for (;;) {
        const int read_status = read_frame(from, packet.get(), error);
        if (read_status == 0) break;
        if (read_status < 0) return false;
        if (packet->stream_index != in_index) {
            av_packet_unref(packet.get());
            continue;
        }
        const int64_t in_ts = packet->pts != AV_NOPTS_VALUE ? packet->pts : packet->dts;
        const double t = packet_time(origin_st, in_ts);
        if (!started) {
            if (!(packet->flags & AV_PKT_FLAG_KEY)) {
                av_packet_unref(packet.get());
                continue;
            }
            started = true;
        }
        if (t >= end + 0.2) {
            av_packet_unref(packet.get());
            break;
        }
        auto remap = [&](int64_t src) -> int64_t {
            if (src == AV_NOPTS_VALUE) return AV_NOPTS_VALUE;
            const double src_t = src * av_q2d(origin_st->time_base);
            return seconds_to_ts((src_t - origin) + timeline, to->time_base);
        };
        packet->pts = remap(packet->pts);
        packet->dts = remap(packet->dts != AV_NOPTS_VALUE ? packet->dts : in_ts);
        if (packet->duration > 0) {
            packet->duration = av_rescale_q(packet->duration, origin_st->time_base, to->time_base);
        }
        packet->stream_index = to->index;
        packet->pos = -1;
        const int status = av_interleaved_write_frame(out_ctx, packet.get());
        av_packet_unref(packet.get());
        if (status < 0) {
            error = "Preview write failed: " + av_message(status);
            return false;
        }
    }
    return true;
}

}  // namespace

PreviewResult preview(const std::string &source, const std::string &output) {
    PreviewRequest request;
    request.path = source;
    request.output = output;
    return preview(request);
}

PreviewResult preview(const PreviewRequest &request) {
    std::lock_guard<std::mutex> lock(g_mux_lock);
    PreviewResult result;
    result.output = request.output;
    if (request.path.empty() || request.output.empty()) {
        result.error_code = "invalid_request";
        result.error = "Source and output paths are required";
        return result;
    }
    const std::string audio_source = request.audio.empty() ? request.path : request.audio;
    FormatPtr video_in;
    std::string error;
    if (!open_input(request.path, video_in, error)) {
        result.error_code = "open_failed";
        result.error = error;
        return result;
    }
    const int video = first_stream(video_in.get(), AVMEDIA_TYPE_VIDEO);
    if (video < 0) {
        result.error_code = "no_media";
        result.error = "No video stream to preview";
        return result;
    }
    const auto video_codec = video_in->streams[video]->codecpar->codec_id;
    if (video_codec != AV_CODEC_ID_H264 && video_codec != AV_CODEC_ID_MPEG4 && video_codec != AV_CODEC_ID_MJPEG) {
        result.error_code = "unsupported_preview";
        result.error = "Preview needs H.264, MPEG-4 or MJPEG video";
        return result;
    }

    double duration = 0;
    if (video_in->streams[video]->duration > 0) {
        duration = video_in->streams[video]->duration * av_q2d(video_in->streams[video]->time_base);
    } else if (video_in->duration > 0) {
        duration = static_cast<double>(video_in->duration) / AV_TIME_BASE;
    }
    write_preview_progress(request.output, 2, "extract");
    std::string subtitle_path = request.subtitle;
    if (subtitle_path.empty()) {
        const auto slash = request.path.find_last_of("\\/");
        const auto name = slash == std::string::npos ? request.path : request.path.substr(slash + 1);
        const auto dot = name.find_last_of('.');
        const std::string stem =
            (slash == std::string::npos ? std::string() : request.path.substr(0, slash + 1)) +
            (dot == std::string::npos ? name : name.substr(0, dot));
        for (const char *ext : {".srt", ".ass", ".ssa"}) {
            if (file_exists(stem + ext)) {
                subtitle_path = stem + ext;
                break;
            }
        }
    }
    preview::SelectRequest select;
    select.duration = duration;
    select.cues = load_preview_cues(subtitle_path);
    select.speech_start = request.speech_start;
    select.speech_end = request.speech_end;
    select.seed = preview::seed_from_text(request.path + "|" + audio_source);
    if (select.cues.empty()) {
        select.density = [&](double start, double span) {
            audio::ExtractAudioRequest probe;
            probe.path = audio_source;
            probe.stream_index = request.audio_stream;
            probe.start = start + std::max(0.0, span * 0.3);
            probe.end = probe.start + std::min(2.0, std::max(0.4, span * 0.4));
            auto sampled = audio::extract_audio(probe);
            if (!sampled.ok) return 0.0;
            return speech_ratio(sampled.pcm, request.db_threshold);
        };
    }
    auto selected = preview::select_clips(select);
    if (selected.clips.empty()) {
        preview::Clip whole;
        whole.start = 0;
        whole.duration = duration > 0 ? std::min(preview::kClipDuration, duration) : preview::kClipDuration;
        selected.clips.push_back(whole);
    }

    auto map_time = [&](double time) {
        if (!request.map_audio || !request.anchors.is_array() || request.anchors.size() < 2) return time;
        struct Point { double ref = 0; double foreign = 0; };
        std::vector<Point> points;
        for (const auto &item : request.anchors) {
            if (!item.is_object()) continue;
            points.push_back({item.value("ref", 0.0), item.value("foreign", 0.0)});
        }
        if (points.size() < 2) return time;
        std::sort(points.begin(), points.end(), [](const Point &a, const Point &b) { return a.ref < b.ref; });
        if (time <= points.front().ref) return points.front().foreign - (points.front().ref - time);
        for (size_t i = 1; i < points.size(); ++i) {
            if (time <= points[i].ref) {
                const double span = std::max(1e-6, points[i].ref - points[i - 1].ref);
                const double t = (time - points[i - 1].ref) / span;
                return points[i - 1].foreign + t * (points[i].foreign - points[i - 1].foreign);
            }
        }
        const auto &last = points.back();
        return last.foreign + (time - last.ref);
    };

    std::vector<double> origins;
    origins.reserve(selected.clips.size());
    for (const auto &clip : selected.clips) {
        origins.push_back(keyframe_time(video_in.get(), video, clip.start));
    }

    const std::string wav = request.output + ".as-preview.wav";
    const std::string aac = request.output + ".as-preview.m4a";
    const std::string tmp = request.output + ".as-tmp.mp4";
    const std::string sidecar = request.output + ".json";
    const std::string sidecar_tmp = staging_path(sidecar);
    remove_file(wav);
    remove_file(aac);
    remove_file(tmp);
    remove_file(sidecar_tmp);
    auto cleanup = [&] {
        remove_file(wav);
        remove_file(aac);
        remove_file(request.output + ".progress");
        remove_file(tmp);
        remove_file(sidecar);
        remove_file(sidecar_tmp);
    };

    audio::Pcm joined;
    joined.rate = audio::kDefaultRate;
    joined.channels = audio::kDefaultChannels;
    for (size_t i = 0; i < selected.clips.size(); ++i) {
        write_preview_progress(request.output, 5.0 + (50.0 * static_cast<double>(i) / selected.clips.size()), "extract");
        audio::ExtractAudioRequest extract;
        extract.path = audio_source;
        extract.stream_index = request.audio_stream;
        extract.start = map_time(origins[i]);
        extract.end = extract.start + selected.clips[i].duration;
        extract.progress = [&](double fraction) {
            const double base = 5.0 + (50.0 * static_cast<double>(i) / selected.clips.size());
            const double step = 50.0 / selected.clips.size();
            write_preview_progress(request.output, base + fraction * step, "extract");
        };
        auto extracted = audio::extract_audio(extract);
        if (!extracted.ok) {
            cleanup();
            result.error_code = "preview_failed";
            result.error = extracted.error.empty() ? "Cannot extract preview audio" : extracted.error;
            return result;
        }
        if (i == 0) {
            result.audio_stream = extracted.stream_index;
            result.audio_codec = extracted.codec;
            result.audio_language = extracted.language;
            joined.rate = extracted.pcm.rate ? extracted.pcm.rate : joined.rate;
            joined.channels = extracted.pcm.channels ? extracted.pcm.channels : joined.channels;
        }
        joined.samples.insert(joined.samples.end(), extracted.pcm.samples.begin(), extracted.pcm.samples.end());
    }
    if (joined.samples.empty()) {
        cleanup();
        result.error_code = "preview_failed";
        result.error = "Preview audio is empty";
        return result;
    }
    std::string write_error;
    if (!audio::write_wav(wav, joined, write_error)) {
        cleanup();
        result.error_code = "preview_failed";
        result.error = write_error;
        return result;
    }
    write_preview_progress(request.output, 55, "encode");
    if (!encode_wav(wav, aac, AV_CODEC_ID_AAC, 192000, error, [&](double fraction) {
            write_preview_progress(request.output, 55.0 + fraction * 30.0, "encode");
        })) {
        cleanup();
        result.error_code = "preview_failed";
        result.error = error.empty() ? "Cannot encode preview AAC" : error;
        return result;
    }
    remove_file(wav);

    FormatPtr audio_in;
    if (!open_input(aac, audio_in, error)) {
        cleanup();
        result.error_code = "preview_failed";
        result.error = error;
        return result;
    }
    const int audio = first_stream(audio_in.get(), AVMEDIA_TYPE_AUDIO);
    if (audio < 0) {
        cleanup();
        result.error_code = "no_media";
        result.error = "Encoded preview has no audio";
        return result;
    }

    remove_file(tmp);
    AVFormatContext *raw_out = nullptr;
    int status = avformat_alloc_output_context2(&raw_out, nullptr, "mp4", tmp.c_str());
    if (status < 0 || !raw_out) {
        cleanup();
        result.error_code = "mux_failed";
        result.error = "Cannot allocate MP4 preview: " + av_message(status);
        return result;
    }
    OutputPtr out(raw_out);
    AVStream *video_out = avformat_new_stream(out.get(), nullptr);
    AVStream *audio_out = avformat_new_stream(out.get(), nullptr);
    if (!video_out || !audio_out || !copy_stream_params(video_in->streams[video], video_out, true) ||
        !copy_stream_params(audio_in->streams[audio], audio_out, true)) {
        cleanup();
        result.error_code = "mux_failed";
        result.error = "Cannot copy preview streams";
        return result;
    }
    video_out->time_base = AVRational{1, 90000};
    if (!(out->oformat->flags & AVFMT_NOFILE)) {
        status = avio_open(&out->pb, tmp.c_str(), AVIO_FLAG_WRITE);
        if (status < 0) {
            cleanup();
            result.error_code = "mux_failed";
            result.error = "Cannot create preview file: " + av_message(status);
            return result;
        }
    }
    AVDictionary *opts = nullptr;
    av_dict_set(&opts, "movflags", "faststart", 0);
    status = avformat_write_header(out.get(), &opts);
    av_dict_free(&opts);
    if (status < 0) {
        cleanup();
        result.error_code = "mux_failed";
        result.error = "Preview header failed: " + av_message(status);
        return result;
    }
    write_preview_progress(request.output, 85, "mux");
    double timeline = 0;
    for (size_t i = 0; i < selected.clips.size(); ++i) {
        if (!copy_video_clip(video_in.get(), video, out.get(), video_out, origins[i], selected.clips[i].duration,
                             timeline, error)) {
            cleanup();
            result.error_code = "mux_failed";
            result.error = error;
            return result;
        }
        PreviewClip stored;
        stored.start = origins[i];
        stored.duration = selected.clips[i].duration;
        result.clips.push_back(stored);
        timeline += selected.clips[i].duration;
        write_preview_progress(request.output, 85.0 + 14.0 * static_cast<double>(i + 1) / selected.clips.size(), "mux");
    }
    {
        PacketPtr packet(av_packet_alloc());
        if (!packet) {
            cleanup();
            result.error_code = "mux_failed";
            result.error = "Cannot allocate packet";
            return result;
        }
        AVStream *origin = audio_in->streams[audio];
        for (;;) {
            const int read_status = read_frame(audio_in.get(), packet.get(), error);
            if (read_status == 0) break;
            if (read_status < 0) {
                cleanup();
                result.error_code = "mux_failed";
                result.error = error;
                return result;
            }
            if (packet->stream_index != audio) {
                av_packet_unref(packet.get());
                continue;
            }
            av_packet_rescale_ts(packet.get(), origin->time_base, audio_out->time_base);
            packet->stream_index = audio_out->index;
            packet->pos = -1;
            status = av_interleaved_write_frame(out.get(), packet.get());
            av_packet_unref(packet.get());
            if (status < 0) {
                cleanup();
                result.error_code = "mux_failed";
                result.error = "Preview write failed: " + av_message(status);
                return result;
            }
        }
    }
    status = av_write_trailer(out.get());
    if (status < 0) {
        cleanup();
        result.error_code = "mux_failed";
        result.error = "Preview trailer failed: " + av_message(status);
        return result;
    }
    write_preview_progress(request.output, 100, "mux");
    json meta = {{"schemaVersion", 1},
                 {"clips", json::array()},
                 {"duration", timeline > 0 ? timeline : duration},
                 {"audioStream", result.audio_stream},
                 {"audioCodec", result.audio_codec},
                 {"audioLanguage", result.audio_language}};
    for (const auto &clip : result.clips) {
        meta["clips"].push_back({{"start", clip.start}, {"duration", clip.duration}});
    }
    const std::string sidecar_body = meta.dump(2);
    std::string sidecar_error;
    if (!io::write_file(sidecar_tmp, sidecar_body.data(), sidecar_body.size(), sidecar_error)) {
        cleanup();
        result.error_code = "preview_failed";
        result.error = "Cannot write preview sidecar";
        return result;
    }
    PublishRequest publish_request;
    publish_request.staging = tmp;
    publish_request.destination = request.output;
    publish_request.overwrite = true;
    const auto published = publish(publish_request);
    if (!published.ok) {
        cleanup();
        result.error_code = published.error_code.empty() ? "preview_failed" : published.error_code;
        result.error = published.error;
        return result;
    }
    PublishRequest sidecar_publish;
    sidecar_publish.staging = sidecar_tmp;
    sidecar_publish.destination = sidecar;
    sidecar_publish.overwrite = true;
    const auto sidecar_published = publish(sidecar_publish);
    if (!sidecar_published.ok) {
        remove_file(request.output);
        cleanup();
        result.error_code = sidecar_published.error_code.empty() ? "preview_failed" : sidecar_published.error_code;
        result.error = sidecar_published.error.empty() ? "Cannot publish preview sidecar" : sidecar_published.error;
        return result;
    }
    remove_file(wav);
    remove_file(aac);
    remove_file(request.output + ".progress");
    result.duration = timeline > 0 ? timeline : duration;
    result.ok = true;
    return result;
}

}  // namespace audioswitch::mux

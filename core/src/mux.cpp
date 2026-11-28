#include "mux.hpp"

#include "audio.hpp"
#include "ffmpeg_util.hpp"
#include "io_utf8.hpp"
#include "log_json.hpp"
#include "preview_select.hpp"
#include "subtitles.hpp"
#include "hw/hw_preview.hpp"
#include "hw/hw_policy.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <limits>
#include <mutex>
#include <utility>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavcodec/codec_desc.h>
#include <libavformat/avformat.h>
#include <libavfilter/avfilter.h>
#include <libavfilter/buffersink.h>
#include <libavfilter/buffersrc.h>
#include <libavutil/audio_fifo.h>
#include <libavutil/channel_layout.h>
#include <libavutil/hash.h>
#include <libavutil/mathematics.h>
#include <libavutil/opt.h>
#include <libavutil/rational.h>
#include <libswresample/swresample.h>
}

// Forca o linker a puxar muxers/encoders do FFmpeg estatico (MSVC /OPT:REF).
extern "C" const char ff_matroska_muxer;
extern "C" const char ff_mp4_muxer;
extern "C" const char ff_ipod_muxer;
extern "C" const char ff_ac3_muxer;
extern "C" const char ff_aac_encoder;
extern "C" const char ff_ac3_encoder;
extern "C" const char ff_eac3_encoder;
extern "C" const char ff_flac_encoder;
volatile const void *audioswitch_keep_mux[] = {
    &ff_matroska_muxer, &ff_mp4_muxer, &ff_ipod_muxer, &ff_ac3_muxer, &ff_aac_encoder, &ff_ac3_encoder,
    &ff_eac3_encoder,   &ff_flac_encoder};

namespace audioswitch::mux {
namespace {

using audioswitch::visual::ffutil::av_message;
using audioswitch::visual::ffutil::CodecPtr;
using audioswitch::visual::ffutil::FormatPtr;
using audioswitch::visual::ffutil::FramePtr;
using audioswitch::visual::ffutil::PacketPtr;
using audioswitch::visual::ffutil::read_frame;

std::mutex g_mux_lock;
std::string g_mux_av_errors;

void mux_log_callback(void *ptr, int level, const char *fmt, va_list vl) {
    av_log_default_callback(ptr, level, fmt, vl);
    if (level > AV_LOG_ERROR) return;
    char line[1024];
    int print_prefix = 1;
    av_log_format_line(ptr, level, fmt, vl, line, sizeof(line), &print_prefix);
    g_mux_av_errors.append(line);
}

struct MuxLogGuard {
    MuxLogGuard() {
        g_mux_av_errors.clear();
        av_log_set_callback(mux_log_callback);
        av_log_set_level(AV_LOG_ERROR);
    }
    ~MuxLogGuard() { av_log_set_callback(av_log_default_callback); }
};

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

bool open_input(const std::string &path, FormatPtr &out, std::string &error, const std::string &job_id = {}) {
    AVFormatContext *raw = nullptr;
    AVDictionary *options = nullptr;
    av_dict_set(&options, "protocol_whitelist", "file", 0);
    const int status = avformat_open_input(&raw, path.c_str(), nullptr, &options);
    av_dict_free(&options);
    if (status < 0) {
        error = "Cannot open " + path + ": " + av_message(status);
        audioswitch::diag::ffmpeg("avformat_open_input", status, error, path, job_id);
        return false;
    }
    out.reset(raw);
    const int probe = avformat_find_stream_info(out.get(), nullptr);
    if (probe < 0) {
        error = "Cannot probe " + path + ": " + av_message(probe);
        audioswitch::diag::ffmpeg("avformat_find_stream_info", probe, error, path, job_id);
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
                std::string &error, const std::function<void(double)> &progress = {},
                const UpmixTrack *upmix = nullptr, const std::function<bool()> &cancel = {}) {
    FormatPtr input;
    if (!open_input(wav_path, input, error)) return false;
    const int in_index = upmix && upmix->stream_index >= 0
                             ? upmix->stream_index : first_stream(input.get(), AVMEDIA_TYPE_AUDIO);
    if (in_index < 0 || static_cast<unsigned>(in_index) >= input->nb_streams ||
        input->streams[in_index]->codecpar->codec_type != AVMEDIA_TYPE_AUDIO) {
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
    if (upmix) {
        const AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
        if (dec->ch_layout.nb_channels != 2 ||
            (dec->ch_layout.order != AV_CHANNEL_ORDER_UNSPEC &&
             av_channel_layout_compare(&dec->ch_layout, &stereo) != 0)) {
            error = "Upmix requires stereo input";
            return false;
        }
        av_channel_layout_uninit(&enc->ch_layout);
        const AVChannelLayout surround = AV_CHANNEL_LAYOUT_5POINT1_BACK;
        av_channel_layout_copy(&enc->ch_layout, &surround);
    }
    enc->sample_rate = upmix ? 48000 : dec->sample_rate ? dec->sample_rate : 48000;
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
    const char *format_name = upmix ? "matroska" :
        (codec_id == AV_CODEC_ID_AAC ? "ipod" : codec_id == AV_CODEC_ID_AC3 ? "ac3" : nullptr);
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

    auto free_graph = [](AVFilterGraph *graph) { avfilter_graph_free(&graph); };
    std::unique_ptr<AVFilterGraph, decltype(free_graph)> graph(nullptr, free_graph);
    AVFilterContext *source = nullptr;
    AVFilterContext *sink = nullptr;
    if (upmix) {
        graph.reset(avfilter_graph_alloc());
        const auto *abuffer = avfilter_get_by_name("abuffer");
        const auto *abuffersink = avfilter_get_by_name("abuffersink");
        if (!graph || !abuffer || !abuffersink || !avfilter_get_by_name("surround")) {
            error = "FFmpeg was built without the surround filter";
            return false;
        }
        graph->nb_threads = 1;
        const char *sample_fmt = av_get_sample_fmt_name(dec->sample_fmt);
        if (!sample_fmt || dec->sample_rate <= 0) {
            error = "Unknown stereo input format";
            return false;
        }
        const std::string rate = std::to_string(dec->sample_rate);
        const std::string args = "time_base=1/" + rate + ":sample_rate=" + rate +
                                 ":channel_layout=stereo:sample_fmt=" + sample_fmt;
        // surround emits the overlap with a 2048-sample delay for this fixed window.
        // Feed an equal tail and discard the delay. Keep limiter auto gain disabled.
        const char *chain = "apad=pad_len=2048,"
                            "surround=chl_in=stereo:chl_out=5.1:win_size=4096:overlap=0.5:"
                            "lfe_low=60:lfe_high=120:level_out=0.78,"
                            "atrim=start_sample=2048,alimiter=limit=0.95:level=0:latency=1";
        status = avfilter_graph_create_filter(&source, abuffer, "source", args.c_str(), nullptr, graph.get());
        if (status >= 0) status = avfilter_graph_create_filter(&sink, abuffersink, "sink", nullptr, nullptr, graph.get());
        AVFilterInOut *inputs = nullptr;
        AVFilterInOut *outputs = nullptr;
        if (status >= 0) status = avfilter_graph_parse2(graph.get(), chain, &inputs, &outputs);
        if (status >= 0 && inputs && outputs) {
            status = avfilter_link(source, 0, inputs->filter_ctx, inputs->pad_idx);
            if (status >= 0) status = avfilter_link(outputs->filter_ctx, outputs->pad_idx, sink, 0);
        } else if (status >= 0) {
            status = AVERROR(EINVAL);
        }
        avfilter_inout_free(&inputs);
        avfilter_inout_free(&outputs);
        if (status >= 0) status = avfilter_graph_config(graph.get(), nullptr);
        if (status < 0 || av_channel_layout_compare(&enc->ch_layout, &sink->inputs[0]->ch_layout) != 0) {
            error = "Cannot initialize stereo-to-5.1 filter: " + av_message(status);
            return false;
        }
    }
    AVFilterLink *filtered_link = upmix ? sink->inputs[0] : nullptr;
    SwrContext *swr_raw = nullptr;
    status = swr_alloc_set_opts2(&swr_raw, &enc->ch_layout, enc->sample_fmt, enc->sample_rate,
                                 filtered_link ? &filtered_link->ch_layout : &dec->ch_layout,
                                 filtered_link ? static_cast<AVSampleFormat>(filtered_link->format) : dec->sample_fmt,
                                 filtered_link ? filtered_link->sample_rate : dec->sample_rate, 0, nullptr);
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
    else if (in_stream && in_stream->duration > 0 && in_stream->time_base.den > 0)
        total_seconds = static_cast<double>(in_stream->duration) * av_q2d(in_stream->time_base);
    const int64_t file_size = input->pb ? avio_size(input->pb) : -1;
    if (total_seconds <= 0 && file_size > 0 && in_stream && in_stream->codecpar) {
        const AVCodecParameters *par = in_stream->codecpar;
        const int channels = par->ch_layout.nb_channels > 0 ? par->ch_layout.nb_channels : 2;
        int bits = par->bits_per_coded_sample > 0 ? par->bits_per_coded_sample : par->bits_per_raw_sample;
        if (bits <= 0) bits = 16;
        if (par->sample_rate > 0 && channels > 0 && bits > 0) {
            const double bytes_per_sec = static_cast<double>(par->sample_rate) * channels * (bits / 8.0);
            if (bytes_per_sec > 0) total_seconds = static_cast<double>(file_size) / bytes_per_sec;
        }
    }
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

    FramePtr filtered(upmix ? av_frame_alloc() : nullptr);
    if (upmix && !filtered) {
        error = "Cannot allocate surround frame";
        return false;
    }
    int64_t input_samples = 0;
    int64_t output_samples = 0;
    auto convert = [&](AVFrame *frame) {
        if (!upmix) return convert_decoded(frame);
        if (frame) {
            frame->pts = input_samples;
            input_samples += frame->nb_samples;
            if (frame->ch_layout.order == AV_CHANNEL_ORDER_UNSPEC) {
                av_channel_layout_default(&frame->ch_layout, 2);
            }
        }
        int code = av_buffersrc_add_frame_flags(source, frame, AV_BUFFERSRC_FLAG_KEEP_REF);
        if (code >= 0) {
            while ((code = av_buffersink_get_frame(sink, filtered.get())) >= 0) {
                output_samples += filtered->nb_samples;
                if (!convert_decoded(filtered.get())) return false;
                av_frame_unref(filtered.get());
            }
            if (code == AVERROR_EOF || (frame && code == AVERROR(EAGAIN))) {
                return frame || convert_decoded(nullptr);
            }
        }
        error = "Surround processing failed: " + av_message(code);
        return false;
    };

    auto drain_decoder = [&] {
        while ((status = avcodec_receive_frame(dec.get(), decoded.get())) >= 0) {
            if (!convert(decoded.get())) return false;
            av_frame_unref(decoded.get());
        }
        if (upmix && status != AVERROR(EAGAIN) && status != AVERROR_EOF) {
            error = "Upmix audio decode failed: " + av_message(status);
            return false;
        }
        return true;
    };
    for (;;) {
        if (cancel && cancel()) {
            error = "cancelled";
            return false;
        }
        const int read_status = read_frame(input.get(), in_packet.get(), error);
        if (read_status == 0) break;
        if (read_status < 0) return false;
        if (in_packet->stream_index != in_index) {
            av_packet_unref(in_packet.get());
            continue;
        }
        const int64_t packet_pos = in_packet->pos;
        status = avcodec_send_packet(dec.get(), in_packet.get());
        av_packet_unref(in_packet.get());
        if (status < 0) {
            error = "WAV decode send failed: " + av_message(status);
            return false;
        }
        if (!drain_decoder()) return false;
        if (total_seconds > 0 && enc->sample_rate > 0) {
            report((static_cast<double>(next_pts) / enc->sample_rate) / total_seconds);
        } else if (file_size > 0 && packet_pos >= 0) {
            report(static_cast<double>(packet_pos) / static_cast<double>(file_size));
        }
    }
    status = avcodec_send_packet(dec.get(), nullptr);
    if (upmix && status < 0 && status != AVERROR_EOF) {
        error = "Upmix audio flush failed: " + av_message(status);
        return false;
    }
    if (!drain_decoder() || !convert(nullptr)) return false;
    if (upmix && (input_samples == 0 || input_samples != output_samples || enc->ch_layout.nb_channels != 6)) {
        error = "Upmix failed channel-count or sample-count validation";
        return false;
    }
    report(1);
    status = av_write_trailer(output.get());
    if (status < 0) {
        error = "Cannot finish encoded file: " + av_message(status);
        return false;
    }
    return true;
}

bool stream_fits_muxer(const AVOutputFormat *ofmt, const AVCodecParameters *codec, std::string &reason) {
    if (!codec) {
        reason = "missing";
        return false;
    }
    if (codec->codec_type != AVMEDIA_TYPE_VIDEO && codec->codec_type != AVMEDIA_TYPE_AUDIO &&
        codec->codec_type != AVMEDIA_TYPE_SUBTITLE && codec->codec_type != AVMEDIA_TYPE_ATTACHMENT) {
        reason = codec->codec_type == AVMEDIA_TYPE_DATA ? "data" : "unsupported_type";
        return false;
    }
    if (codec->codec_id == AV_CODEC_ID_NONE) {
        reason = "unknown_codec";
        return false;
    }
    if (!ofmt) return true;
    if (avformat_query_codec(ofmt, codec->codec_id, FF_COMPLIANCE_NORMAL) == 0) {
        const AVCodecDescriptor *desc = avcodec_descriptor_get(codec->codec_id);
        reason = desc && desc->name ? desc->name : "unsupported_codec";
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
    std::string title;
    bool stamp_language = false;
    double start_seconds = 0;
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
           bool clean_titles, bool skip_attachments, std::vector<std::string> &preservation, std::string &error,
           const std::function<void(double)> &progress = {}, const std::vector<int> *keep_ref_audio = nullptr,
           const std::vector<TrackStamp> *ref_stamps = nullptr) {
    std::vector<CopyInput> inputs;
    CopyInput ref;
    if (!open_input(reference, ref.ctx, error)) return false;
    inputs.push_back(std::move(ref));
    for (const auto &track : audio_files) {
        CopyInput item;
        item.language = track.language;
        item.title = track.title;
        item.start_seconds = track.start_seconds;
        item.stamp_language = true;
        if (!open_input(track.path, item.ctx, error)) return false;
        inputs.push_back(std::move(item));
    }
    for (const auto &track : sub_files) {
        CopyInput item;
        item.language = track.language;
        item.title = track.title;
        item.start_seconds = track.start_seconds;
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
            } else if (type == AVMEDIA_TYPE_AUDIO && keep_ref_audio &&
                       std::find(keep_ref_audio->begin(), keep_ref_audio->end(), static_cast<int>(i)) ==
                           keep_ref_audio->end()) {
                continue;
            } else if (skip_attachments && type == AVMEDIA_TYPE_ATTACHMENT) {
                preservation.push_back("attachment_dropped:" + std::to_string(i));
                continue;
            }
            std::string skip_reason;
            if (!stream_fits_muxer(output->oformat, in_stream->codecpar, skip_reason)) {
                preservation.push_back("stream_dropped:" + std::to_string(static_cast<int>(i)) + ":" + skip_reason);
                continue;
            }
            AVStream *out_stream = avformat_new_stream(output.get(), nullptr);
            if (!out_stream || !copy_stream_params(in_stream, out_stream, clean_titles)) {
                error = "Cannot copy stream parameters";
                return false;
            }
            if (file == 0 && type == AVMEDIA_TYPE_AUDIO && ref_stamps) {
                for (const auto &stamp : *ref_stamps) {
                    if (stamp.index != static_cast<int>(i)) continue;
                    if (stamp.stamp_language) {
                        av_dict_set(&out_stream->metadata, "language",
                                    stamp.language.empty() ? "und" : stamp.language.c_str(), 0);
                    }
                    if (stamp.stamp_title && !clean_titles) {
                        if (stamp.title.empty()) av_dict_set(&out_stream->metadata, "title", nullptr, 0);
                        else av_dict_set(&out_stream->metadata, "title", stamp.title.c_str(), 0);
                    }
                }
            }
            if (file > 0 && type == AVMEDIA_TYPE_AUDIO) {
                // The reference already carries the default audio. Marking the
                // added track default as well leaves players with two defaults
                // and often a silent "second" track.
                out_stream->disposition &= ~AV_DISPOSITION_DEFAULT;
            }
            if (item.stamp_language && !item.language.empty()) {
                av_dict_set(&out_stream->metadata, "language", item.language.c_str(), 0);
                if (type == AVMEDIA_TYPE_SUBTITLE) out_stream->disposition |= AV_DISPOSITION_DEFAULT;
            }
            if (item.stamp_language && !item.title.empty() && !clean_titles) {
                av_dict_set(&out_stream->metadata, "title", item.title.c_str(), 0);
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
    MuxLogGuard header_logs;
    status = avformat_write_header(output.get(), nullptr);
    if (status < 0) {
        error = "Mux header failed: " + av_message(status);
        if (!g_mux_av_errors.empty()) error.append(" | ").append(g_mux_av_errors);
        return false;
    }

    std::vector<PacketPtr> queued;
    queued.reserve(inputs.size());
    std::vector<char> alive(inputs.size(), 0);
    for (size_t file = 0; file < inputs.size(); ++file) {
        PacketPtr pkt(av_packet_alloc());
        if (!pkt) {
            error = "Cannot allocate packet";
            return false;
        }
        queued.push_back(std::move(pkt));
    }
    std::vector<double> sizes;
    double total_size = 0;
    if (progress) {
        for (const auto &item : inputs) {
            const double size = item.ctx->pb ? static_cast<double>(avio_size(item.ctx->pb)) : 0;
            sizes.push_back(std::max(1.0, size));
            total_size += sizes.back();
        }
    }

    auto load_mapped = [&](size_t file) -> int {
        auto &item = inputs[file];
        AVPacket *packet = queued[file].get();
        av_packet_unref(packet);
        for (;;) {
            const int read_status = read_frame(item.ctx.get(), packet, error);
            if (read_status == 0) {
                alive[file] = 0;
                return 0;
            }
            if (read_status < 0) return -1;
            const int in_index = packet->stream_index;
            if (in_index < 0 || in_index >= static_cast<int>(item.map.size()) || item.map[in_index] < 0) {
                av_packet_unref(packet);
                continue;
            }
            AVStream *in_stream = item.ctx->streams[in_index];
            AVStream *out_stream = output->streams[item.map[in_index]];
            av_packet_rescale_ts(packet, in_stream->time_base, out_stream->time_base);
            if (item.start_seconds != 0) {
                const auto offset =
                    static_cast<int64_t>(std::llround(item.start_seconds / av_q2d(out_stream->time_base)));
                if (packet->pts != AV_NOPTS_VALUE) packet->pts += offset;
                if (packet->dts != AV_NOPTS_VALUE) packet->dts += offset;
            }
            packet->stream_index = out_stream->index;
            packet->pos = -1;
            alive[file] = 1;
            return 1;
        }
    };

    for (size_t file = 0; file < inputs.size(); ++file) {
        if (load_mapped(file) < 0) return false;
    }

    auto order_ts = [&](size_t file) -> int64_t {
        const AVPacket *packet = queued[file].get();
        const int64_t ts = packet->dts != AV_NOPTS_VALUE ? packet->dts
                           : packet->pts != AV_NOPTS_VALUE ? packet->pts
                                                           : AV_NOPTS_VALUE;
        if (ts == AV_NOPTS_VALUE) return std::numeric_limits<int64_t>::max() / 4;
        const int out_index = packet->stream_index;
        if (out_index < 0 || out_index >= static_cast<int>(output->nb_streams)) return ts;
        return av_rescale_q(ts, output->streams[out_index]->time_base, AV_TIME_BASE_Q);
    };

    while (true) {
        int best = -1;
        int64_t best_ts = std::numeric_limits<int64_t>::max();
        for (size_t file = 0; file < inputs.size(); ++file) {
            if (!alive[file]) continue;
            const int64_t ts = order_ts(file);
            if (best < 0 || ts < best_ts) {
                best = static_cast<int>(file);
                best_ts = ts;
            }
        }
        if (best < 0) break;
        if (progress && total_size > 0) {
            double now = 0;
            for (size_t file = 0; file < inputs.size(); ++file) {
                if (!inputs[file].ctx->pb || sizes[file] <= 1) {
                    now += alive[file] ? 0.0 : sizes[file];
                    continue;
                }
                const double pos = static_cast<double>(avio_tell(inputs[file].ctx->pb));
                now += std::min(sizes[file], std::max(0.0, pos));
            }
            progress(now / total_size);
        }
        status = av_interleaved_write_frame(output.get(), queued[static_cast<size_t>(best)].get());
        if (status < 0) {
            error = "Mux write failed: " + av_message(status);
            return false;
        }
        if (load_mapped(static_cast<size_t>(best)) < 0) return false;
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
                 std::string &error, const std::function<void(double)> &progress) {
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
    const double size = progress && input->pb ? static_cast<double>(avio_size(input->pb)) : 0;
    for (;;) {
        const int read_status = read_frame(input.get(), packet.get(), error);
        if (read_status == 0) break;
        if (read_status < 0) return false;
        if (progress && size > 0 && packet->pos >= 0) progress(packet->pos / size);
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

bool is_5_1_audio(const json &stream, const std::string &codec) {
    if (stream.value("type", "") != "audio") return false;
    if (stream.value("codec", "") != codec) return false;
    if (stream.value("channels", 0) != 6) return false;
    const auto layout = stream.value("channelLayout", std::string());
    if (layout.empty() || layout == "6 channels") return true;
    return layout == "5.1" || layout == "5.1(side)" || layout == "5.1(back)" || layout.compare(0, 3, "5.1") == 0;
}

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
        char layout[128] = {};
        if (codec->ch_layout.order != AV_CHANNEL_ORDER_UNSPEC)
            av_channel_layout_describe(&codec->ch_layout, layout, sizeof(layout));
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
                     {"channelLayout", layout},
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
        if (request.progress && !encoded.empty()) request.progress("encode_audio", 0);
        size_t index = 0;
        for (auto &track : encoded) {
            const std::string temp = track.path + ext;
            temps.push_back(temp);
            remove_file(temp);
            std::string error;
            if (!encode_wav(track.path, temp, codec_id, bitrate, error, [&](double fraction) {
                    if (request.progress) request.progress("encode_audio", (index + fraction) / encoded.size());
                })) {
                cleanup_temps();
                result.error_code = "encode_failed";
                result.error = error;
                return result;
            }
            track.path = temp;
            ++index;
        }
    }

    if (!request.upmix.empty()) {
        const std::string codec_name = lower(request.upmix_codec);
        AVCodecID id = AV_CODEC_ID_NONE;
        if (codec_name == "aac") id = AV_CODEC_ID_AAC;
        if (codec_name == "ac3") id = AV_CODEC_ID_AC3;
        if (codec_name == "eac3") id = AV_CODEC_ID_EAC3;
        if (codec_name == "flac") id = AV_CODEC_ID_FLAC;
        const auto *format = av_guess_format(muxer_name(request.output), request.output.c_str(), nullptr);
        if (id == AV_CODEC_ID_NONE || !format || (is_mp4_family(request.output) && id == AV_CODEC_ID_FLAC) ||
            avformat_query_codec(format, id, FF_COMPLIANCE_NORMAL) <= 0 || !avcodec_find_encoder(id) ||
            (id != AV_CODEC_ID_FLAC && (request.upmix_bitrate < 192 || request.upmix_bitrate > 640))) {
            cleanup_temps();
            result.error_code = "invalid_upmix";
            result.error = "Upmix codec or bitrate is unsupported by the build or output container";
            return result;
        }
        for (size_t i = 0; i < request.upmix.size(); ++i) {
            const auto &track = request.upmix[i];
            std::string temp = request.upmix_work_dir + "/upmix-" + std::to_string(i) + ".mka";
            temps.push_back(temp);
            if (request.progress) request.progress("upmix_audio", static_cast<double>(i) / request.upmix.size());
            if (!encode_wav(track.source.path, temp, id,
                            id == AV_CODEC_ID_FLAC ? 0 : request.upmix_bitrate * 1000,
                            result.error, [&](double fraction) {
                                if (request.progress) request.progress("upmix_audio", (i + fraction) / request.upmix.size());
                            }, &track, request.cancel)) {
                cleanup_temps();
                result.error_code = result.error == "cancelled" ? "cancelled" : "upmix_failed";
                return result;
            }
            auto added = track.source;
            added.path = std::move(temp);
            encoded.push_back(std::move(added));
        }
    }
    if (request.cancel && request.cancel()) {
        cleanup_temps();
        result.error_code = result.error = "cancelled";
        return result;
    }

    const std::string staging = staging_path(request.output);
    remove_file(staging);
    if (request.progress) request.progress("mux_streams", 0);
    std::function<void(double)> remux_progress;
    if (request.progress) {
        remux_progress = [&](double fraction) { request.progress("mux_streams", fraction); };
    }
    auto run_remux = [&](bool skip_attachments) {
        std::string error;
        const std::vector<int> *keep_ref =
            request.filter_reference_audio ? &request.keep_reference_audio : nullptr;
        const bool ok = remux(request.reference, encoded, request.subtitles, staging, request.output,
                              request.clean_track_names, skip_attachments, result.preservation, error, remux_progress,
                              keep_ref, &request.reference_stamps);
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
                                 request.clean_track_names, false, result.preservation, error, {}, nullptr,
                                 &request.reference_stamps);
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

    if (request.progress) request.progress("publish", 0);
    result.inventory = inspect_media(staging);
    if (!request.upmix.empty()) {
        size_t verified = 0;
        const auto &streams = result.inventory["streams"];
        const std::string want = lower(request.upmix_codec);
        std::string last_audio;
        for (auto it = streams.rbegin(); it != streams.rend() && verified < request.upmix.size(); ++it) {
            if (it->value("type", "") != "audio") continue;
            last_audio = it->value("codec", std::string()) + " " +
                         std::to_string(it->value("channels", 0)) + "ch " +
                         it->value("channelLayout", std::string());
            if (!is_5_1_audio(*it, want)) break;
            ++verified;
        }
        if (verified != request.upmix.size()) {
            remove_file(staging);
            cleanup_temps();
            result.error_code = "upmix_validation_failed";
            result.error = "Could not verify all 5.1 tracks in the staged output (found " +
                           std::to_string(verified) + " of " + std::to_string(request.upmix.size()) +
                           (last_audio.empty() ? ")" : "; last audio=" + last_audio + ")");
            return result;
        }
    }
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
        const int start = std::strcmp(type, "audio") == 0 && request.retained_reference_audio_count >= 0
                              ? request.retained_reference_audio_count : static_cast<int>(ref_streams.size());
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
            if (!extract_one(request.output_video, stream["index"].get<int>(), dest, lang, error, [&](double fraction) {
                    if (request.progress) {
                        request.progress((result.files.size() + fraction) / (request.audio_count + request.subtitle_count));
                    }
                })) {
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

std::string g_av_errors;

void preview_log_callback(void *ptr, int level, const char *fmt, va_list vl) {
    if (level > AV_LOG_ERROR) return;
    char line[1024];
    int print_prefix = 1;
    av_log_format_line(ptr, level, fmt, vl, line, sizeof(line), &print_prefix);
    g_av_errors.append(line);
}

struct AvLogGuard {
    AvLogGuard() {
        g_av_errors.clear();
        av_log_set_callback(preview_log_callback);
        av_log_set_level(AV_LOG_ERROR);
    }
    ~AvLogGuard() { av_log_set_callback(av_log_default_callback); }
};

std::string mux_write_error(int status, const std::string &prefix) {
    std::string error = prefix + av_message(status);
    if (!g_av_errors.empty()) {
        error.append(" | ");
        error.append(g_av_errors);
        g_av_errors.clear();
    }
    return error;
}

struct PreviewMuxState {
    int64_t last_dts = AV_NOPTS_VALUE;
};

int64_t packet_ts_or(int64_t primary, int64_t fallback) {
    return primary != AV_NOPTS_VALUE ? primary : fallback;
}

int64_t stamp_packet(AVPacket *packet, int64_t in_base, AVRational in_tb, AVRational out_tb, int64_t clip_start,
                     PreviewMuxState &ts) {
    int64_t dts = packet_ts_or(packet->dts, packet->pts);
    int64_t pts = packet_ts_or(packet->pts, packet->dts);
    if (dts == AV_NOPTS_VALUE && pts == AV_NOPTS_VALUE) return AV_NOPTS_VALUE;
    if (dts == AV_NOPTS_VALUE) dts = pts;
    if (pts == AV_NOPTS_VALUE) pts = dts;
    if (in_base == AV_NOPTS_VALUE) in_base = dts < pts ? dts : pts;
    int64_t rel_dts = dts - in_base;
    int64_t rel_pts = pts - in_base;
    if (rel_dts < 0) {
        rel_pts -= rel_dts;
        rel_dts = 0;
    }
    int64_t out_dts = av_rescale_q(rel_dts, in_tb, out_tb) + clip_start;
    int64_t out_pts = av_rescale_q(rel_pts, in_tb, out_tb) + clip_start;
    if (ts.last_dts != AV_NOPTS_VALUE && out_dts <= ts.last_dts) {
        const int64_t shift = ts.last_dts + 1 - out_dts;
        out_dts += shift;
        out_pts += shift;
    }
    if (out_pts < out_dts) out_pts = out_dts;
    if (packet->duration < 0 || packet->duration > INT_MAX) {
        packet->duration = 0;
    } else if (packet->duration > 0) {
        packet->duration = av_rescale_q(packet->duration, in_tb, out_tb);
        if (packet->duration <= 0) packet->duration = 1;
        if (packet->duration > INT_MAX) packet->duration = 0;
    }
    packet->dts = out_dts;
    packet->pts = out_pts;
    ts.last_dts = out_dts;
    return out_dts;
}

bool copy_video_clip(AVFormatContext *from, int in_index, AVFormatContext *out_ctx, AVStream *to, double origin,
                     double duration, int64_t clip_start, PreviewMuxState &ts, const std::string &job_id,
                     std::string &error) {
    AVStream *origin_st = from->streams[in_index];
    const int64_t seek_ts = static_cast<int64_t>(std::llround(origin / av_q2d(origin_st->time_base)));
    if (av_seek_frame(from, in_index, seek_ts, AVSEEK_FLAG_BACKWARD) < 0) {
        av_seek_frame(from, -1, static_cast<int64_t>(origin * AV_TIME_BASE), AVSEEK_FLAG_BACKWARD);
    }
    PacketPtr reader(av_packet_alloc());
    if (!reader) {
        error = "Cannot allocate packet";
        return false;
    }
    const double end = origin + duration;
    bool started = false;
    std::vector<PacketPtr> packets;
    int64_t min_ts = INT64_MAX;
    for (;;) {
        const int read_status = read_frame(from, reader.get(), error);
        if (read_status == 0) break;
        if (read_status < 0) return false;
        if (reader->stream_index != in_index) {
            av_packet_unref(reader.get());
            continue;
        }
        const int64_t in_ts = packet_ts_or(reader->pts, reader->dts);
        const double t = packet_time(origin_st, in_ts);
        if (!started) {
            if (!(reader->flags & AV_PKT_FLAG_KEY)) {
                av_packet_unref(reader.get());
                continue;
            }
            started = true;
        }
        if (started && t >= end + 0.25) {
            av_packet_unref(reader.get());
            break;
        }
        AVPacket *cloned = av_packet_clone(reader.get());
        av_packet_unref(reader.get());
        if (!cloned) {
            error = "Cannot clone preview packet";
            return false;
        }
        packets.emplace_back(cloned);
        const int64_t dts = packet_ts_or(cloned->dts, cloned->pts);
        const int64_t pts = packet_ts_or(cloned->pts, cloned->dts);
        if (dts != AV_NOPTS_VALUE) min_ts = std::min(min_ts, dts);
        if (pts != AV_NOPTS_VALUE) min_ts = std::min(min_ts, pts);
    }
    if (packets.empty()) return true;
    const int64_t in_base = min_ts == INT64_MAX ? 0 : min_ts;
    for (auto &packet : packets) {
        if (stamp_packet(packet.get(), in_base, origin_st->time_base, to->time_base, clip_start, ts) == AV_NOPTS_VALUE) {
            continue;
        }
        packet->stream_index = to->index;
        packet->pos = -1;
        const int status = av_interleaved_write_frame(out_ctx, packet.get());
        if (status < 0) {
            error = mux_write_error(status, "Preview write failed: ");
            audioswitch::diag::ffmpeg("av_interleaved_write_frame", status, error, {}, job_id);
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
    AvLogGuard av_logs;
    const auto started = std::chrono::steady_clock::now();
    auto elapsed_ms = [&] {
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
    };
    PreviewResult result;
    result.output = request.output;
    auto fail = [&](const char *code, const std::string &message, const char *stage, json extra = json::object()) {
        result.error_code = code;
        result.error = message;
        extra["errorCode"] = code;
        extra["input"] = request.path;
        extra["output"] = request.output;
        extra["audio"] = request.audio;
        extra["audioStream"] = request.audio_stream;
        extra["durationMs"] = elapsed_ms();
        audioswitch::diag::emit(audioswitch::diag::Level::Error, "preview", stage, message, extra, request.job_id,
                                request.batch_id);
        return result;
    };
    if (request.path.empty() || request.output.empty()) {
        return fail("invalid_request", "Source and output paths are required", "prepare");
    }
    audioswitch::diag::emit(audioswitch::diag::Level::Info, "preview", "start", "Preview generation started",
                            {{"input", request.path},
                             {"output", request.output},
                             {"audio", request.audio},
                             {"audioStream", request.audio_stream},
                             {"subtitle", request.subtitle},
                             {"speechStart", request.speech_start},
                             {"speechEnd", request.speech_end},
                             {"dbThreshold", request.db_threshold},
                             {"mapAudio", request.map_audio}},
                            request.job_id, request.batch_id);
    const std::string audio_source = request.audio.empty() ? request.path : request.audio;
    FormatPtr video_in;
    std::string error;
    if (!open_input(request.path, video_in, error, request.job_id)) {
        return fail("open_failed", error, "open");
    }
    int video = first_stream(video_in.get(), AVMEDIA_TYPE_VIDEO);
    if (video < 0) {
        return fail("no_media", "No video stream to preview", "open");
    }
    const auto *vpar = video_in->streams[video]->codecpar;
    const bool remux_ok = audioswitch::hw::video_can_remux(vpar->codec_id, vpar->profile, vpar->format,
                                                            vpar->bits_per_raw_sample);
    std::string proxy_video;
    if (!remux_ok) {
        if (!audioswitch::hw::global_prefs().preview) {
            const char *codec_name = avcodec_get_name(vpar->codec_id);
            return fail("unsupported_preview", "Preview needs H.264, MPEG-4 or MJPEG video", "open",
                        {{"videoCodec", codec_name ? codec_name : ""}});
        }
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
    audioswitch::diag::emit(audioswitch::diag::Level::Debug, "preview", "select", "Preview clips selected",
                            {{"clipCount", selected.clips.size()},
                             {"cueCount", select.cues.size()},
                             {"duration", duration},
                             {"subtitle", subtitle_path}},
                            request.job_id, request.batch_id);

    if (!remux_ok) {
        proxy_video = request.output + ".as-preview.video.mp4";
        std::string proxy_error;
        write_preview_progress(request.output, 3, "encode");
        if (!audioswitch::hw::proxy_preview_video(
                request.path, selected.clips, proxy_video, proxy_error, [&](double fraction) {
                    write_preview_progress(request.output, 3.0 + fraction * 50.0, "encode");
                })) {
            return fail("unsupported_preview",
                        proxy_error.empty() ? "Não foi possível gerar o preview deste vídeo neste computador"
                                            : proxy_error,
                        "encode", {{"encoder", audioswitch::hw::preview_encoder_name()}});
        }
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
        if (!proxy_video.empty()) remove_file(proxy_video);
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
            return fail("preview_failed", extracted.error.empty() ? "Cannot extract preview audio" : extracted.error,
                        "extract");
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
        return fail("preview_failed", "Preview audio is empty", "extract");
    }
    std::string write_error;
    if (!audio::write_wav(wav, joined, write_error)) {
        cleanup();
        return fail("preview_failed", write_error, "extract");
    }
    write_preview_progress(request.output, 55, "encode");
    if (!encode_wav(wav, aac, AV_CODEC_ID_AAC, 192000, error, [&](double fraction) {
            write_preview_progress(request.output, 55.0 + fraction * 30.0, "encode");
        })) {
        cleanup();
        return fail("preview_failed", error.empty() ? "Cannot encode preview AAC" : error, "encode");
    }
    remove_file(wav);

    FormatPtr audio_in;
    if (!open_input(aac, audio_in, error, request.job_id)) {
        cleanup();
        return fail("preview_failed", error, "encode");
    }
    const int audio = first_stream(audio_in.get(), AVMEDIA_TYPE_AUDIO);
    if (audio < 0) {
        cleanup();
        return fail("no_media", "Encoded preview has no audio", "encode");
    }

    remove_file(tmp);
    AVFormatContext *raw_out = nullptr;
    if (!proxy_video.empty()) {
        video_in.reset();
        if (!open_input(proxy_video, video_in, error, request.job_id)) {
            cleanup();
            return fail("open_failed", error, "open");
        }
        video = first_stream(video_in.get(), AVMEDIA_TYPE_VIDEO);
        if (video < 0) {
            cleanup();
            return fail("no_media", "No video stream to preview", "open");
        }
    }
    int status = avformat_alloc_output_context2(&raw_out, nullptr, "mp4", tmp.c_str());
    if (status < 0 || !raw_out) {
        cleanup();
        audioswitch::diag::ffmpeg("avformat_alloc_output_context2", status, "Cannot allocate MP4 preview", tmp,
                                  request.job_id);
        return fail("mux_failed", "Cannot allocate MP4 preview: " + av_message(status), "mux");
    }
    OutputPtr out(raw_out);
    auto abort_mux = [&] {
        out.reset();
        cleanup();
    };
    AVStream *video_out = avformat_new_stream(out.get(), nullptr);
    AVStream *audio_out = avformat_new_stream(out.get(), nullptr);
    if (!video_out || !audio_out || !copy_stream_params(video_in->streams[video], video_out, true) ||
        !copy_stream_params(audio_in->streams[audio], audio_out, true)) {
        abort_mux();
        return fail("mux_failed", "Cannot copy preview streams", "mux");
    }
    if (video_out->codecpar->codec_id == AV_CODEC_ID_H264 && video_out->codecpar->codec_tag == 0) {
        video_out->codecpar->codec_tag = MKTAG('a', 'v', 'c', '1');
    }
    if (video_in->streams[video]->time_base.num && video_in->streams[video]->time_base.den) {
        video_out->time_base = video_in->streams[video]->time_base;
    }
    audio_out->time_base = audio_in->streams[audio]->time_base.num ? audio_in->streams[audio]->time_base
                                                                  : AVRational{1, 48000};
    out->avoid_negative_ts = AVFMT_AVOID_NEG_TS_MAKE_ZERO;
    if (!(out->oformat->flags & AVFMT_NOFILE)) {
        status = avio_open(&out->pb, tmp.c_str(), AVIO_FLAG_WRITE);
        if (status < 0) {
            abort_mux();
            audioswitch::diag::ffmpeg("avio_open", status, "Cannot create preview file", tmp, request.job_id);
            return fail("mux_failed", "Cannot create preview file: " + av_message(status), "mux");
        }
    }
    AVDictionary *opts = nullptr;
    av_dict_set(&opts, "movflags", "faststart", 0);
    av_dict_set(&opts, "avoid_negative_ts", "make_zero", 0);
    status = avformat_write_header(out.get(), &opts);
    av_dict_free(&opts);
    if (status < 0) {
        abort_mux();
        audioswitch::diag::ffmpeg("avformat_write_header", status, "Preview header failed", tmp, request.job_id);
        return fail("mux_failed", "Preview header failed: " + av_message(status), "mux");
    }
    write_preview_progress(request.output, 85, "mux");
    PreviewMuxState video_ts;
    double timeline = 0;
    if (!proxy_video.empty()) {
        double proxy_duration = 0;
        for (const auto &clip : selected.clips) proxy_duration += clip.duration;
        if (!copy_video_clip(video_in.get(), video, out.get(), video_out, 0, proxy_duration, 0, video_ts, request.job_id,
                             error)) {
            abort_mux();
            return fail("mux_failed", error, "mux");
        }
        if (video_ts.last_dts != AV_NOPTS_VALUE) {
            timeline = (video_ts.last_dts + 1) * av_q2d(video_out->time_base);
        } else {
            timeline = proxy_duration;
        }
        for (size_t i = 0; i < selected.clips.size(); ++i) {
            PreviewClip stored;
            stored.start = origins[i];
            stored.duration = selected.clips[i].duration;
            result.clips.push_back(stored);
        }
    } else {
        for (size_t i = 0; i < selected.clips.size(); ++i) {
            const int64_t clip_start = video_ts.last_dts == AV_NOPTS_VALUE ? 0 : video_ts.last_dts + 1;
            if (!copy_video_clip(video_in.get(), video, out.get(), video_out, origins[i], selected.clips[i].duration,
                                 clip_start, video_ts, request.job_id, error)) {
                abort_mux();
                return fail("mux_failed", error, "mux");
            }
            PreviewClip stored;
            stored.start = origins[i];
            stored.duration = selected.clips[i].duration;
            result.clips.push_back(stored);
            if (video_ts.last_dts != AV_NOPTS_VALUE) {
                timeline = (video_ts.last_dts + 1) * av_q2d(video_out->time_base);
            } else {
                timeline += selected.clips[i].duration;
            }
            write_preview_progress(request.output, 85.0 + 14.0 * static_cast<double>(i + 1) / selected.clips.size(),
                                   "mux");
        }
    }
    {
        PacketPtr packet(av_packet_alloc());
        if (!packet) {
            abort_mux();
            return fail("mux_failed", "Cannot allocate packet", "mux");
        }
        AVStream *origin = audio_in->streams[audio];
        PreviewMuxState audio_ts;
        for (;;) {
            const int read_status = read_frame(audio_in.get(), packet.get(), error);
            if (read_status == 0) break;
            if (read_status < 0) {
                abort_mux();
                return fail("mux_failed", error, "mux");
            }
            if (packet->stream_index != audio) {
                av_packet_unref(packet.get());
                continue;
            }
            av_packet_rescale_ts(packet.get(), origin->time_base, audio_out->time_base);
            if (stamp_packet(packet.get(), 0, audio_out->time_base, audio_out->time_base, 0, audio_ts) ==
                AV_NOPTS_VALUE) {
                av_packet_unref(packet.get());
                continue;
            }
            packet->stream_index = audio_out->index;
            packet->pos = -1;
            status = av_interleaved_write_frame(out.get(), packet.get());
            av_packet_unref(packet.get());
            if (status < 0) {
                abort_mux();
                error = mux_write_error(status, "Preview write failed: ");
                audioswitch::diag::ffmpeg("av_interleaved_write_frame", status, error, tmp, request.job_id);
                return fail("mux_failed", error, "mux");
            }
        }
    }
    status = av_write_trailer(out.get());
    if (status < 0) {
        abort_mux();
        audioswitch::diag::ffmpeg("av_write_trailer", status, "Preview trailer failed", tmp, request.job_id);
        return fail("mux_failed", "Preview trailer failed: " + av_message(status), "mux");
    }
    out.reset();
    audio_in.reset();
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
        return fail("preview_failed", "Cannot write preview sidecar", "mux");
    }
    PublishRequest publish_request;
    publish_request.staging = tmp;
    publish_request.destination = request.output;
    publish_request.overwrite = true;
    const auto published = publish(publish_request);
    if (!published.ok) {
        cleanup();
        return fail(published.error_code.empty() ? "preview_failed" : published.error_code.c_str(), published.error,
                    "mux");
    }
    PublishRequest sidecar_publish;
    sidecar_publish.staging = sidecar_tmp;
    sidecar_publish.destination = sidecar;
    sidecar_publish.overwrite = true;
    const auto sidecar_published = publish(sidecar_publish);
    if (!sidecar_published.ok) {
        remove_file(request.output);
        cleanup();
        return fail(sidecar_published.error_code.empty() ? "preview_failed" : sidecar_published.error_code.c_str(),
                    sidecar_published.error.empty() ? "Cannot publish preview sidecar" : sidecar_published.error,
                    "mux");
    }
    remove_file(wav);
    remove_file(aac);
    remove_file(request.output + ".progress");
    result.duration = timeline > 0 ? timeline : duration;
    result.ok = true;
    audioswitch::diag::emit(audioswitch::diag::Level::Info, "preview", "done", "Preview generated",
                            {{"output", result.output},
                             {"duration", result.duration},
                             {"clipCount", result.clips.size()},
                             {"audioCodec", result.audio_codec},
                             {"audioStream", result.audio_stream},
                             {"audioLanguage", result.audio_language},
                             {"durationMs", elapsed_ms()}},
                            request.job_id, request.batch_id);
    return result;
}

}  // namespace audioswitch::mux

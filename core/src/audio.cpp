#include "audio.hpp"

#include "ffmpeg_util.hpp"
#include "io_utf8.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>

extern "C" {
#include <libavutil/audio_fifo.h>
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
}

// Forca o linker a puxar o objeto do filtro atempo do avfilter estatico (MSVC /OPT:REF).
extern "C" const char ff_af_atempo;
volatile const void *audioswitch_keep_atempo = &ff_af_atempo;

namespace audioswitch::audio {
namespace {

using audioswitch::visual::ffutil::av_message;
using audioswitch::visual::ffutil::CodecPtr;
using audioswitch::visual::ffutil::FormatPtr;
using audioswitch::visual::ffutil::FramePtr;
using audioswitch::visual::ffutil::GraphPtr;
using audioswitch::visual::ffutil::PacketPtr;

struct SwrDeleter {
    void operator()(SwrContext *c) const { swr_free(&c); }
};
struct SubtitleDeleter {
    void operator()(AVCodecContext *c) const { avcodec_free_context(&c); }
};

int64_t sample_index(double seconds, int rate) {
    if (seconds <= 0 || rate <= 0) return 0;
    return std::max<int64_t>(0, std::llround(seconds * static_cast<double>(rate)));
}

Pcm slice_pcm(const Pcm &in, double start, double end) {
    Pcm out;
    out.rate = in.rate;
    out.channels = in.channels;
    const int64_t total = in.frames();
    int64_t a = std::max<int64_t>(0, sample_index(start, in.rate));
    int64_t b = std::max<int64_t>(a, sample_index(end, in.rate));
    if (b > total) b = total;
    out.samples.assign(in.samples.begin() + a * in.channels, in.samples.begin() + b * in.channels);
    return out;
}

Pcm silence(int rate, int channels, double seconds) {
    Pcm out;
    out.rate = rate;
    out.channels = channels;
    const int64_t frames = std::max<int64_t>(0, std::llround(seconds * rate));
    out.samples.assign(static_cast<size_t>(frames * channels), 0);
    return out;
}

void append_pcm(Pcm &dst, const Pcm &src) {
    dst.samples.insert(dst.samples.end(), src.samples.begin(), src.samples.end());
}

double pcm_duration(const Pcm &pcm) {
    return pcm.rate ? static_cast<double>(pcm.frames()) / pcm.rate : 0;
}

bool apply_atempo(const Pcm &in, double speed, Pcm &out, std::string &error,
                  const std::function<bool(double)> &progress = {}) {
    out.rate = in.rate;
    out.channels = in.channels;
    out.samples.clear();
    if (in.samples.empty()) return true;
    const AVFilter *abuffer = avfilter_get_by_name("abuffer");
    const AVFilter *abuffersink = avfilter_get_by_name("abuffersink");
    const AVFilter *atempo = avfilter_get_by_name("atempo");
    if (!abuffer || !abuffersink || !atempo) {
        error = "atempo filter is not available in this FFmpeg build";
        return false;
    }

    AVFilterGraph *raw_graph = avfilter_graph_alloc();
    if (!raw_graph) {
        error = "Cannot allocate filter graph";
        return false;
    }
    GraphPtr graph(raw_graph);

    char args[256];
    std::snprintf(args, sizeof(args),
                  "time_base=1/%d:sample_rate=%d:sample_fmt=s16:channel_layout=stereo", in.rate, in.rate);
    AVFilterContext *src = nullptr;
    int status = avfilter_graph_create_filter(&src, abuffer, "in", args, nullptr, graph.get());
    if (status < 0) {
        error = "Cannot create abuffer: " + av_message(status);
        return false;
    }
    AVFilterContext *sink = nullptr;
    status = avfilter_graph_create_filter(&sink, abuffersink, "out", nullptr, nullptr, graph.get());
    if (status < 0) {
        error = "Cannot create abuffersink: " + av_message(status);
        return false;
    }
    av_opt_set(sink, "sample_fmts", "s16", AV_OPT_SEARCH_CHILDREN);
    char rate_text[16];
    std::snprintf(rate_text, sizeof(rate_text), "%d", in.rate);
    av_opt_set(sink, "sample_rates", rate_text, AV_OPT_SEARCH_CHILDREN);
    av_opt_set(sink, "ch_layouts", "stereo", AV_OPT_SEARCH_CHILDREN);

    AVFilterInOut *outputs = avfilter_inout_alloc();
    AVFilterInOut *inputs = avfilter_inout_alloc();
    if (!outputs || !inputs) {
        avfilter_inout_free(&outputs);
        avfilter_inout_free(&inputs);
        error = "Cannot allocate filter endpoints";
        return false;
    }
    outputs->name = av_strdup("in");
    outputs->filter_ctx = src;
    outputs->pad_idx = 0;
    outputs->next = nullptr;
    inputs->name = av_strdup("out");
    inputs->filter_ctx = sink;
    inputs->pad_idx = 0;
    inputs->next = nullptr;
    char filter[64];
    std::snprintf(filter, sizeof(filter), "atempo=%.8f", speed);
    status = avfilter_graph_parse_ptr(graph.get(), filter, &inputs, &outputs, nullptr);
    avfilter_inout_free(&inputs);
    avfilter_inout_free(&outputs);
    if (status < 0) {
        error = "Cannot parse atempo graph: " + av_message(status);
        return false;
    }
    status = avfilter_graph_config(graph.get(), nullptr);
    if (status < 0) {
        error = "Cannot config atempo graph: " + av_message(status);
        return false;
    }

    FramePtr frame(av_frame_alloc());
    FramePtr filtered(av_frame_alloc());
    if (!frame || !filtered) {
        error = "Cannot allocate audio frame";
        return false;
    }

    const int ch = in.channels;
    const int64_t total = in.frames();
    const int block = 1024;
    int64_t sent = 0;
    auto pull = [&]() -> bool {
        while (true) {
            const int got = av_buffersink_get_frame(sink, filtered.get());
            if (got == AVERROR(EAGAIN) || got == AVERROR_EOF) return true;
            if (got < 0) {
                error = "Cannot pull atempo frame: " + av_message(got);
                return false;
            }
            const int n = filtered->nb_samples;
            const size_t before = out.samples.size();
            out.samples.resize(before + static_cast<size_t>(n * ch));
            if (av_sample_fmt_is_planar(static_cast<AVSampleFormat>(filtered->format))) {
                for (int i = 0; i < n; ++i) {
                    for (int c = 0; c < ch; ++c) {
                        const auto *plane = reinterpret_cast<const int16_t *>(filtered->extended_data[c]);
                        out.samples[before + static_cast<size_t>(i * ch + c)] = plane[i];
                    }
                }
            } else {
                std::memcpy(out.samples.data() + before, filtered->extended_data[0],
                            static_cast<size_t>(n * ch) * sizeof(int16_t));
            }
            av_frame_unref(filtered.get());
        }
    };

    while (sent < total) {
        const int n = static_cast<int>(std::min<int64_t>(block, total - sent));
        frame->nb_samples = n;
        frame->format = AV_SAMPLE_FMT_S16;
        frame->sample_rate = in.rate;
        av_channel_layout_default(&frame->ch_layout, ch);
        frame->pts = sent;
        status = av_frame_get_buffer(frame.get(), 0);
        if (status < 0) {
            error = "Cannot allocate atempo input: " + av_message(status);
            return false;
        }
        std::memcpy(frame->extended_data[0], in.samples.data() + sent * ch,
                    static_cast<size_t>(n * ch) * sizeof(int16_t));
        status = av_buffersrc_add_frame_flags(src, frame.get(), AV_BUFFERSRC_FLAG_KEEP_REF);
        av_frame_unref(frame.get());
        if (status < 0) {
            error = "Cannot push atempo input: " + av_message(status);
            return false;
        }
        if (!pull()) return false;
        sent += n;
        if (progress && !progress(static_cast<double>(sent) / total)) {
            error = "cancelled";
            return false;
        }
    }
    status = av_buffersrc_add_frame_flags(src, nullptr, 0);
    if (status < 0 && status != AVERROR_EOF) {
        error = "Cannot flush atempo: " + av_message(status);
        return false;
    }
    return pull();
}

Pcm fit_frames(const Pcm &in, int64_t want, bool &corrected) {
    Pcm out = in;
    if (want < 0) want = 0;
    const int64_t have = in.frames();
    corrected = have != want;
    if (want > have) {
        out.samples.insert(out.samples.end(), static_cast<size_t>((want - have) * in.channels), 0);
    } else if (want < have) {
        out.samples.resize(static_cast<size_t>(want * in.channels));
    }
    return out;
}

bool process_segment(const Pcm &foreign, const SegmentSpec &spec, int index, bool first, bool last,
                     double first_adjust_ms, double last_adjust_ms, int max_iterations,
                     double target_precision_ms, int64_t want_frames, SegmentReport &report, Pcm &out,
                     std::string &error, const std::function<bool(double)> &progress) {
    double start = spec.foreign_start;
    double end = spec.foreign_end;
    double prepend = 0;
    double append = 0;
    if (first && first_adjust_ms != 0) {
        const double adjust = first_adjust_ms / 1000.0;
        if (adjust < 0) start -= adjust;
        else prepend = adjust;
    }
    if (last && last_adjust_ms != 0) {
        const double adjust = last_adjust_ms / 1000.0;
        if (adjust < 0) end += adjust;
        else append = adjust;
    }
    const double base = end - start;
    const double foreign_duration = base + prepend + append;
    const double target = spec.ref_end - spec.ref_start;
    report.index = index;
    report.target = target;
    if (target <= 0 || base <= 0 || foreign_duration <= 0) {
        error = "Invalid segment duration";
        return false;
    }
    const int64_t want = want_frames >= 0 ? want_frames
                                          : std::max<int64_t>(0, std::llround(target * foreign.rate));
    double speed = clamp_atempo(foreign_duration / target);
    Pcm sliced = slice_pcm(foreign, start, end);
    if (prepend > 0) {
        Pcm padded = silence(foreign.rate, foreign.channels, prepend);
        append_pcm(padded, sliced);
        sliced = std::move(padded);
    }
    if (append > 0) append_pcm(sliced, silence(foreign.rate, foreign.channels, append));

    // Conteudo ja alinhado: copiar. atempo=1 ainda distorce transientes (WSOLA).
    if (std::fabs(speed - 1.0) <= 0.001 && std::llabs(sliced.frames() - want) <= std::max<int64_t>(2, foreign.rate / 500)) {
        out = fit_frames(sliced, want, report.corrected);
        report.iterations = 0;
        report.speed = 1.0;
        report.duration = pcm_duration(out);
        report.diff_ms = (report.duration - target) * 1000.0;
        if (progress) progress(1.0);
        return true;
    }

    Pcm best;
    double best_diff = 1e300;
    const double precision = target_precision_ms / 1000.0;
    for (int iter = 0; iter < max_iterations; ++iter) {
        Pcm processed;
        if (!apply_atempo(sliced, speed, processed, error, [&](double fraction) {
                return !progress || progress((iter + fraction) / max_iterations);
            })) return false;
        const double duration = pcm_duration(processed);
        const double diff = duration - target;
        report.iterations = iter + 1;
        report.speed = speed;
        report.duration = duration;
        report.diff_ms = diff * 1000.0;
        if (std::fabs(diff) < best_diff) {
            best_diff = std::fabs(diff);
            best = processed;
        }
        if (std::fabs(diff) <= precision) break;
        if (iter + 1 < max_iterations) speed = next_atempo(speed, duration, target);
    }
    out = fit_frames(best, want, report.corrected);
    report.duration = pcm_duration(out);
    report.diff_ms = (report.duration - target) * 1000.0;
    return true;
}

std::string language_of(const AVStream *stream) {
    auto *entry = av_dict_get(stream->metadata, "language", nullptr, 0);
    return entry ? std::string(entry->value) : std::string("und");
}

}  // namespace

bool atempo_range(const Pcm &in, double start, double end, double speed, Pcm &out, std::string &error) {
    const Pcm sliced = slice_pcm(in, start, end);
    return apply_atempo(sliced, clamp_atempo(speed), out, error);
}

ExtractAudioResult extract_audio(const ExtractAudioRequest &request) {
    ExtractAudioResult result;
    if (request.path.empty()) {
        result.error = "Media path is empty";
        return result;
    }
    AVFormatContext *raw = nullptr;
    AVDictionary *options = nullptr;
    av_dict_set(&options, "protocol_whitelist", "file", 0);
    int status = avformat_open_input(&raw, request.path.c_str(), nullptr, &options);
    av_dict_free(&options);
    if (status < 0) {
        result.error = "Cannot open media: " + av_message(status);
        return result;
    }
    FormatPtr input(raw);
    status = avformat_find_stream_info(input.get(), nullptr);
    if (status < 0) {
        result.error = "Cannot probe media: " + av_message(status);
        return result;
    }
    int index = request.stream_index;
    if (index < 0) {
        index = av_find_best_stream(input.get(), AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    }
    if (index < 0 || static_cast<unsigned>(index) >= input->nb_streams ||
        input->streams[index]->codecpar->codec_type != AVMEDIA_TYPE_AUDIO) {
        result.error = "Audio stream not found";
        return result;
    }
    const AVStream *stream = input->streams[index];
    result.stream_index = index;
    result.language = language_of(stream);
    const AVCodec *decoder = avcodec_find_decoder(stream->codecpar->codec_id);
    if (!decoder) {
        result.error = "Audio decoder is not available";
        return result;
    }
    CodecPtr codec(avcodec_alloc_context3(decoder));
    if (!codec) {
        result.error = "Cannot allocate decoder";
        return result;
    }
    status = avcodec_parameters_to_context(codec.get(), stream->codecpar);
    if (status < 0 || avcodec_open2(codec.get(), decoder, nullptr) < 0) {
        result.error = "Cannot open audio decoder";
        return result;
    }

    SwrContext *swr_raw = nullptr;
    AVChannelLayout out_layout{};
    av_channel_layout_default(&out_layout, request.channels);
    status = swr_alloc_set_opts2(&swr_raw, &out_layout, AV_SAMPLE_FMT_S16, request.sample_rate, &codec->ch_layout,
                                 codec->sample_fmt, codec->sample_rate, 0, nullptr);
    std::unique_ptr<SwrContext, SwrDeleter> swr(swr_raw);
    av_channel_layout_uninit(&out_layout);
    if (status < 0 || swr_init(swr.get()) < 0) {
        result.error = "Cannot initialize resampler";
        return result;
    }

    result.pcm.rate = request.sample_rate;
    result.pcm.channels = request.channels;
    PacketPtr packet(av_packet_alloc());
    FramePtr frame(av_frame_alloc());
    if (!packet || !frame) {
        result.error = "Cannot allocate audio frame";
        return result;
    }

    double total = 0;
    if (stream->duration > 0) total = stream->duration * av_q2d(stream->time_base);
    else if (input->duration > 0) total = static_cast<double>(input->duration) / AV_TIME_BASE;
    auto last_report = std::chrono::steady_clock::now() - std::chrono::seconds(1);
    auto aborted = false;
    auto should_stop = [&] {
        if (request.cancel && request.cancel()) {
            aborted = true;
            return true;
        }
        return false;
    };
    auto report = [&](double fraction) {
        if (should_stop()) return;
        if (!request.progress) return;
        const auto now = std::chrono::steady_clock::now();
        if (fraction < 1 && now - last_report < std::chrono::milliseconds(200)) return;
        last_report = now;
        request.progress(std::min(1.0, std::max(0.0, fraction)));
    };
    if (should_stop()) {
        result.error = "cancelled";
        return result;
    }
    if (request.progress) request.progress(0);

    const double clip_start = request.start > 0 ? request.start : 0;
    const double clip_end = request.end > clip_start ? request.end : -1;
    if (clip_start > 0) {
        const int64_t ts = static_cast<int64_t>(clip_start / av_q2d(stream->time_base));
        av_seek_frame(input.get(), index, ts, AVSEEK_FLAG_BACKWARD);
        avcodec_flush_buffers(codec.get());
    }
    double first_pts = std::numeric_limits<double>::quiet_NaN();

    auto convert = [&](const AVFrame *decoded) {
        const int out_samples =
            swr_get_out_samples(swr.get(), decoded ? decoded->nb_samples : 0) + 32;
        std::vector<int16_t> buffer(static_cast<size_t>(std::max(out_samples, 32) * request.channels));
        uint8_t *dst[1] = {reinterpret_cast<uint8_t *>(buffer.data())};
        const uint8_t **src = decoded ? const_cast<const uint8_t **>(decoded->extended_data) : nullptr;
        const int got = swr_convert(swr.get(), dst, out_samples, src, decoded ? decoded->nb_samples : 0);
        if (got > 0) {
            result.pcm.samples.insert(result.pcm.samples.end(), buffer.begin(),
                                      buffer.begin() + got * request.channels);
        }
    };

    for (;;) {
        const int read_status = av_read_frame(input.get(), packet.get());
        if (read_status == AVERROR_EOF) break;
        if (read_status < 0) {
            result.error = "Read failed: " + av_message(read_status);
            return result;
        }
        if (should_stop()) {
            av_packet_unref(packet.get());
            result.error = "cancelled";
            return result;
        }
        if (packet->stream_index != index) {
            av_packet_unref(packet.get());
            continue;
        }
        const double packet_time =
            packet->pts != AV_NOPTS_VALUE ? packet->pts * av_q2d(stream->time_base) : -1;
        if (packet_time >= 0) {
            if (std::isnan(first_pts)) first_pts = packet_time;
            if (clip_end > 0 && packet_time >= clip_end) {
                av_packet_unref(packet.get());
                break;
            }
            if (clip_end > clip_start) {
                const double span = clip_end - clip_start;
                report(std::min(1.0, std::max(0.0, (packet_time - clip_start) / span)));
            } else if (total > 0) {
                report(packet_time / total);
            }
        } else if (total > 0 && packet->pts != AV_NOPTS_VALUE) {
            report((packet->pts * av_q2d(stream->time_base)) / total);
        }
        if (aborted) {
            av_packet_unref(packet.get());
            result.error = "cancelled";
            return result;
        }
        const int sent = avcodec_send_packet(codec.get(), packet.get());
        av_packet_unref(packet.get());
        if (sent < 0 && sent != AVERROR(EAGAIN) && sent != AVERROR_EOF) {
            result.error = "Decode send failed: " + av_message(sent);
            return result;
        }
        while (avcodec_receive_frame(codec.get(), frame.get()) >= 0) {
            convert(frame.get());
            av_frame_unref(frame.get());
        }
    }
    avcodec_send_packet(codec.get(), nullptr);
    while (avcodec_receive_frame(codec.get(), frame.get()) >= 0) {
        convert(frame.get());
        av_frame_unref(frame.get());
    }
    convert(nullptr);
    report(1);

    if (clip_start > 0 && !std::isnan(first_pts) && first_pts < clip_start && result.pcm.rate > 0) {
        const int64_t drop = static_cast<int64_t>(std::llround((clip_start - first_pts) * result.pcm.rate));
        const int64_t frames = result.pcm.frames();
        if (drop > 0 && drop < frames) {
            const size_t offset = static_cast<size_t>(drop * result.pcm.channels);
            result.pcm.samples.erase(result.pcm.samples.begin(), result.pcm.samples.begin() + static_cast<std::ptrdiff_t>(offset));
        }
    }
    if (clip_end > clip_start && result.pcm.rate > 0) {
        const int64_t want = std::max<int64_t>(1, std::llround((clip_end - clip_start) * result.pcm.rate));
        const int64_t have = result.pcm.frames();
        const size_t want_samples = static_cast<size_t>(want * result.pcm.channels);
        if (have > want) {
            result.pcm.samples.resize(want_samples);
        } else if (have < want) {
            result.pcm.samples.resize(want_samples, 0);
        }
    }

    if (!request.output.empty()) {
        std::string write_error;
        if (!write_wav(request.output, result.pcm, write_error)) {
            result.error = write_error;
            return result;
        }
    }
    result.ok = true;
    result.codec = avcodec_get_name(stream->codecpar->codec_id);
    return result;
}

SyncResult sync_audio(const SyncRequest &request) {
    SyncResult result;
    Pcm foreign;
    if (!read_wav(request.foreign_wav, foreign, result.error)) return result;
    if (request.anchors.size() < 2) {
        result.error = "Need at least two anchors";
        return result;
    }
    result.sample_rate = foreign.rate;
    result.channels = foreign.channels;
    result.delay_seconds = request.anchors.front().first;
    result.delay_ms = static_cast<int>(std::llround(result.delay_seconds * 1000.0));
    result.expected = request.anchors.back().first - request.anchors.front().first;

    Pcm concatenated;
    concatenated.rate = foreign.rate;
    concatenated.channels = foreign.channels;
    const int n = static_cast<int>(request.anchors.size()) - 1;
    double total = 0;
    for (int i = 0; i < n; ++i) {
        total += std::max(0.0, request.anchors[i + 1].second - request.anchors[i].second);
    }
    double processed = 0;
    const double first_ref = request.anchors.front().first;
    for (int i = 0; i < n; ++i) {
        if (request.cancel && request.cancel()) {
            result.error = "cancelled";
            return result;
        }
        SegmentSpec spec;
        spec.ref_start = request.anchors[i].first;
        spec.ref_end = request.anchors[i + 1].first;
        spec.foreign_start = request.anchors[i].second;
        spec.foreign_end = request.anchors[i + 1].second;
        SegmentReport report;
        Pcm piece;
        const double span = std::max(0.0, spec.foreign_end - spec.foreign_start);
        auto report_progress = [&](double fraction) {
            if (request.progress && total > 0) request.progress((processed + span * fraction) / total * 0.98);
            return !request.cancel || !request.cancel();
        };
        const int64_t start_i = sample_index(spec.ref_start - first_ref, foreign.rate);
        const int64_t end_i = sample_index(spec.ref_end - first_ref, foreign.rate);
        const int64_t want = std::max<int64_t>(0, end_i - start_i);
        if (!process_segment(foreign, spec, i + 1, i == 0, i + 1 == n, request.first_adjust_ms,
                             request.last_adjust_ms, request.max_iterations, request.target_precision_ms, want, report,
                             piece, result.error, report_progress)) {
            return result;
        }
        report_progress(1.0);
        processed += span;
        result.segments.push_back(report);
        append_pcm(concatenated, piece);
    }
    result.content_duration = pcm_duration(concatenated);
    Pcm final_pcm = concatenated;
    if (result.delay_seconds >= kMinDelayS) {
        Pcm delayed = silence(foreign.rate, foreign.channels, result.delay_seconds);
        append_pcm(delayed, concatenated);
        final_pcm = delayed;
        final_pcm.rate = foreign.rate;
        final_pcm.channels = foreign.channels;
    }
    result.duration = pcm_duration(final_pcm);
    result.samples = final_pcm.frames();
    if (!request.output.empty() && !write_wav(request.output, final_pcm, result.error)) return result;
    if (request.progress) request.progress(1.0);
    result.ok = true;
    return result;
}

ExtractSubtitlesResult extract_subtitles(const ExtractSubtitlesRequest &request) {
    ExtractSubtitlesResult result;
    if (request.path.empty()) {
        result.error = "Media path is empty";
        return result;
    }
    AVFormatContext *raw = nullptr;
    AVDictionary *options = nullptr;
    av_dict_set(&options, "protocol_whitelist", "file", 0);
    int status = avformat_open_input(&raw, request.path.c_str(), nullptr, &options);
    av_dict_free(&options);
    if (status < 0) {
        result.error = "Cannot open media: " + av_message(status);
        return result;
    }
    FormatPtr input(raw);
    status = avformat_find_stream_info(input.get(), nullptr);
    if (status < 0) {
        result.error = "Cannot probe media: " + av_message(status);
        return result;
    }

    std::string dir = request.output_dir.empty() ? io::temp_dir() : request.output_dir;
    if (dir.empty() || !io::ensure_dirs(dir, result.error)) {
        if (result.error.empty()) result.error = "Cannot create subtitle output directory";
        return result;
    }

    struct Pending {
        int index = 0;
        std::string codec;
        std::string language;
        subtitles::Kind kind = subtitles::Kind::Srt;
        CodecPtr decoder;
        std::string header;
        std::vector<subtitles::Cue> cues;
        std::string ass_text;
        std::vector<uint8_t> bitmap;
    };
    std::vector<Pending> streams;
    for (unsigned i = 0; i < input->nb_streams; ++i) {
        const AVStream *stream = input->streams[i];
        if (stream->codecpar->codec_type != AVMEDIA_TYPE_SUBTITLE) continue;
        Pending pending;
        pending.index = static_cast<int>(i);
        pending.codec = avcodec_get_name(stream->codecpar->codec_id);
        pending.language = language_of(stream);
        pending.kind = subtitles::detect_kind("", pending.codec);
        const AVCodec *decoder = avcodec_find_decoder(stream->codecpar->codec_id);
        if (decoder && pending.kind != subtitles::Kind::Bitmap) {
            pending.decoder.reset(avcodec_alloc_context3(decoder));
            if (pending.decoder) {
                avcodec_parameters_to_context(pending.decoder.get(), stream->codecpar);
                pending.decoder->pkt_timebase = stream->time_base;
                if (avcodec_open2(pending.decoder.get(), decoder, nullptr) < 0) pending.decoder.reset();
            }
        }
        if (stream->codecpar->extradata && stream->codecpar->extradata_size > 0) {
            pending.header.assign(reinterpret_cast<const char *>(stream->codecpar->extradata),
                                  static_cast<size_t>(stream->codecpar->extradata_size));
            while (!pending.header.empty() && pending.header.back() == '\0') pending.header.pop_back();
        }
        streams.push_back(std::move(pending));
    }
    if (streams.empty()) {
        result.ok = true;
        return result;
    }

    PacketPtr packet(av_packet_alloc());
    auto find_pending = [&](int index) -> Pending * {
        for (auto &item : streams) {
            if (item.index == index) return &item;
        }
        return nullptr;
    };

    for (;;) {
        if (request.cancel && request.cancel()) {
            result.error = "cancelled";
            return result;
        }
        const int read_status = av_read_frame(input.get(), packet.get());
        if (read_status == AVERROR_EOF) break;
        if (read_status < 0) {
            result.error = "Read failed: " + av_message(read_status);
            return result;
        }
        if (request.progress && input->duration > 0 && packet->stream_index >= 0 &&
            static_cast<unsigned>(packet->stream_index) < input->nb_streams) {
            const int64_t ts = packet->dts != AV_NOPTS_VALUE ? packet->dts : packet->pts;
            if (ts != AV_NOPTS_VALUE) {
                const double seconds = ts * av_q2d(input->streams[packet->stream_index]->time_base);
                const double start = input->start_time == AV_NOPTS_VALUE ? 0 : input->start_time / double(AV_TIME_BASE);
                request.progress((seconds - start) / (input->duration / double(AV_TIME_BASE)) * 0.98);
            }
        }
        Pending *item = find_pending(packet->stream_index);
        if (!item) {
            av_packet_unref(packet.get());
            continue;
        }
        if (item->kind == subtitles::Kind::Bitmap) {
            item->bitmap.insert(item->bitmap.end(), packet->data, packet->data + packet->size);
            av_packet_unref(packet.get());
            continue;
        }
        if (!item->decoder) {
            av_packet_unref(packet.get());
            continue;
        }
        AVSubtitle sub{};
        int got = 0;
        avcodec_decode_subtitle2(item->decoder.get(), &sub, &got, packet.get());
        if (got) {
            double start = 0;
            if (sub.pts != AV_NOPTS_VALUE) start = static_cast<double>(sub.pts) / AV_TIME_BASE;
            else if (packet->pts != AV_NOPTS_VALUE)
                start = packet->pts * av_q2d(input->streams[packet->stream_index]->time_base);
            const double end = start + sub.end_display_time / 1000.0;
            for (unsigned r = 0; r < sub.num_rects; ++r) {
                const AVSubtitleRect *rect = sub.rects[r];
                if (rect->ass && item->kind == subtitles::Kind::Ass) {
                    if (!item->ass_text.empty()) item->ass_text.push_back('\n');
                    item->ass_text += rect->ass;
                } else if (rect->text) {
                    subtitles::Cue cue;
                    cue.start = start;
                    cue.end = end;
                    cue.text = rect->text;
                    item->cues.push_back(std::move(cue));
                } else if (rect->ass) {
                    subtitles::Cue cue;
                    cue.start = start;
                    cue.end = end;
                    cue.text = rect->ass;
                    item->cues.push_back(std::move(cue));
                }
            }
            avsubtitle_free(&sub);
        }
        av_packet_unref(packet.get());
    }

    for (auto &item : streams) {
        SubtitleFile file;
        file.original_index = item.index;
        file.language = item.language;
        file.codec = item.codec;
        file.passthrough = item.kind == subtitles::Kind::Bitmap;
        const char *ext = file.passthrough ? ".sup" : (item.kind == subtitles::Kind::Ass ? ".ass" : ".srt");
        char name[64];
        std::snprintf(name, sizeof(name), "subtitle_%d%s", item.index, ext);
        file.path = io::join(dir, name);
        file.format = subtitles::kind_name(item.kind);

        if (file.passthrough) {
            if (item.bitmap.empty()) {
                result.error = "Empty PGS (.sup) subtitle stream";
                return result;
            }
            if (!io::write_file(file.path, item.bitmap.data(), item.bitmap.size(), result.error)) {
                return result;
            }
            result.files.push_back(std::move(file));
            continue;
        }

        std::string original;
        if (item.kind == subtitles::Kind::Ass) {
            original = item.header;
            if (!original.empty() && original.back() != '\n') original.push_back('\n');
            original += item.ass_text;
            if (!item.ass_text.empty() && item.ass_text.back() != '\n') original.push_back('\n');
        } else {
            original = subtitles::write_srt(item.cues);
        }

        if (request.remap && !request.anchors.empty()) {
            auto remapped = subtitles::remap_text(original, item.kind, request.anchors);
            if (!remapped.ok) {
                result.error = remapped.error_message;
                return result;
            }
            std::string write_error;
            if (!subtitles::write_text_file(file.path, remapped.output, write_error)) {
                result.error = write_error;
                return result;
            }
            file.kept = static_cast<int>(remapped.cues.size());
            file.dropped = static_cast<int>(remapped.dropped.size());
            result.dropped.insert(result.dropped.end(), remapped.dropped.begin(), remapped.dropped.end());
        } else {
            std::string write_error;
            if (!subtitles::write_text_file(file.path, original, write_error)) {
                result.error = write_error;
                return result;
            }
            file.kept = static_cast<int>(item.cues.size());
        }
        result.files.push_back(std::move(file));
    }
    result.ok = true;
    return result;
}

}  // namespace audioswitch::audio

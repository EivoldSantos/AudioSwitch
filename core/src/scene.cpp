// Extracao de quadros de cena. Reproduz, dentro do processo, o comando do legado:
//   ffmpeg -i <video> -vf "select='gt(scene,T)',showinfo" -fps_mode vfr -q:v 2 frame_%06d.png
// com o mesmo grafo (buffer -> select -> conversao automatica para o formato do encoder PNG),
// o mesmo scaler (bicubic) e o mesmo encoder PNG, para que pixels, tempos e tamanhos coincidam.

#include "visual.hpp"

#include "hw/hw_policy.hpp"
#include "hw/video_decoder.hpp"
#include "log_json.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavfilter/avfilter.h>
#include <libavfilter/buffersink.h>
#include <libavfilter/buffersrc.h>
#include <libavformat/avformat.h>
#include <libavutil/error.h>
#include <libavutil/opt.h>
#include <libavutil/pixdesc.h>
}

namespace audioswitch::visual {
namespace {

std::string av_message(int status) {
    char text[AV_ERROR_MAX_STRING_SIZE]{};
    av_strerror(status, text, sizeof(text));
    return text;
}

struct FormatDeleter {
    void operator()(AVFormatContext *c) const { avformat_close_input(&c); }
};
struct CodecDeleter {
    void operator()(AVCodecContext *c) const { avcodec_free_context(&c); }
};
struct GraphDeleter {
    void operator()(AVFilterGraph *g) const { avfilter_graph_free(&g); }
};
struct FrameDeleter {
    void operator()(AVFrame *f) const { av_frame_free(&f); }
};
struct PacketDeleter {
    void operator()(AVPacket *p) const { av_packet_free(&p); }
};

using FramePtr = std::unique_ptr<AVFrame, FrameDeleter>;
using PacketPtr = std::unique_ptr<AVPacket, PacketDeleter>;

// Formatos que o encoder PNG aceita, na ordem em que o ffmpeg CLI os oferece ao grafo.
std::string png_format_list(const AVCodec *png) {
    const void *configs = nullptr;
    int count = 0;
    std::string list;
    if (avcodec_get_supported_config(nullptr, png, AV_CODEC_CONFIG_PIX_FORMAT, 0, &configs, &count) >= 0 && configs) {
        const auto *formats = static_cast<const AVPixelFormat *>(configs);
        for (int i = 0; i < count; ++i) {
            const char *name = av_get_pix_fmt_name(formats[i]);
            if (!name) continue;
            if (!list.empty()) list += '|';
            list += name;
        }
    }
    return list;
}

struct FrameParams {
    int width = 0;
    int height = 0;
    int format = -1;
    AVRational sar{0, 1};
    AVColorSpace space = AVCOL_SPC_UNSPECIFIED;
    AVColorRange range = AVCOL_RANGE_UNSPECIFIED;

    bool operator==(const FrameParams &o) const {
        return width == o.width && height == o.height && format == o.format && sar.num == o.sar.num && sar.den == o.sar.den &&
               space == o.space && range == o.range;
    }
};

class Extractor {
public:
    Extractor(const SceneRequest &request, const ProgressFn &progress) : request_(request), progress_(progress) {}

    SceneResult run() {
        SceneResult result;
        result_ = &result;
        if (!open()) return finish(result);
        read_all();
        const auto report = video_.report();
        result.hw_backend = audioswitch::hw::backend_name(report.backend);
        if (!report.reason.empty()) result.hw_reason = report.reason;
        audioswitch::diag::emit(audioswitch::diag::Level::Info, "hw", "decode_finished",
                                std::string("Cenas decodificadas · ") +
                                    (report.backend == audioswitch::hw::Backend::D3D11va ? "GPU" : "CPU"),
                                {{"backend", result.hw_backend},
                                 {"adapter", report.adapter_name},
                                 {"reason", report.reason},
                                 {"frames", report.frames},
                                 {"decodeMs", report.decode_ms},
                                 {"fallbacks", report.fallbacks},
                                 {"swFormat", report.sw_format},
                                 {"path", request_.path}});
        return finish(result);
    }

private:
    SceneResult finish(SceneResult &result) {
        if (result.error.empty() && result.frames.empty() && !stopped_by_limit_) {
            result.error = "Frame extraction yielded zero frames or timestamps";
        }
        return std::move(result);
    }

    double packet_seconds(const AVPacket *packet) const {
        if (!packet || packet->pts == AV_NOPTS_VALUE || !stream_) return -1.0;
        return static_cast<double>(packet->pts) * av_q2d(stream_->time_base);
    }

    bool reached_end(double position) {
        if (position < 0) return false;
        double limit = request_.end_time;
        if (request_.end_limit) {
            const double live = request_.end_limit->load(std::memory_order_relaxed);
            if (live > 0 && (limit <= 0 || live < limit)) limit = live;
        }
        if (limit > 0 && position >= limit) {
            stopped_by_limit_ = true;
            return true;
        }
        return false;
    }

    bool fail(const std::string &message) {
        result_->error = message;
        return false;
    }

    bool open() {
        AVFormatContext *raw = nullptr;
        AVDictionary *options = nullptr;
        av_dict_set(&options, "protocol_whitelist", "file", 0);
        int status = avformat_open_input(&raw, request_.path.c_str(), nullptr, &options);
        av_dict_free(&options);
        if (status < 0) return fail("Cannot open media: " + av_message(status));
        input_.reset(raw);
        status = avformat_find_stream_info(input_.get(), nullptr);
        if (status < 0) return fail("Cannot probe media: " + av_message(status));

        if (input_->duration != AV_NOPTS_VALUE) {
            // ffprobe imprime a duracao com 6 casas; o legado le esse texto.
            char text[64];
            std::snprintf(text, sizeof(text), "%.6f", static_cast<double>(input_->duration) / AV_TIME_BASE);
            result_->duration = std::strtod(text, nullptr);
        }

        const AVCodec *decoder = nullptr;
        const int index = av_find_best_stream(input_.get(), AVMEDIA_TYPE_VIDEO, -1, -1, &decoder, 0);
        if (index < 0) return fail("No video stream found");
        stream_ = input_->streams[index];
        audioswitch::hw::HwOptions prefs = audioswitch::hw::global_prefs();
        if (!request_.hwaccel.empty() && request_.hwaccel != "inherit") prefs.mode = request_.hwaccel;
        if (!request_.gpu_adapter.empty()) prefs.adapter_key = request_.gpu_adapter;
        prefs.require_gpu = request_.require_gpu;
        const auto decision = audioswitch::hw::decide_for_stream(stream_, prefs, 0);
        audioswitch::hw::DecodeOptions decode;
        decode.backend = decision.backend;
        decode.adapter_key = decision.adapter_key;
        decode.require_gpu = request_.require_gpu;
        decode.cpu_threads = request_.cpu_threads;
        decode.wait_session = prefs.mode == "gpu" || request_.require_gpu;
        std::string decode_error;
        if (!video_.open(stream_, decode, decode_error)) return fail(decode_error);
        const auto report = video_.report();
        result_->hw_backend = audioswitch::hw::backend_name(report.backend);
        result_->hw_adapter = report.adapter_name.empty() ? report.adapter_key : report.adapter_name;
        result_->hw_reason = report.reason.empty() ? decision.reason : report.reason;
        audioswitch::diag::emit(audioswitch::diag::Level::Info, "hw", "backend_selected",
                                std::string("Analisando cenas · ") +
                                    (report.backend == audioswitch::hw::Backend::D3D11va ? "GPU" : "CPU"),
                                {{"stage", "scenes"},
                                 {"backend", result_->hw_backend},
                                 {"adapter", result_->hw_adapter},
                                 {"reason", result_->hw_reason},
                                 {"extraHwFrames", report.extra_hw_frames},
                                 {"memoryBudget", audioswitch::hw::global_prefs().memory_budget},
                                 {"startTime", request_.start_time},
                                 {"endTime", request_.end_time}});

        png_ = avcodec_find_encoder(AV_CODEC_ID_PNG);
        if (!png_) return fail("PNG encoder is not available in this FFmpeg build");
        png_formats_ = png_format_list(png_);
        if (png_formats_.empty()) return fail("PNG encoder reports no pixel formats");

        // O CLI desloca os tempos pelo start_time do container (sem -copyts).
        offset_ = 0;
        if (input_->start_time != AV_NOPTS_VALUE) {
            offset_ = av_rescale_q(-input_->start_time, AV_TIME_BASE_Q, stream_->time_base);
        }
        if (request_.start_time > 0.4) {
            const double seek_to = std::max(0.0, request_.start_time - 2.0);
            int64_t ts = static_cast<int64_t>(std::llrint(seek_to * AV_TIME_BASE));
            if (input_->start_time != AV_NOPTS_VALUE) ts += input_->start_time;
            av_seek_frame(input_.get(), -1, ts, AVSEEK_FLAG_BACKWARD);
            video_.flush();
        }
        return true;
    }

    bool build_graph(const FrameParams &params) {
        graph_.reset(avfilter_graph_alloc());
        if (!graph_) return fail("Cannot allocate filter graph");
        graph_->scale_sws_opts = av_strdup("flags=bicubic");  // padrao do CLI para scalers automaticos

        const AVFilter *buffer = avfilter_get_by_name("buffer");
        const AVFilter *sink = avfilter_get_by_name("buffersink");
        if (!buffer || !sink) return fail("FFmpeg build lacks the buffer/buffersink filters");

        char args[256];
        std::snprintf(args, sizeof(args), "video_size=%dx%d:pix_fmt=%d:time_base=%d/%d:pixel_aspect=%d/%d", params.width,
                      params.height, params.format, stream_->time_base.num, stream_->time_base.den,
                      params.sar.num > 0 ? params.sar.num : 1, params.sar.den > 0 ? params.sar.den : 1);
        int status = avfilter_graph_create_filter(&source_, buffer, "in", args, nullptr, graph_.get());
        if (status < 0) return fail("Cannot create buffer source: " + av_message(status));
        AVBufferSrcParameters *extra = av_buffersrc_parameters_alloc();
        extra->color_space = params.space;
        extra->color_range = params.range;
        status = av_buffersrc_parameters_set(source_, extra);
        av_free(extra);
        if (status < 0) return fail("Cannot set source parameters: " + av_message(status));
        status = avfilter_graph_create_filter(&sink_, sink, "out", nullptr, nullptr, graph_.get());
        if (status < 0) return fail("Cannot create buffer sink: " + av_message(status));

        char expression[512];
        std::snprintf(expression, sizeof(expression), "select='gt(scene,%.17g)',format=pix_fmts=%s", request_.threshold, png_formats_.c_str());
        // O `format` final reproduz a restricao do encoder; o libavfilter insere o scale com flags=bicubic.
        AVFilterInOut *outputs = avfilter_inout_alloc();
        AVFilterInOut *inputs = avfilter_inout_alloc();
        outputs->name = av_strdup("in");
        outputs->filter_ctx = source_;
        outputs->pad_idx = 0;
        outputs->next = nullptr;
        inputs->name = av_strdup("out");
        inputs->filter_ctx = sink_;
        inputs->pad_idx = 0;
        inputs->next = nullptr;
        status = avfilter_graph_parse_ptr(graph_.get(), expression, &inputs, &outputs, nullptr);
        avfilter_inout_free(&inputs);
        avfilter_inout_free(&outputs);
        if (status < 0) return fail("Cannot parse filter graph: " + av_message(status));
        status = avfilter_graph_config(graph_.get(), nullptr);
        if (status < 0) return fail("Cannot configure filter graph: " + av_message(status));
        out_time_base_ = av_buffersink_get_time_base(sink_);
        return true;
    }

    bool open_png(const AVFrame *frame) {
        if (encoder_ && encoder_format_ == frame->format && encoder_->width == frame->width && encoder_->height == frame->height) {
            return true;
        }
        encoder_.reset(avcodec_alloc_context3(png_));
        encoder_->width = frame->width;
        encoder_->height = frame->height;
        encoder_->pix_fmt = static_cast<AVPixelFormat>(frame->format);
        encoder_->time_base = out_time_base_;
        encoder_->sample_aspect_ratio = frame->sample_aspect_ratio;
        encoder_->flags |= AV_CODEC_FLAG_QSCALE;  // -q:v 2
        encoder_->global_quality = 2 * FF_QP2LAMBDA;
        const int status = avcodec_open2(encoder_.get(), png_, nullptr);
        if (status < 0) {
            encoder_.reset();
            return fail("Cannot open PNG encoder: " + av_message(status));
        }
        encoder_format_ = frame->format;
        return true;
    }

    bool png_size(AVFrame *frame, uint64_t &size) {
        if (!open_png(frame)) return false;
        int status = avcodec_send_frame(encoder_.get(), frame);
        if (status < 0) return fail("PNG encode failed: " + av_message(status));
        PacketPtr packet(av_packet_alloc());
        status = avcodec_receive_packet(encoder_.get(), packet.get());
        if (status < 0) return fail("PNG encode failed: " + av_message(status));
        size = static_cast<uint64_t>(packet->size);
        return true;
    }

    bool to_gray(const AVFrame *frame, GrayImage &gray) {
        const int w = frame->width;
        const int h = frame->height;
        gray.width = w;
        gray.height = h;
        gray.pixels.resize(static_cast<size_t>(w) * h);
        if (frame->format == AV_PIX_FMT_RGB24) {
            for (int y = 0; y < h; ++y) {
                const uint8_t *row = frame->data[0] + static_cast<ptrdiff_t>(y) * frame->linesize[0];
                for (int x = 0; x < w; ++x) {
                    gray.pixels[static_cast<size_t>(y) * w + x] = gray_png_rgb8(row[x * 3], row[x * 3 + 1], row[x * 3 + 2]);
                }
            }
            return true;
        }
        if (frame->format == AV_PIX_FMT_RGB48BE) {
            // libpng converte para cinza em 16 bits (com arredondamento) e depois descarta o byte baixo.
            constexpr int64_t wr = 9797, wg = 19234, wb = 32768 - wr - wg;
            for (int y = 0; y < h; ++y) {
                const uint8_t *row = frame->data[0] + static_cast<ptrdiff_t>(y) * frame->linesize[0];
                for (int x = 0; x < w; ++x) {
                    const int64_t r = (row[x * 6] << 8) | row[x * 6 + 1];
                    const int64_t g = (row[x * 6 + 2] << 8) | row[x * 6 + 3];
                    const int64_t b = (row[x * 6 + 4] << 8) | row[x * 6 + 5];
                    const int64_t gray16 = (r * wr + g * wg + b * wb + 16384) >> 15;
                    gray.pixels[static_cast<size_t>(y) * w + x] = static_cast<uint8_t>(gray16 >> 8);
                }
            }
            return true;
        }
        return fail(std::string("Unsupported negotiated pixel format for matching: ") +
                    (av_get_pix_fmt_name(static_cast<AVPixelFormat>(frame->format)) ? av_get_pix_fmt_name(static_cast<AVPixelFormat>(frame->format)) : "?"));
    }

    // RGB de 8 bits por canal, compactado, para o pHash (Pillow le PNG de 16 bits pegando o byte alto).
    bool to_rgb8(const AVFrame *frame, std::vector<uint8_t> &rgb) {
        const int w = frame->width;
        const int h = frame->height;
        rgb.resize(static_cast<size_t>(w) * h * 3);
        for (int y = 0; y < h; ++y) {
            const uint8_t *row = frame->data[0] + static_cast<ptrdiff_t>(y) * frame->linesize[0];
            uint8_t *out = &rgb[static_cast<size_t>(y) * w * 3];
            if (frame->format == AV_PIX_FMT_RGB24) {
                std::copy(row, row + static_cast<ptrdiff_t>(w) * 3, out);
            } else if (frame->format == AV_PIX_FMT_RGB48BE) {
                for (int x = 0; x < w * 3; ++x) out[x] = row[x * 2];
            } else {
                return fail("Unsupported negotiated pixel format for hashing");
            }
        }
        return true;
    }

    void dump(int number, const GrayImage &full, const GrayImage &match) {
        char name[32];
        std::snprintf(name, sizeof(name), "frame_%06d", number);
        const auto write = [&](const char *extension, const GrayImage &image) {
            const std::string path = request_.dump_dir + "/" + name + extension;
            if (FILE *file = std::fopen(path.c_str(), "wb")) {
                std::fwrite(image.pixels.data(), 1, image.pixels.size(), file);
                std::fclose(file);
            }
        };
        write(".full", full);
        write(".match", match);
    }

    bool consume(AVFrame *frame) {
        SceneFrame scene;
        scene.number = static_cast<int>(result_->frames.size()) + 1;
        // showinfo: pts_time = "%.6g" de pts * time_base; o legado le esse texto de volta.
        char text[64];
        std::snprintf(text, sizeof(text), "%.6g", av_q2d(out_time_base_) * static_cast<double>(frame->pts));
        scene.time = std::strtod(text, nullptr);
        if (request_.start_time > 0 && scene.time + 0.02 < request_.start_time) return true;
        if (request_.end_time > 0 && scene.time >= request_.end_time) return true;

        GrayImage gray;
        if (!to_gray(frame, gray)) return false;
        scene.match = resize_for_match(gray, request_.keep_aspect);
        if (!request_.dump_dir.empty()) dump(scene.number, gray, scene.match);
        if (request_.with_detail) {
            std::vector<uint8_t> rgb;
            if (!to_rgb8(frame, rgb)) return false;
            scene.hash = phash_rgb8(rgb.data(), frame->width, frame->height, static_cast<ptrdiff_t>(frame->width) * 3);
            if (!png_size(frame, scene.png_size)) return false;
            scene.has_detail = true;
        }
        result_->frames.push_back(std::move(scene));
        return true;
    }

    bool drain_graph() {
        FramePtr out(av_frame_alloc());
        for (;;) {
            const int status = av_buffersink_get_frame(sink_, out.get());
            if (status == AVERROR(EAGAIN) || status == AVERROR_EOF) return true;
            if (status < 0) return fail("Filter graph failed: " + av_message(status));
            const bool ok = consume(out.get());
            av_frame_unref(out.get());
            if (!ok) return false;
        }
    }

    bool push(AVFrame *frame) {
        FrameParams params;
        params.width = frame->width;
        params.height = frame->height;
        params.format = frame->format;
        params.sar = frame->sample_aspect_ratio;
        params.space = frame->colorspace;
        params.range = frame->color_range;
        if (!graph_ || !(params == params_)) {
            if (graph_ && !drain_after_flush()) return false;
            if (!build_graph(params)) return false;
            params_ = params;
        }
        const int status = av_buffersrc_add_frame_flags(source_, frame, AV_BUFFERSRC_FLAG_KEEP_REF);
        if (status < 0) return fail("Cannot feed filter graph: " + av_message(status));
        return drain_graph();
    }

    bool drain_after_flush() {
        const int status = av_buffersrc_add_frame(source_, nullptr);
        if (status < 0 && status != AVERROR_EOF) return fail("Cannot flush filter graph: " + av_message(status));
        return drain_graph();
    }

    bool decode(AVPacket *packet) {
        int status = video_.send(packet);
        if (status < 0 && status != AVERROR_EOF) return fail("Decode failed: " + av_message(status));
        FramePtr frame(av_frame_alloc());
        for (;;) {
            status = video_.receive(frame.get());
            if (status == AVERROR(EAGAIN) || status == AVERROR_EOF) return true;
            if (status < 0) return fail("Decode failed: " + av_message(status));
            if (frame->best_effort_timestamp != AV_NOPTS_VALUE) {
                frame->pts = frame->best_effort_timestamp + offset_;
            } else {
                frame->pts = AV_NOPTS_VALUE;
            }
            const bool ok = frame->pts == AV_NOPTS_VALUE ? true : push(frame.get());
            av_frame_unref(frame.get());
            if (!ok) return false;
        }
    }

    bool finish_stream() {
        if (graph_ && !drain_after_flush()) return false;
        if (progress_) progress_(stopped_by_limit_ ? last_fraction_ : 1.0);
        const auto report = video_.report();
        result_->hw_backend = audioswitch::hw::backend_name(report.backend);
        if (!report.reason.empty()) result_->hw_reason = report.reason;
        audioswitch::diag::emit(audioswitch::diag::Level::Info, "hw", "decode_report",
                                std::string("Cenas decodificadas · ") +
                                    (report.backend == audioswitch::hw::Backend::D3D11va ? "GPU" : "CPU"),
                                {{"stage", "scenes"},
                                 {"path", request_.path},
                                 {"backend", result_->hw_backend},
                                 {"adapter", report.adapter_name},
                                 {"reason", report.reason},
                                 {"decodedFrames", report.frames},
                                 {"decodeMs", report.decode_ms},
                                 {"fallbacks", report.fallbacks}});
        return true;
    }

    bool read_all_serial() {
        PacketPtr packet(av_packet_alloc());
        const double total = result_->duration > 0 ? result_->duration : 0.0;
        for (;;) {
            const int status = av_read_frame(input_.get(), packet.get());
            if (status == AVERROR_EOF) break;
            if (status < 0) return fail("Read failed: " + av_message(status));
            if (packet->stream_index == stream_->index) {
                const double position = packet_seconds(packet.get());
                if (reached_end(position)) {
                    av_packet_unref(packet.get());
                    break;
                }
                double fraction = 0.0;
                if (total > 0 && position >= 0) {
                    fraction = std::min(1.0, std::max(0.0, position / total));
                    last_fraction_ = fraction;
                }
                if (progress_ && !progress_(fraction)) return fail("cancelled");
                const bool ok = decode(packet.get());
                av_packet_unref(packet.get());
                if (!ok) return false;
            } else {
                av_packet_unref(packet.get());
            }
        }
        if (!decode(nullptr)) return false;
        return finish_stream();
    }

    bool read_all_ahead(int lookahead) {
        std::mutex mu;
        std::condition_variable cv;
        std::deque<FramePtr> ready;
        std::atomic<bool> stop{false};
        std::atomic<bool> producer_done{false};
        std::atomic<double> fraction{0.0};
        std::string producer_error;

        auto decode_packet = [&](AVPacket *packet) -> bool {
            int status = video_.send(packet);
            if (status < 0 && status != AVERROR_EOF) {
                producer_error = "Decode failed: " + av_message(status);
                return false;
            }
            FramePtr frame(av_frame_alloc());
            for (;;) {
                status = video_.receive(frame.get());
                if (status == AVERROR(EAGAIN) || status == AVERROR_EOF) return true;
                if (status < 0) {
                    producer_error = "Decode failed: " + av_message(status);
                    return false;
                }
                if (frame->best_effort_timestamp != AV_NOPTS_VALUE) {
                    frame->pts = frame->best_effort_timestamp + offset_;
                } else {
                    frame->pts = AV_NOPTS_VALUE;
                }
                if (frame->pts == AV_NOPTS_VALUE) {
                    av_frame_unref(frame.get());
                    continue;
                }
                FramePtr held(av_frame_alloc());
                av_frame_move_ref(held.get(), frame.get());
                {
                    std::unique_lock<std::mutex> lock(mu);
                    cv.wait(lock, [&] { return stop.load() || static_cast<int>(ready.size()) < lookahead; });
                    if (stop) return false;
                    ready.push_back(std::move(held));
                }
                cv.notify_all();
            }
        };

        std::thread producer([&] {
            PacketPtr packet(av_packet_alloc());
            const double total = result_->duration > 0 ? result_->duration : 0.0;
            for (;;) {
                if (stop) break;
                const int status = av_read_frame(input_.get(), packet.get());
                if (status == AVERROR_EOF) break;
                if (status < 0) {
                    producer_error = "Read failed: " + av_message(status);
                    break;
                }
                if (packet->stream_index == stream_->index) {
                    const double position = packet_seconds(packet.get());
                    if (reached_end(position)) {
                        av_packet_unref(packet.get());
                        break;
                    }
                    if (total > 0 && position >= 0) {
                        const double frac = std::min(1.0, std::max(0.0, position / total));
                        fraction.store(frac);
                        last_fraction_ = frac;
                    }
                    const bool ok = decode_packet(packet.get());
                    av_packet_unref(packet.get());
                    if (!ok) break;
                } else {
                    av_packet_unref(packet.get());
                }
            }
            if (producer_error.empty() && !stop) decode_packet(nullptr);
            producer_done = true;
            cv.notify_all();
        });

        bool ok = true;
        for (;;) {
            FramePtr frame;
            {
                std::unique_lock<std::mutex> lock(mu);
                cv.wait(lock, [&] { return stop.load() || !ready.empty() || producer_done.load(); });
                if (ready.empty()) {
                    if (producer_done) break;
                    continue;
                }
                frame = std::move(ready.front());
                ready.pop_front();
            }
            cv.notify_all();
            if (progress_ && !progress_(fraction.load())) {
                ok = fail("cancelled");
                stop = true;
                cv.notify_all();
                break;
            }
            if (!push(frame.get())) {
                ok = false;
                stop = true;
                cv.notify_all();
                break;
            }
        }
        stop = true;
        cv.notify_all();
        producer.join();
        if (!ok) return false;
        if (!producer_error.empty()) return fail(producer_error);
        return finish_stream();
    }

    bool read_all() {
        const int lookahead = video_.report().backend == audioswitch::hw::Backend::D3D11va
                                  ? audioswitch::hw::decode_lookahead_for(audioswitch::hw::global_prefs().memory_budget)
                                  : 0;
        if (lookahead > 0) return read_all_ahead(lookahead);
        return read_all_serial();
    }

    const SceneRequest &request_;
    const ProgressFn &progress_;
    SceneResult *result_ = nullptr;
    std::unique_ptr<AVFormatContext, FormatDeleter> input_;
    audioswitch::hw::VideoDecoder video_;
    std::unique_ptr<AVCodecContext, CodecDeleter> encoder_;
    std::unique_ptr<AVFilterGraph, GraphDeleter> graph_;
    AVStream *stream_ = nullptr;
    AVFilterContext *source_ = nullptr;
    AVFilterContext *sink_ = nullptr;
    const AVCodec *png_ = nullptr;
    std::string png_formats_;
    FrameParams params_;
    AVRational out_time_base_{1, 1000};
    int64_t offset_ = 0;
    int encoder_format_ = -1;
    double last_fraction_ = 0;
    bool stopped_by_limit_ = false;
};

}  // namespace

SceneResult extract_scene_frames(const SceneRequest &request, const ProgressFn &progress) {
    return Extractor(request, progress).run();
}

}  // namespace audioswitch::visual

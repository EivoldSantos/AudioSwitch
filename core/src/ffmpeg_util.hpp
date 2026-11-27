#pragma once

// Pecas compartilhadas pelos modulos que falam com o FFmpeg (scene.cpp, grab.cpp).

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>

#include "visual.hpp"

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

namespace audioswitch::visual::ffutil {

inline std::string av_message(int status) {
    char text[AV_ERROR_MAX_STRING_SIZE]{};
    av_strerror(status, text, sizeof(text));
    return text;
}

// 1 = pacote, 0 = EOF, -1 = erro de I/O (nao tratar como fim de arquivo).
inline int read_frame(AVFormatContext *ctx, AVPacket *pkt, std::string &error) {
    const int status = av_read_frame(ctx, pkt);
    if (status >= 0) return 1;
    if (status == AVERROR_EOF) return 0;
    error = av_message(status);
    return -1;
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

using FormatPtr = std::unique_ptr<AVFormatContext, FormatDeleter>;
using CodecPtr = std::unique_ptr<AVCodecContext, CodecDeleter>;
using GraphPtr = std::unique_ptr<AVFilterGraph, GraphDeleter>;
using FramePtr = std::unique_ptr<AVFrame, FrameDeleter>;
using PacketPtr = std::unique_ptr<AVPacket, PacketDeleter>;

// Formatos que o encoder PNG aceita, na ordem em que o ffmpeg CLI os oferece ao grafo.
inline std::string png_format_list(const AVCodec *png) {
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

    static FrameParams of(const AVFrame *frame) {
        FrameParams p;
        p.width = frame->width;
        p.height = frame->height;
        p.format = frame->format;
        p.sar = frame->sample_aspect_ratio;
        p.space = frame->colorspace;
        p.range = frame->color_range;
        return p;
    }

    bool operator==(const FrameParams &o) const {
        return width == o.width && height == o.height && format == o.format && sar.num == o.sar.num && sar.den == o.sar.den &&
               space == o.space && range == o.range;
    }
};

// Monta: buffer -> <descricao> -> buffersink. A descricao termina com `format=pix_fmts=<lista do PNG>`;
// o libavfilter insere os scalers automaticos com flags=bicubic, como o CLI.
// Devolve mensagem vazia em caso de sucesso.
inline std::string build_graph(GraphPtr &graph, AVFilterContext *&source, AVFilterContext *&sink, const FrameParams &params,
                               AVRational time_base, const std::string &description) {
    graph.reset(avfilter_graph_alloc());
    if (!graph) return "Cannot allocate filter graph";
    graph->scale_sws_opts = av_strdup("flags=bicubic");

    const AVFilter *buffer = avfilter_get_by_name("buffer");
    const AVFilter *buffersink = avfilter_get_by_name("buffersink");
    if (!buffer || !buffersink) return "FFmpeg build lacks the buffer/buffersink filters";

    char args[256];
    std::snprintf(args, sizeof(args), "video_size=%dx%d:pix_fmt=%d:time_base=%d/%d:pixel_aspect=%d/%d", params.width,
                  params.height, params.format, time_base.num, time_base.den, params.sar.num > 0 ? params.sar.num : 1,
                  params.sar.den > 0 ? params.sar.den : 1);
    int status = avfilter_graph_create_filter(&source, buffer, "in", args, nullptr, graph.get());
    if (status < 0) return "Cannot create buffer source: " + av_message(status);
    AVBufferSrcParameters *extra = av_buffersrc_parameters_alloc();
    extra->color_space = params.space;
    extra->color_range = params.range;
    status = av_buffersrc_parameters_set(source, extra);
    av_free(extra);
    if (status < 0) return "Cannot set source parameters: " + av_message(status);
    status = avfilter_graph_create_filter(&sink, buffersink, "out", nullptr, nullptr, graph.get());
    if (status < 0) return "Cannot create buffer sink: " + av_message(status);

    AVFilterInOut *outputs = avfilter_inout_alloc();
    AVFilterInOut *inputs = avfilter_inout_alloc();
    outputs->name = av_strdup("in");
    outputs->filter_ctx = source;
    outputs->pad_idx = 0;
    outputs->next = nullptr;
    inputs->name = av_strdup("out");
    inputs->filter_ctx = sink;
    inputs->pad_idx = 0;
    inputs->next = nullptr;
    status = avfilter_graph_parse_ptr(graph.get(), description.c_str(), &inputs, &outputs, nullptr);
    avfilter_inout_free(&inputs);
    avfilter_inout_free(&outputs);
    if (status < 0) return "Cannot parse filter graph: " + av_message(status);
    status = avfilter_graph_config(graph.get(), nullptr);
    if (status < 0) return "Cannot configure filter graph: " + av_message(status);
    return {};
}

// Cinza que cv2.imread(IMREAD_GRAYSCALE) obteria do PNG gravado pelo encoder (RGB de 8 ou 16 bits).
// Devolve mensagem vazia em caso de sucesso.
inline std::string frame_to_gray(const AVFrame *frame, GrayImage &gray) {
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
        return {};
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
        return {};
    }
    const char *name = av_get_pix_fmt_name(static_cast<AVPixelFormat>(frame->format));
    return std::string("Unsupported negotiated pixel format for matching: ") + (name ? name : "?");
}

// Tempo de um quadro como o showinfo o imprime ("%.6g") e o legado o le de volta.
inline double showinfo_time(int64_t pts, AVRational time_base) {
    char text[64];
    std::snprintf(text, sizeof(text), "%.6g", av_q2d(time_base) * static_cast<double>(pts));
    return std::strtod(text, nullptr);
}

}  // namespace audioswitch::visual::ffutil

#include "hw_preview.hpp"

#include "hw_caps.hpp"
#include "hw_device.hpp"
#include "hw_policy.hpp"
#include "video_decoder.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/opt.h>
#include <libavutil/pixdesc.h>
#include <libswscale/swscale.h>
}

namespace audioswitch::hw {
namespace {

std::string av_message(int status) {
    char text[AV_ERROR_MAX_STRING_SIZE]{};
    av_strerror(status, text, sizeof(text));
    return text;
}

bool in_playable(const char *name) {
    if (!name) return false;
    for (const auto &item : session_caps().playable_codecs) {
        if (item == name) return true;
    }
    return false;
}

const char *kEncoders[] = {"h264_nvenc", "h264_amf", "h264_mf", nullptr};

AVCodecContext *open_encoder(int width, int height, AVRational time_base, AVRational frame_rate, std::string &used) {
    for (const char *const *name = kEncoders; *name; ++name) {
        const AVCodec *codec = avcodec_find_encoder_by_name(*name);
        if (!codec) continue;
        AVCodecContext *ctx = avcodec_alloc_context3(codec);
        if (!ctx) continue;
        ctx->width = width;
        ctx->height = height;
        ctx->time_base = time_base;
        ctx->framerate = frame_rate;
        ctx->pix_fmt = AV_PIX_FMT_NV12;
        ctx->gop_size = std::max(1, frame_rate.num / std::max(1, frame_rate.den));
        ctx->max_b_frames = 0;
        ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
        ctx->color_range = AVCOL_RANGE_MPEG;
        ctx->colorspace = AVCOL_SPC_BT709;
        ctx->color_primaries = AVCOL_PRI_BT709;
        ctx->color_trc = AVCOL_TRC_BT709;
        AVDictionary *opts = nullptr;
        if (std::strcmp(*name, "h264_nvenc") == 0) {
            av_dict_set(&opts, "preset", "p4", 0);
            av_dict_set(&opts, "tune", "ll", 0);
            av_dict_set(&opts, "rc", "constqp", 0);
            av_dict_set(&opts, "qp", "26", 0);
        } else if (std::strcmp(*name, "h264_mf") == 0) {
            av_dict_set(&opts, "hw_encoding", "1", 0);
            av_dict_set(&opts, "rate_control", "quality", 0);
            av_dict_set(&opts, "quality", "50", 0);
        } else if (std::strcmp(*name, "h264_amf") == 0) {
            av_dict_set(&opts, "usage", "lowlatency", 0);
            av_dict_set(&opts, "quality", "speed", 0);
            av_dict_set(&opts, "rc", "cqp", 0);
            av_dict_set(&opts, "qp_i", "26", 0);
        }
        const int status = avcodec_open2(ctx, codec, &opts);
        av_dict_free(&opts);
        if (status >= 0) {
            used = *name;
            return ctx;
        }
        avcodec_free_context(&ctx);
        if (std::strcmp(*name, "h264_mf") == 0) {
            ctx = avcodec_alloc_context3(codec);
            ctx->width = width;
            ctx->height = height;
            ctx->time_base = time_base;
            ctx->framerate = frame_rate;
            ctx->pix_fmt = AV_PIX_FMT_NV12;
            ctx->gop_size = std::max(1, frame_rate.num / std::max(1, frame_rate.den));
            ctx->color_range = AVCOL_RANGE_MPEG;
            if (avcodec_open2(ctx, codec, nullptr) >= 0) {
                used = "h264_mf_sw";
                return ctx;
            }
            avcodec_free_context(&ctx);
        }
    }
    return nullptr;
}

}  // namespace

bool video_can_remux(int codec_id, int, int format, int bits) {
    if (codec_id == AV_CODEC_ID_MPEG4 || codec_id == AV_CODEC_ID_MJPEG) return true;
    if (codec_id == AV_CODEC_ID_H264) {
        const AVPixFmtDescriptor *desc = av_pix_fmt_desc_get(static_cast<AVPixelFormat>(format));
        const int depth = bits > 0 ? bits : (desc ? desc->comp[0].depth : 8);
        const bool yuv422 = desc && desc->log2_chroma_w == 1 && desc->log2_chroma_h == 0;
        if (depth > 8 || yuv422) return false;
        return true;
    }
    const char *name = avcodec_get_name(static_cast<AVCodecID>(codec_id));
    if (in_playable(name)) return true;
    if (codec_id == AV_CODEC_ID_HEVC && (in_playable("hvc1") || in_playable("hev1") || in_playable("hevc"))) return true;
    if (codec_id == AV_CODEC_ID_AV1 && (in_playable("av01") || in_playable("av1"))) return true;
    if (codec_id == AV_CODEC_ID_VP9 && (in_playable("vp09") || in_playable("vp9"))) return true;
    return false;
}

std::string preview_encoder_name() {
    auto snap = current_caps();
    for (const auto &item : snap.adapters) {
        if (item.info.usable && !item.preview_encoder.empty()) return item.preview_encoder;
    }
    return {};
}

bool proxy_preview_video(const std::string &source, const std::vector<preview::Clip> &clips, const std::string &output,
                         std::string &error, const std::function<void(double)> &progress) {
    if (!global_prefs().preview) {
        error = "Preview GPU encoding is disabled";
        return false;
    }
    AVFormatContext *input = nullptr;
    AVDictionary *opts = nullptr;
    av_dict_set(&opts, "protocol_whitelist", "file", 0);
    int status = avformat_open_input(&input, source.c_str(), nullptr, &opts);
    av_dict_free(&opts);
    if (status < 0) {
        error = "Cannot open media: " + av_message(status);
        return false;
    }
    status = avformat_find_stream_info(input, nullptr);
    if (status < 0) {
        avformat_close_input(&input);
        error = "Cannot probe media: " + av_message(status);
        return false;
    }
    const int index = av_find_best_stream(input, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (index < 0) {
        avformat_close_input(&input);
        error = "No video stream found";
        return false;
    }
    AVStream *stream = input->streams[index];
    HwOptions prefs = global_prefs();
    Decision decision = decide_for_stream(stream, prefs, 0);
    DecodeOptions decode;
    decode.backend = decision.backend;
    decode.adapter_key = decision.adapter_key;
    decode.skip_sentinel = true;
    VideoDecoder decoder;
    if (!decoder.open(stream, decode, error)) {
        avformat_close_input(&input);
        return false;
    }
    const int src_h = stream->codecpar->height;
    const int src_w = stream->codecpar->width;
    const int out_h = std::min(src_h > 0 ? src_h : 720, 720);
    const int out_w = src_h > 0 ? std::max(2, (src_w * out_h / src_h) & ~1) : 1280;
    AVRational tb = stream->time_base.num ? stream->time_base : AVRational{1, 90000};
    AVRational fps = stream->avg_frame_rate.num ? stream->avg_frame_rate : AVRational{30, 1};
    std::string encoder_name;
    AVCodecContext *encoder = open_encoder(out_w, out_h, tb, fps, encoder_name);
    if (!encoder) {
        avformat_close_input(&input);
        error = "Não foi possível gerar o preview deste vídeo neste computador";
        return false;
    }
    AVFormatContext *out = nullptr;
    status = avformat_alloc_output_context2(&out, nullptr, "mp4", output.c_str());
    if (status < 0 || !out) {
        avcodec_free_context(&encoder);
        avformat_close_input(&input);
        error = "Cannot allocate MP4 preview: " + av_message(status);
        return false;
    }
    AVStream *vout = avformat_new_stream(out, nullptr);
    avcodec_parameters_from_context(vout->codecpar, encoder);
    vout->codecpar->codec_tag = MKTAG('a', 'v', 'c', '1');
    vout->time_base = encoder->time_base;
    if (!(out->oformat->flags & AVFMT_NOFILE)) {
        status = avio_open(&out->pb, output.c_str(), AVIO_FLAG_WRITE);
        if (status < 0) {
            avformat_free_context(out);
            avcodec_free_context(&encoder);
            avformat_close_input(&input);
            error = "Cannot create preview file: " + av_message(status);
            return false;
        }
    }
    AVDictionary *mux_opts = nullptr;
    av_dict_set(&mux_opts, "movflags", "faststart", 0);
    status = avformat_write_header(out, &mux_opts);
    av_dict_free(&mux_opts);
    if (status < 0) {
        avio_closep(&out->pb);
        avformat_free_context(out);
        avcodec_free_context(&encoder);
        avformat_close_input(&input);
        error = "Preview header failed: " + av_message(status);
        return false;
    }
    SwsContext *sws = nullptr;
    AVFrame *scaled = av_frame_alloc();
    scaled->format = AV_PIX_FMT_NV12;
    scaled->width = out_w;
    scaled->height = out_h;
    av_frame_get_buffer(scaled, 32);
    AVPacket *op = av_packet_alloc();
    int64_t next_pts = 0;
    bool ok = true;
    for (size_t i = 0; i < clips.size() && ok; ++i) {
        const auto &clip = clips[i];
        const int64_t start = static_cast<int64_t>(std::llround(clip.start * AV_TIME_BASE));
        avformat_seek_file(input, -1, std::numeric_limits<int64_t>::min(), start, start, 0);
        decoder.flush();
        const double end = clip.start + clip.duration;
        AVPacket *packet = av_packet_alloc();
        AVFrame *frame = av_frame_alloc();
        bool eof = false;
        while (!eof && ok) {
            status = av_read_frame(input, packet);
            if (status == AVERROR_EOF) {
                decoder.send(nullptr);
                eof = true;
            } else if (status < 0) {
                error = "Read failed: " + av_message(status);
                ok = false;
                break;
            } else {
                if (packet->stream_index != index) {
                    av_packet_unref(packet);
                    continue;
                }
                if (decoder.send(packet) < 0) {
                    av_packet_unref(packet);
                    continue;
                }
                av_packet_unref(packet);
            }
            for (;;) {
                const int got = decoder.receive(frame);
                if (got == AVERROR(EAGAIN) || got == AVERROR_EOF) break;
                if (got < 0) {
                    ok = false;
                    error = "Decode failed";
                    break;
                }
                const double t = frame->best_effort_timestamp != AV_NOPTS_VALUE
                                     ? frame->best_effort_timestamp * av_q2d(stream->time_base)
                                     : (frame->pts != AV_NOPTS_VALUE ? frame->pts * av_q2d(stream->time_base) : clip.start);
                if (t + 0.001 < clip.start) {
                    av_frame_unref(frame);
                    continue;
                }
                if (t >= end) {
                    av_frame_unref(frame);
                    eof = true;
                    break;
                }
                sws = sws_getCachedContext(sws, frame->width, frame->height, static_cast<AVPixelFormat>(frame->format),
                                           out_w, out_h, AV_PIX_FMT_NV12, SWS_BILINEAR, nullptr, nullptr, nullptr);
                if (!sws || sws_scale(sws, frame->data, frame->linesize, 0, frame->height, scaled->data, scaled->linesize) <=
                                0) {
                    error = "scale_failed";
                    ok = false;
                    av_frame_unref(frame);
                    break;
                }
                scaled->pts = next_pts;
                next_pts += av_rescale_q(1, av_inv_q(fps), encoder->time_base);
                scaled->pict_type = AV_PICTURE_TYPE_NONE;
                if (avcodec_send_frame(encoder, scaled) < 0) {
                    error = "encode_failed";
                    ok = false;
                    av_frame_unref(frame);
                    break;
                }
                while (avcodec_receive_packet(encoder, op) >= 0) {
                    av_packet_rescale_ts(op, encoder->time_base, vout->time_base);
                    op->stream_index = vout->index;
                    if (av_interleaved_write_frame(out, op) < 0) {
                        error = "Preview write failed";
                        ok = false;
                    }
                    av_packet_unref(op);
                }
                av_frame_unref(frame);
            }
        }
        av_frame_free(&frame);
        av_packet_free(&packet);
        if (progress) progress(static_cast<double>(i + 1) / static_cast<double>(clips.size()));
    }
    avcodec_send_frame(encoder, nullptr);
    while (avcodec_receive_packet(encoder, op) >= 0) {
        av_packet_rescale_ts(op, encoder->time_base, vout->time_base);
        op->stream_index = vout->index;
        av_interleaved_write_frame(out, op);
        av_packet_unref(op);
    }
    av_write_trailer(out);
    av_packet_free(&op);
    av_frame_free(&scaled);
    if (sws) sws_freeContext(sws);
    avio_closep(&out->pb);
    avformat_free_context(out);
    avcodec_free_context(&encoder);
    avformat_close_input(&input);
    return ok;
}

}  // namespace audioswitch::hw

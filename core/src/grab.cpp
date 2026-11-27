// Extrai um quadro no timestamp pedido, como o CLI do legado:
//   ffmpeg -ss T -i V -vframes 1 -vf "scale=W:H:force_original_aspect_ratio=decrease,
//          pad=W:H:(ow-iw)/2:(oh-ih)/2:black" -q:v 2 out.png
// Replica seek, ts_offset, trim=starti=0 (accurate_seek) e o grafo scale+pad+format PNG.

#include "ffmpeg_util.hpp"
#include "hw/hw_policy.hpp"
#include "hw/video_decoder.hpp"
#include "visual.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <string>

extern "C" {
#include <libavutil/mathematics.h>
#include <libavutil/parseutils.h>
}

namespace audioswitch::visual {
namespace {

using ffutil::av_message;
using ffutil::build_graph;
using ffutil::CodecPtr;
using ffutil::FormatPtr;
using ffutil::FrameParams;
using ffutil::FramePtr;
using ffutil::frame_to_gray;
using ffutil::GraphPtr;
using ffutil::PacketPtr;
using ffutil::png_format_list;

class Grabber {
public:
    explicit Grabber(const GrabRequest &request) : request_(request) {}

    GrabResult run() {
        GrabResult result;
        result_ = &result;
        if (!open()) return result;
        if (!seek()) return result;
        if (!read_one()) return result;
        return result;
    }

private:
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

        const int index = av_find_best_stream(input_.get(), AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
        if (index < 0) return fail("No video stream found");
        stream_ = input_->streams[index];
        audioswitch::hw::HwOptions prefs = audioswitch::hw::global_prefs();
        if (!request_.hwaccel.empty() && request_.hwaccel != "inherit") prefs.mode = request_.hwaccel;
        if (!request_.gpu_adapter.empty()) prefs.adapter_key = request_.gpu_adapter;
        prefs.require_gpu = request_.require_gpu;
        const auto decision = audioswitch::hw::decide_for_stream(stream_, prefs, request_.seek_interval);
        audioswitch::hw::DecodeOptions decode;
        decode.backend = decision.backend;
        decode.adapter_key = decision.adapter_key;
        decode.require_gpu = request_.require_gpu;
        decode.wait_session = prefs.mode == "gpu" || request_.require_gpu;
        decode.skip_sentinel = true;
        std::string decode_error;
        if (!video_.open(stream_, decode, decode_error)) return fail(decode_error);

        png_ = avcodec_find_encoder(AV_CODEC_ID_PNG);
        if (!png_) return fail("PNG encoder is not available in this FFmpeg build");
        png_formats_ = png_format_list(png_);
        if (png_formats_.empty()) return fail("PNG encoder reports no pixel formats");
        return true;
    }

    bool seek() {
        // O legado passa -ss com "%.6f"; o CLI faz av_parse_time(..., duration=1).
        char text[64];
        std::snprintf(text, sizeof(text), "%.6f", request_.time);
        int64_t start_time = AV_NOPTS_VALUE;
        if (av_parse_time(&start_time, text, 1) < 0) {
            start_time = static_cast<int64_t>(std::llrint(request_.time * AV_TIME_BASE));
        }

        int64_t timestamp = start_time;
        if (input_->start_time != AV_NOPTS_VALUE) timestamp += input_->start_time;

        int64_t seek_timestamp = timestamp;
        if (input_->iformat && !(input_->iformat->flags & AVFMT_SEEK_TO_PTS)) {
            bool delay = false;
            for (unsigned i = 0; i < input_->nb_streams; ++i) {
                if (input_->streams[i]->codecpar && input_->streams[i]->codecpar->video_delay) {
                    delay = true;
                    break;
                }
            }
            if (delay) seek_timestamp -= 3 * AV_TIME_BASE / 23;
        }
        const int status = avformat_seek_file(input_.get(), -1, std::numeric_limits<int64_t>::min(), seek_timestamp,
                                              seek_timestamp, 0);
        if (status < 0) {
            // O CLI avisa e segue; aqui o seek falho deixaria o demuxer no find_stream_info.
            return fail("Cannot seek: " + av_message(status));
        }
        video_.flush();
        ts_offset_ = -timestamp;  // copy_ts desligado: ts_offset = - (ss + start_time)
        return true;
    }

    bool ensure_graph(const AVFrame *frame) {
        const FrameParams params = FrameParams::of(frame);
        if (graph_ && params == params_) return true;
        char description[768];
        std::snprintf(description, sizeof(description),
                      "trim=starti=0,scale=%d:%d:force_original_aspect_ratio=decrease,"
                      "pad=%d:%d:(ow-iw)/2:(oh-ih)/2:black,format=pix_fmts=%s",
                      request_.width, request_.height, request_.width, request_.height, png_formats_.c_str());
        const std::string error = build_graph(graph_, source_, sink_, params, stream_->time_base, description);
        if (!error.empty()) return fail(error);
        params_ = params;
        return true;
    }

    bool take_filtered(AVFrame *decoded) {
        if (!ensure_graph(decoded)) return false;
        int status = av_buffersrc_add_frame_flags(source_, decoded, AV_BUFFERSRC_FLAG_KEEP_REF);
        if (status < 0) return fail("Cannot feed filter graph: " + av_message(status));
        FramePtr out(av_frame_alloc());
        for (;;) {
            status = av_buffersink_get_frame(sink_, out.get());
            if (status == AVERROR(EAGAIN)) return true;
            if (status == AVERROR_EOF) return true;
            if (status < 0) return fail("Filter graph failed: " + av_message(status));
            const std::string error = frame_to_gray(out.get(), result_->gray);
            av_frame_unref(out.get());
            if (!error.empty()) return fail(error);
            got_frame_ = true;
            return true;
        }
    }

    bool decode(AVPacket *packet) {
        int status = video_.send(packet);
        if (status < 0 && status != AVERROR_EOF) return fail("Decode failed: " + av_message(status));
        FramePtr frame(av_frame_alloc());
        for (;;) {
            status = video_.receive(frame.get());
            if (status == AVERROR(EAGAIN) || status == AVERROR_EOF) return true;
            if (status < 0) return fail("Decode failed: " + av_message(status));
            if (frame->pts == AV_NOPTS_VALUE && frame->best_effort_timestamp != AV_NOPTS_VALUE) {
                frame->pts = frame->best_effort_timestamp;
            }
            const bool ok = take_filtered(frame.get());
            av_frame_unref(frame.get());
            if (!ok || got_frame_) return ok;
        }
    }

    bool flush_graph() {
        if (!graph_ || !source_) return true;
        const int status = av_buffersrc_add_frame(source_, nullptr);
        if (status < 0 && status != AVERROR_EOF) return fail("Cannot flush filter graph: " + av_message(status));
        FramePtr out(av_frame_alloc());
        for (;;) {
            const int got = av_buffersink_get_frame(sink_, out.get());
            if (got == AVERROR(EAGAIN) || got == AVERROR_EOF) return true;
            if (got < 0) return fail("Filter graph failed: " + av_message(got));
            if (!got_frame_) {
                const std::string error = frame_to_gray(out.get(), result_->gray);
                if (!error.empty()) {
                    av_frame_unref(out.get());
                    return fail(error);
                }
                got_frame_ = true;
            }
            av_frame_unref(out.get());
            if (got_frame_) return true;
        }
    }

    bool read_one() {
        PacketPtr packet(av_packet_alloc());
        for (;;) {
            const int status = av_read_frame(input_.get(), packet.get());
            if (status == AVERROR_EOF) break;
            if (status < 0) return fail("Read failed: " + av_message(status));
            if (packet->stream_index != stream_->index) {
                av_packet_unref(packet.get());
                continue;
            }
            if (packet->dts != AV_NOPTS_VALUE) {
                packet->dts += av_rescale_q(ts_offset_, AV_TIME_BASE_Q, stream_->time_base);
            }
            if (packet->pts != AV_NOPTS_VALUE) {
                packet->pts += av_rescale_q(ts_offset_, AV_TIME_BASE_Q, stream_->time_base);
            }
            const bool ok = decode(packet.get());
            av_packet_unref(packet.get());
            if (!ok) return false;
            if (got_frame_) return true;
        }
        if (!decode(nullptr)) return false;
        if (!got_frame_ && !flush_graph()) return false;
        if (!got_frame_) return fail("No frame at requested timestamp");
        return true;
    }

    const GrabRequest &request_;
    GrabResult *result_ = nullptr;
    FormatPtr input_;
    audioswitch::hw::VideoDecoder video_;
    GraphPtr graph_;
    AVStream *stream_ = nullptr;
    AVFilterContext *source_ = nullptr;
    AVFilterContext *sink_ = nullptr;
    const AVCodec *png_ = nullptr;
    std::string png_formats_;
    FrameParams params_;
    int64_t ts_offset_ = 0;
    bool got_frame_ = false;
};

}  // namespace

GrabResult grab_frame(const GrabRequest &request) {
    return Grabber(request).run();
}

}  // namespace audioswitch::visual

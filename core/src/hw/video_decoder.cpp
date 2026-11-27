#include "video_decoder.hpp"

#include "hw_caps.hpp"
#include "hw_convert.hpp"
#include "hw_device.hpp"
#include "hw_policy.hpp"
#include "log_json.hpp"

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/error.h>
#include <libavutil/hwcontext.h>
#include <libavutil/pixdesc.h>
}

namespace audioswitch::hw {
namespace {

std::string av_message(int status) {
    char text[AV_ERROR_MAX_STRING_SIZE]{};
    av_strerror(status, text, sizeof(text));
    return text;
}

const char *fault_env() {
    static const char *value = std::getenv("AS_HW_FAULT");
    return value ? value : "";
}

void log_gpu_fallback(const char *cause, const std::string &adapter, int64_t frame) {
    audioswitch::diag::emit(audioswitch::diag::Level::Warning, "hw", "gpu_fallback",
                            "A decodificação na GPU parou; o restante do vídeo segue na CPU",
                            {{"cause", cause ? cause : ""}, {"adapter", adapter}, {"frame", frame}});
}

bool fault_is(const char *name) {
    const char *env = fault_env();
    return env[0] && std::strcmp(env, name) == 0;
}

struct CodecDeleter {
    void operator()(AVCodecContext *c) const { avcodec_free_context(&c); }
};
struct FrameDeleter {
    void operator()(AVFrame *f) const { av_frame_free(&f); }
};
struct PacketDeleter {
    void operator()(AVPacket *p) const { av_packet_free(&p); }
};
using CodecPtr = std::unique_ptr<AVCodecContext, CodecDeleter>;
using FramePtr = std::unique_ptr<AVFrame, FrameDeleter>;
using PacketPtr = std::unique_ptr<AVPacket, PacketDeleter>;

enum AVPixelFormat get_hw_format(AVCodecContext *ctx, const enum AVPixelFormat *pix) {
    (void)ctx;
    for (int i = 0; pix[i] != AV_PIX_FMT_NONE; ++i) {
        if (pix[i] == AV_PIX_FMT_D3D11) return AV_PIX_FMT_D3D11;
    }
    return pix[0];
}

int open_codec(CodecPtr &ctx, const AVCodec *codec, const AVCodecParameters *par, AVRational time_base, int threads,
               AVBufferRef *hw_frames, int extra_hw_frames, std::string &error) {
    ctx.reset(avcodec_alloc_context3(codec));
    if (!ctx) {
        error = "Cannot allocate decoder";
        return AVERROR(ENOMEM);
    }
    int status = avcodec_parameters_to_context(ctx.get(), par);
    if (status < 0) {
        error = "Cannot configure decoder: " + av_message(status);
        return status;
    }
    ctx->pkt_timebase = time_base;
    ctx->thread_count = threads;
    if (hw_frames) {
        ctx->hw_device_ctx = av_buffer_ref(hw_frames);
        ctx->get_format = get_hw_format;
        ctx->extra_hw_frames = extra_hw_frames > 0 ? extra_hw_frames : 4;
        ctx->thread_count = 1;
    }
    status = avcodec_open2(ctx.get(), codec, nullptr);
    if (status < 0) {
        error = "Cannot open decoder: " + av_message(status);
        ctx.reset();
    }
    return status;
}

bool planes_equal(const AVFrame *a, const AVFrame *b) {
    if (!a || !b || a->width != b->width || a->height != b->height || a->format != b->format) return false;
    const AVPixFmtDescriptor *desc = av_pix_fmt_desc_get(static_cast<AVPixelFormat>(a->format));
    if (!desc) return false;
    for (int p = 0; p < 4; ++p) {
        if (!a->data[p] || !b->data[p]) continue;
        const int h = (p == 0 || p == 3) ? a->height : AV_CEIL_RSHIFT(a->height, desc->log2_chroma_h);
        const int w = (p == 0 || p == 3) ? a->width : AV_CEIL_RSHIFT(a->width, desc->log2_chroma_w);
        const int bps = (desc->comp[0].depth > 8) ? 2 : 1;
        for (int y = 0; y < h; ++y) {
            if (std::memcmp(a->data[p] + static_cast<ptrdiff_t>(y) * a->linesize[p],
                            b->data[p] + static_cast<ptrdiff_t>(y) * b->linesize[p], static_cast<size_t>(w) * bps) != 0) {
                return false;
            }
        }
    }
    return true;
}

bool convert_hw_frame(const AVFrame *hw, AVPixelFormat target, AVFrame *out, std::string &error) {
    FramePtr transferred(av_frame_alloc());
    const int status = av_hwframe_transfer_data(transferred.get(), hw, 0);
    if (status < 0) {
        error = "hw_transfer: " + av_message(status);
        return false;
    }
    av_frame_copy_props(transferred.get(), hw);
    av_frame_apply_cropping(transferred.get(), AV_FRAME_CROP_UNALIGNED);
    if (transferred->format == target) {
        av_frame_unref(out);
        av_frame_move_ref(out, transferred.get());
        return true;
    }
    FramePtr converted(av_frame_alloc());
    converted->format = target;
    converted->width = transferred->width;
    converted->height = transferred->height;
    if (av_frame_get_buffer(converted.get(), 0) < 0) {
        error = "sw_buffer";
        return false;
    }
    PackedView src;
    src.width = transferred->width;
    src.height = transferred->height;
    src.y = transferred->data[0];
    src.uv = transferred->data[1];
    src.y_stride = transferred->linesize[0];
    src.uv_stride = transferred->linesize[1];
    PlanarView dst;
    dst.width = converted->width;
    dst.height = converted->height;
    dst.y = converted->data[0];
    dst.u = converted->data[1];
    dst.v = converted->data[2];
    dst.y_stride = converted->linesize[0];
    dst.u_stride = converted->linesize[1];
    dst.v_stride = converted->linesize[2];
    bool ok = false;
    if (transferred->format == AV_PIX_FMT_NV12 &&
        (target == AV_PIX_FMT_YUV420P || target == AV_PIX_FMT_YUVJ420P)) {
        ok = nv12_to_yuv420(src, dst, true, error);
    } else if (transferred->format == AV_PIX_FMT_P010 && target == AV_PIX_FMT_YUV420P10LE) {
        ok = p010_to_yuv420p10(src, dst, false, error);
    } else if (transferred->format == AV_PIX_FMT_Y210 && target == AV_PIX_FMT_YUV422P10LE) {
        ok = y210_to_yuv422p10(src, dst, error);
    } else if (transferred->format == AV_PIX_FMT_XV30 && target == AV_PIX_FMT_YUV444P10LE) {
        ok = y410_to_yuv444p10(src, dst, error);
    } else {
        error = "unsupported_surface";
        return false;
    }
    if (!ok) return false;
    av_frame_copy_props(converted.get(), transferred.get());
    converted->format = target;
    av_frame_unref(out);
    av_frame_move_ref(out, converted.get());
    return true;
}

const char *codec_name(AVCodecID id) {
    const char *name = avcodec_get_name(id);
    return name ? name : "";
}

int bit_depth_of(const AVCodecParameters *par) {
    const AVPixFmtDescriptor *desc = av_pix_fmt_desc_get(static_cast<AVPixelFormat>(par->format));
    if (desc && desc->comp[0].depth > 0) return desc->comp[0].depth;
    if (par->bits_per_raw_sample > 0) return par->bits_per_raw_sample;
    return 8;
}

std::string chroma_of(const AVCodecParameters *par) {
    const AVPixFmtDescriptor *desc = av_pix_fmt_desc_get(static_cast<AVPixelFormat>(par->format));
    if (!desc) return "420";
    if (desc->log2_chroma_w == 0 && desc->log2_chroma_h == 0) return "444";
    if (desc->log2_chroma_w == 1 && desc->log2_chroma_h == 0) return "422";
    return "420";
}

}  // namespace

struct VideoDecoder::Impl {
    CodecPtr gpu;
    CodecPtr cpu;
    AVBufferRef *hw_device = nullptr;
    DeviceHandle device;
    std::string adapter_key;
    AVPixelFormat target = AV_PIX_FMT_NONE;
    int sentinel_left = 8;
    bool gpu_active = false;
    bool require_gpu = false;
    std::string last_error;
    std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
    int64_t frames = 0;
    int fallbacks = 0;
    std::string reason;
    std::string adapter_name;
    bool session_held = false;
    bool format_checked = false;
    bool surfaces_rejected = false;
    int extra_frames = 0;
    AVCodecParameters *par = nullptr;
    const AVCodec *codec = nullptr;
    AVRational time_base{};
};

VideoDecoder::VideoDecoder() : impl_(new Impl) {}

VideoDecoder::~VideoDecoder() {
    if (!impl_) return;
    if (impl_->session_held) release_session(impl_->adapter_key);
    if (impl_->hw_device) av_buffer_unref(&impl_->hw_device);
    clear_open_session_marker();
    delete impl_;
}

bool VideoDecoder::open(AVStream *stream, const DecodeOptions &options, std::string &error) {
    if (!stream || !stream->codecpar) {
        error = "No video stream found";
        return false;
    }
    impl_->codec = avcodec_find_decoder(stream->codecpar->codec_id);
    if (!impl_->codec) {
        if (stream->codecpar->codec_id == AV_CODEC_ID_AV1) {
            error = "Este vídeo usa AV1, que precisa de uma GPU compatível neste computador";
            report_.reason = "unsupported_codec";
            return false;
        }
        error = "No decoder for this video codec";
        return false;
    }
    impl_->par = stream->codecpar;
    impl_->time_base = stream->time_base;
    impl_->require_gpu = options.require_gpu;
    impl_->sentinel_left = options.skip_sentinel ? 0 : 8;
    impl_->adapter_key = options.adapter_key;
    impl_->reason = options.backend == Backend::D3D11va ? "user_gpu" : "user_cpu";

    if (fault_is("open") && options.backend == Backend::D3D11va) {
        if (options.require_gpu) {
            error = "GPU required but AS_HW_FAULT=open";
            return false;
        }
        impl_->reason = "fallback_runtime";
        impl_->fallbacks = 1;
    }

    auto open_cpu = [&]() -> bool {
        std::string local;
        if (open_codec(impl_->cpu, impl_->codec, impl_->par, impl_->time_base, options.cpu_threads, nullptr, 0, local) < 0) {
            error = local;
            return false;
        }
        impl_->gpu_active = false;
        report_.backend = Backend::Cpu;
        report_.reason = impl_->reason;
        report_.adapter_key = {};
        report_.adapter_name = {};
        return true;
    };

    if (options.backend != Backend::D3D11va || fault_is("open")) {
        impl_->reason = options.backend == Backend::D3D11va ? "fallback_runtime" : impl_->reason;
        return open_cpu();
    }

    load_cache();
    const auto caps = current_caps();
    AdapterInfo info;
    for (const auto &item : caps.adapters) {
        if (item.info.key == options.adapter_key) info = item.info;
    }
    if (info.key.empty()) {
        impl_->reason = "adapter_unavailable";
        if (options.require_gpu) {
            error = "GPU adapter is not available";
            return false;
        }
        return open_cpu();
    }
    const int limit = default_sessions(info, global_prefs());
    if (!acquire_session(info.key, limit, options.require_gpu || options.wait_session, 30000)) {
        impl_->reason = "busy";
        if (options.require_gpu) {
            error = "GPU session busy";
            return false;
        }
        return open_cpu();
    }
    impl_->session_held = true;
    impl_->adapter_name = info.name;
    set_open_session_marker(info.key, codec_name(impl_->par->codec_id));
    if (!open_device(info, impl_->device, error)) {
        release_session(info.key);
        impl_->session_held = false;
        impl_->reason = "fallback_runtime";
        impl_->fallbacks = 1;
        if (options.require_gpu) return false;
        error.clear();
        return open_cpu();
    }
    impl_->hw_device = wrap_hw_device(impl_->device.device, error);
    if (!impl_->hw_device) {
        release_session(info.key);
        impl_->session_held = false;
        impl_->reason = "fallback_runtime";
        impl_->fallbacks = 1;
        if (options.require_gpu) return false;
        error.clear();
        return open_cpu();
    }
    std::string budget = global_prefs().memory_budget;
    if (const char *forced = std::getenv("AS_HW_MEMORY_BUDGET"); forced && forced[0]) budget = forced;
    const int requested = extra_hw_frames_for(impl_->par->width, impl_->par->height, bit_depth_of(impl_->par),
                                              info.dedicated_mib, budget);
    std::string local;
    int extra = requested;
    auto try_gpu = [&](int extra_frames) {
        return open_codec(impl_->gpu, impl_->codec, impl_->par, impl_->time_base, 1, impl_->hw_device, extra_frames,
                          local) >= 0;
    };
    if (!try_gpu(extra) && extra > 32) {
        extra = 32;
        try_gpu(extra);
    }
    if (!impl_->gpu && extra > 4) {
        extra = 4;
        try_gpu(extra);
    }
    if (!impl_->gpu) {
        av_buffer_unref(&impl_->hw_device);
        release_session(info.key);
        impl_->session_held = false;
        impl_->reason = "fallback_runtime";
        impl_->fallbacks = 1;
        if (options.require_gpu) {
            error = local;
            return false;
        }
        return open_cpu();
    }
    report_.extra_hw_frames = extra;
    impl_->extra_frames = extra;
    if (impl_->sentinel_left > 0) {
        if (open_codec(impl_->cpu, impl_->codec, impl_->par, impl_->time_base, options.cpu_threads, nullptr, 0, local) < 0) {
            impl_->cpu.reset();
            impl_->sentinel_left = 0;
        }
    }
    impl_->gpu_active = true;
    report_.backend = Backend::D3D11va;
    report_.adapter_key = info.key;
    report_.adapter_name = info.name;
    report_.reason = impl_->reason;
    return true;
}

int VideoDecoder::send(const AVPacket *packet) {
    AVCodecContext *ctx = impl_->gpu_active ? impl_->gpu.get() : impl_->cpu.get();
    if (!ctx) return AVERROR(EINVAL);
    if (impl_->gpu_active && impl_->cpu && impl_->sentinel_left > 0) {
        avcodec_send_packet(impl_->cpu.get(), packet);
    }
    return avcodec_send_packet(ctx, packet);
}

int VideoDecoder::receive(AVFrame *out) {
    AVCodecContext *ctx = impl_->gpu_active ? impl_->gpu.get() : impl_->cpu.get();
    if (!ctx) return AVERROR(EINVAL);
    FramePtr decoded(av_frame_alloc());
    const int status = avcodec_receive_frame(ctx, decoded.get());
    if (status < 0) return status;
    if (decoded->flags & AV_FRAME_FLAG_CORRUPT || decoded->decode_error_flags) {
        impl_->reason = "fallback_runtime";
        impl_->fallbacks += 1;
        if (impl_->require_gpu) return AVERROR_INVALIDDATA;
        if (impl_->gpu_active) {
            log_gpu_fallback("corrupt_frame", impl_->adapter_name, impl_->frames);
            impl_->gpu_active = false;
            impl_->gpu.reset();
            if (!impl_->cpu) {
                std::string error;
                open_codec(impl_->cpu, impl_->codec, impl_->par, impl_->time_base, 0, nullptr, 0, error);
            }
            report_.backend = Backend::Cpu;
            report_.reason = impl_->reason;
            report_.fallbacks = impl_->fallbacks;
            return AVERROR(EAGAIN);
        }
    }
    if (impl_->gpu_active && !impl_->format_checked) {
        impl_->format_checked = true;
        if (decoded->format != AV_PIX_FMT_D3D11) {
            impl_->surfaces_rejected = true;
            impl_->reason = "fallback_runtime";
            impl_->fallbacks += 1;
            const char *name = av_get_pix_fmt_name(static_cast<AVPixelFormat>(decoded->format));
            audioswitch::diag::emit(audioswitch::diag::Level::Warning, "hw", "hw_surfaces_rejected",
                       "O driver recusou o pool de superfícies; o vídeo está sendo decodificado na CPU",
                       {{"adapter", impl_->adapter_name},
                        {"extraHwFrames", impl_->extra_frames},
                        {"format", name ? name : ""}});
        }
    }
    if (impl_->gpu_active && decoded->format == AV_PIX_FMT_D3D11) {
        if (impl_->target == AV_PIX_FMT_NONE) {
            if (impl_->cpu) {
                FramePtr cpu_frame(av_frame_alloc());
                const int cpu_status = avcodec_receive_frame(impl_->cpu.get(), cpu_frame.get());
                if (cpu_status >= 0) impl_->target = static_cast<AVPixelFormat>(cpu_frame->format);
            }
            if (impl_->target == AV_PIX_FMT_NONE) {
                impl_->target = AV_PIX_FMT_YUV420P;
                if (decoded->hw_frames_ctx) {
                    auto *frames = reinterpret_cast<AVHWFramesContext *>(decoded->hw_frames_ctx->data);
                    if (frames->sw_format == AV_PIX_FMT_P010) impl_->target = AV_PIX_FMT_YUV420P10LE;
                }
            }
        }
        std::string error;
        if (!convert_hw_frame(decoded.get(), impl_->target, out, error)) {
            log_gpu_fallback(error.c_str(), impl_->adapter_name, impl_->frames);
            impl_->reason = "fallback_runtime";
            impl_->fallbacks += 1;
            report_.reason = impl_->reason;
            report_.fallbacks = impl_->fallbacks;
            impl_->gpu_active = false;
            if (impl_->require_gpu) return AVERROR_INVALIDDATA;
            return AVERROR(EAGAIN);
        }
        if (impl_->cpu && impl_->sentinel_left > 0) {
            FramePtr cpu_frame(av_frame_alloc());
            const int cpu_status = avcodec_receive_frame(impl_->cpu.get(), cpu_frame.get());
            if (cpu_status >= 0) {
                if (impl_->target == AV_PIX_FMT_NONE) impl_->target = static_cast<AVPixelFormat>(cpu_frame->format);
                if (!planes_equal(out, cpu_frame.get())) {
                    StreamSpec spec;
                    spec.codec = codec_name(impl_->par->codec_id);
                    spec.bit_depth = bit_depth_of(impl_->par);
                    spec.chroma = chroma_of(impl_->par);
                    spec.width = impl_->par->width;
                    spec.height = impl_->par->height;
                    quarantine(impl_->adapter_key, spec, "parity_failed");
                    impl_->reason = "parity_failed";
                    impl_->fallbacks += 1;
                    impl_->gpu_active = false;
                    report_.backend = Backend::Cpu;
                    report_.reason = impl_->reason;
                    report_.fallbacks = impl_->fallbacks;
                    if (impl_->require_gpu) return AVERROR_INVALIDDATA;
                    av_frame_unref(out);
                    av_frame_ref(out, cpu_frame.get());
                }
                impl_->sentinel_left -= 1;
                if (impl_->sentinel_left <= 0) impl_->cpu.reset();
            }
        }
    } else {
        av_frame_unref(out);
        av_frame_move_ref(out, decoded.get());
        if (impl_->target == AV_PIX_FMT_NONE) impl_->target = static_cast<AVPixelFormat>(out->format);
    }
    impl_->frames += 1;
    report_.frames = impl_->frames;
    report_.decode_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - impl_->started).count();
    report_.sw_format = av_get_pix_fmt_name(impl_->target) ? av_get_pix_fmt_name(impl_->target) : "";
    report_.fallbacks = impl_->fallbacks;
    report_.reason = impl_->reason;
    if (impl_->gpu_active && !impl_->surfaces_rejected) {
        report_.backend = Backend::D3D11va;
        report_.adapter_key = impl_->adapter_key;
        report_.adapter_name = impl_->adapter_name;
    } else {
        report_.backend = Backend::Cpu;
    }
    return 0;
}

void VideoDecoder::flush() {
    if (impl_->gpu) avcodec_flush_buffers(impl_->gpu.get());
    if (impl_->cpu) avcodec_flush_buffers(impl_->cpu.get());
}

Decision decide_for_stream(AVStream *stream, const HwOptions &options, double seek_interval) {
    StreamSpec spec;
    if (stream && stream->codecpar) {
        spec.codec = codec_name(stream->codecpar->codec_id);
        spec.profile = std::to_string(stream->codecpar->profile);
        spec.bit_depth = bit_depth_of(stream->codecpar);
        spec.chroma = chroma_of(stream->codecpar);
        spec.width = stream->codecpar->width;
        spec.height = stream->codecpar->height;
        if (stream->avg_frame_rate.num && stream->avg_frame_rate.den) {
            spec.fps = av_q2d(stream->avg_frame_rate);
        }
    }
    spec.seek_interval = seek_interval;
    load_cache();
    RuntimeState runtime;
    runtime.on_battery = on_battery();
    runtime.cpu_logical = cpu_logical_count();
    HwOptions resolved = options;
    if (resolved.cpu_logical <= 0) resolved.cpu_logical = runtime.cpu_logical;
    CapsSnapshot caps = current_caps();
    if (const auto *test = test_snapshot()) caps = *test;
    return decide(spec, resolved, caps, runtime);
}

}  // namespace audioswitch::hw

#pragma once

#include "hw_types.hpp"

#include <string>

struct AVStream;
struct AVPacket;
struct AVFrame;

namespace audioswitch::hw {

struct DecodeOptions {
    Backend backend = Backend::Cpu;
    std::string adapter_key;
    int cpu_threads = 0;
    bool require_gpu = false;
    bool wait_session = false;
    bool skip_sentinel = false;
};

class VideoDecoder {
public:
    VideoDecoder();
    ~VideoDecoder();
    VideoDecoder(const VideoDecoder &) = delete;
    VideoDecoder &operator=(const VideoDecoder &) = delete;

    bool open(AVStream *stream, const DecodeOptions &options, std::string &error);
    int send(const AVPacket *packet);
    int receive(AVFrame *out);
    void flush();
    DecodeReport report() const { return report_; }

private:
    struct Impl;
    Impl *impl_ = nullptr;
    DecodeReport report_;
};

Decision decide_for_stream(AVStream *stream, const HwOptions &options, double seek_interval = 0);

}  // namespace audioswitch::hw

#pragma once

// Extracao PCM, atempo iterativo, concatenacao, atraso e extracao de legendas.
// Porta process_segment_iteratively / run_progressive_sync_iterative / sync_subtitles
// do AVSync.py v18.1. Depende de libavcodec, libavfilter (atempo) e libswresample.

#include "subtitles.hpp"
#include "wav.hpp"

#include <functional>
#include <string>
#include <vector>

namespace audioswitch::audio {

struct ExtractAudioRequest {
    std::string path;
    int stream_index = -1;
    int sample_rate = kDefaultRate;
    int channels = kDefaultChannels;
    std::string output;
    std::function<void(double)> progress;
    std::function<bool()> cancel;
    double start = 0;
    double end = -1;
};

struct ExtractAudioResult {
    bool ok = false;
    std::string error;
    Pcm pcm;
    int stream_index = -1;
    std::string language;
    std::string codec;
};

struct SegmentSpec {
    double ref_start = 0;
    double ref_end = 0;
    double foreign_start = 0;
    double foreign_end = 0;
};

struct SegmentReport {
    int index = 0;
    double target = 0;
    double duration = 0;
    double speed = 1;
    int iterations = 0;
    double diff_ms = 0;
    bool corrected = false;
};

struct SyncRequest {
    std::string foreign_wav;
    std::string output;
    std::vector<std::pair<double, double>> anchors;  // (ref, foreign)
    double first_adjust_ms = 0;
    double last_adjust_ms = 0;
    int max_iterations = 3;
    double target_precision_ms = 5;
    std::function<bool()> cancel;
    std::function<void(double)> progress;
};

struct SyncResult {
    bool ok = false;
    std::string error;
    double duration = 0;       // WAV final, com atraso
    double content_duration = 0;
    double expected = 0;
    double delay_seconds = 0;
    int delay_ms = 0;
    int sample_rate = kDefaultRate;
    int channels = kDefaultChannels;
    int64_t samples = 0;
    std::vector<SegmentReport> segments;
};

struct SubtitleFile {
    std::string path;
    std::string language;
    std::string codec;
    std::string format;
    int original_index = -1;
    bool passthrough = false;
    int kept = 0;
    int dropped = 0;
};

struct ExtractSubtitlesRequest {
    std::string path;
    std::string output_dir;
    std::vector<std::pair<double, double>> anchors;
    bool remap = true;
    std::function<bool()> cancel;
    std::function<void(double)> progress;
};

struct ExtractSubtitlesResult {
    bool ok = false;
    std::string error;
    std::vector<SubtitleFile> files;
    std::vector<subtitles::Dropped> dropped;
};

ExtractAudioResult extract_audio(const ExtractAudioRequest &request);
SyncResult sync_audio(const SyncRequest &request);
ExtractSubtitlesResult extract_subtitles(const ExtractSubtitlesRequest &request);

// Aplica atempo a um intervalo [start, end) do PCM. Usado pelos testes de diagnostico.
bool atempo_range(const Pcm &in, double start, double end, double speed, Pcm &out, std::string &error);

}  // namespace audioswitch::audio

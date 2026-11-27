#pragma once

// WAV PCM e limites de silêncio. Porta WavChunks + audio_boundaries do AVSync.py v18.1
// (limiar dBFS, normalizacao por dtype, primeiro/ultimo sample acima do limiar).

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace audioswitch::audio {

struct Pcm {
    int rate = 48000;
    int channels = 2;
    std::vector<int16_t> samples;  // intercalado
    int64_t frames() const {
        return channels ? static_cast<int64_t>(samples.size() / channels) : 0;
    }
};

struct Bounds {
    bool ok = false;
    bool found = false;
    std::string error;
    double start = 0;
    double end = 0;
    int64_t start_sample = 0;
    int64_t end_sample = 0;  // exclusivo, como o legado (last + 1)
    int rate = 0;
    int channels = 0;
};

bool read_wav(const std::string &path, Pcm &pcm, std::string &error);
bool write_wav(const std::string &path, const Pcm &pcm, std::string &error);
Bounds audio_bounds(const Pcm &pcm, double threshold_db, const std::function<void(double)> &progress = {});
Bounds audio_bounds_file(const std::string &path, double threshold_db);

const int kDefaultRate = 48000;
const int kDefaultChannels = 2;
const double kMinAtempo = 0.5;
const double kMaxAtempo = 100.0;
const double kMinDelayS = 0.001;

double clamp_atempo(double speed);
// Proxima velocidade do laco iterativo do legado (dampening).
double next_atempo(double current_speed, double processed_duration, double ref_duration);

}  // namespace audioswitch::audio

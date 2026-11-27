#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace audioswitch::preview {

constexpr int kClipCount = 6;
constexpr double kClipDuration = 10.0;

struct CueHint {
    double start = 0;
    double end = 0;
    std::string speaker;
};

struct SelectRequest {
    double duration = 0;
    std::vector<CueHint> cues;
    double speech_start = 0;
    double speech_end = 0;
    uint32_t seed = 1;
    std::function<double(double start, double duration)> density;
};

struct Clip {
    double start = 0;
    double duration = 10;
};

struct SelectResult {
    std::vector<Clip> clips;
};

SelectResult select_clips(const SelectRequest &request);
double cue_overlap(double start, double end, const std::vector<CueHint> &cues);
int speaker_turns(double start, double end, const std::vector<CueHint> &cues);
uint32_t seed_from_text(const std::string &text);

}  // namespace audioswitch::preview

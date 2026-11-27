#include "preview_select.hpp"

#include <algorithm>
#include <cmath>
#include <random>

namespace audioswitch::preview {
namespace {

double clamp(double value, double lo, double hi) {
    return std::min(hi, std::max(lo, value));
}

std::pair<double, double> usable_span(const SelectRequest &request) {
    double start = 0;
    double end = std::max(0.0, request.duration);
    if (request.speech_end > request.speech_start + 1.0) {
        start = std::max(0.0, request.speech_start);
        end = std::min(end, request.speech_end);
    }
    if (!request.cues.empty()) {
        double first = request.cues.front().start;
        double last = request.cues.front().end;
        for (const auto &cue : request.cues) {
            first = std::min(first, cue.start);
            last = std::max(last, cue.end);
        }
        start = std::max(start, std::max(0.0, first - 1.0));
        end = std::min(end, std::min(request.duration, last + 2.0));
    } else if (request.duration > 180) {
        start = std::max(start, std::min(90.0, request.duration * 0.04));
        end = std::min(end, std::max(start + 10.0, request.duration * 0.96));
    }
    if (end - start < 1.0) {
        start = 0;
        end = request.duration;
    }
    return {start, end};
}

double score_window(double start, double duration, double region_mid, const SelectRequest &request,
                    std::mt19937 &rng) {
    const double end = start + duration;
    double score = cue_overlap(start, end, request.cues) * 4.0;
    score += speaker_turns(start, end, request.cues) * 2.5;
    score -= std::abs((start + end) * 0.5 - region_mid) / std::max(duration, 1.0) * 0.35;
    if (start < 8.0 && request.duration > 120) score -= 1.5;
    if (end > request.duration - 12.0 && request.duration > 120) score -= 1.2;
    std::uniform_real_distribution<double> jitter(0.0, 0.12);
    score += jitter(rng);
    if (request.density) score += request.density(start, duration) * 8.0;
    return score;
}

}  // namespace

uint32_t seed_from_text(const std::string &text) {
    uint32_t seed = 2166136261u;
    for (unsigned char ch : text) {
        seed ^= ch;
        seed *= 16777619u;
    }
    return seed ? seed : 1;
}

double cue_overlap(double start, double end, const std::vector<CueHint> &cues) {
    double total = 0;
    for (const auto &cue : cues) {
        const double a = std::max(start, cue.start);
        const double b = std::min(end, cue.end);
        if (b > a) total += b - a;
    }
    return total;
}

int speaker_turns(double start, double end, const std::vector<CueHint> &cues) {
    std::vector<CueHint> inside;
    for (const auto &cue : cues) {
        if (cue.end > start && cue.start < end) inside.push_back(cue);
    }
    std::sort(inside.begin(), inside.end(), [](const CueHint &a, const CueHint &b) { return a.start < b.start; });
    int turns = 0;
    for (size_t i = 1; i < inside.size(); ++i) {
        const double gap = inside[i].start - inside[i - 1].end;
        const bool named = !inside[i].speaker.empty() && !inside[i - 1].speaker.empty() &&
                           inside[i].speaker != inside[i - 1].speaker;
        if (named || (gap >= 0.35 && gap <= 2.8)) ++turns;
    }
    return turns;
}

SelectResult select_clips(const SelectRequest &request) {
    SelectResult result;
    if (request.duration <= 0) return result;
    const auto span = usable_span(request);
    const double usable = span.second - span.first;
    if (usable <= 0) return result;

    double clip_dur = std::min(kClipDuration, request.duration);
    if (usable < clip_dur) clip_dur = usable;
    int count = 1;
    if (clip_dur >= kClipDuration - 0.01) {
        count = std::min(kClipCount, std::max(1, static_cast<int>(std::floor(usable / clip_dur))));
    }
    std::mt19937 rng(request.seed ? request.seed : 1);

    double cursor = span.first;
    for (int i = 0; i < count; ++i) {
        const int left = count - i;
        const double remain = span.second - cursor;
        if (remain < 0.5) break;
        double region_end = cursor + remain / left;
        if (region_end - cursor < clip_dur) region_end = std::min(span.second, cursor + clip_dur);
        const double region_start = cursor;
        const double region_len = region_end - region_start;
        const double region_mid = (region_start + region_end) * 0.5;
        const double max_start = std::max(region_start, region_end - clip_dur);

        std::vector<double> candidates;
        if (region_len <= clip_dur + 0.05) {
            candidates.push_back(region_start);
        } else {
            const double pads[3] = {0.12, 0.42, 0.72};
            for (double pad : pads) {
                candidates.push_back(clamp(region_start + region_len * pad, region_start, max_start));
            }
            for (const auto &cue : request.cues) {
                if (cue.end <= region_start || cue.start >= region_end) continue;
                const double aligned = clamp(cue.start - 0.35, region_start, max_start);
                candidates.push_back(aligned);
            }
        }

        double best_start = candidates.front();
        double best_score = -1e9;
        for (double start : candidates) {
            start = clamp(start, region_start, max_start);
            const double score = score_window(start, clip_dur, region_mid, request, rng);
            if (score > best_score) {
                best_score = score;
                best_start = start;
            }
        }
        best_start = std::max(best_start, cursor);
        if (best_start + clip_dur > span.second) best_start = std::max(span.first, span.second - clip_dur);
        Clip clip;
        clip.start = best_start;
        clip.duration = std::min(clip_dur, std::max(0.5, span.second - best_start));
        if (!result.clips.empty()) {
            const double prev_end = result.clips.back().start + result.clips.back().duration;
            if (clip.start < prev_end) {
                clip.start = prev_end;
                clip.duration = std::min(clip.duration, span.second - clip.start);
            }
        }
        if (clip.duration < 0.5) break;
        result.clips.push_back(clip);
        cursor = clip.start + clip.duration + 0.25;
    }
    return result;
}

}  // namespace audioswitch::preview

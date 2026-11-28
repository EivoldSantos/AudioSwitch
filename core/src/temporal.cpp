#include "temporal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numeric>
#include <set>

namespace audioswitch::temporal {

const char *origin_name(Origin origin) {
    switch (origin) {
        case Origin::Visual: return "visual";
        case Origin::Manual: return "manual";
        case Origin::Boundary: return "boundary";
    }
    return "visual";
}

namespace {

bool is_space(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

std::string strip(const std::string &text) {
    size_t begin = 0, end = text.size();
    while (begin < end && is_space(text[begin])) ++begin;
    while (end > begin && is_space(text[end - 1])) --end;
    return text.substr(begin, end - begin);
}

std::vector<std::string> split(const std::string &text, char separator) {
    std::vector<std::string> parts;
    size_t start = 0;
    while (true) {
        const auto position = text.find(separator, start);
        if (position == std::string::npos) {
            parts.push_back(text.substr(start));
            return parts;
        }
        parts.push_back(text.substr(start, position - start));
        start = position + 1;
    }
}

// Equivalente ao int() do Python para texto ASCII: espacos nas bordas, sinal
// opcional, digitos com '_' apenas entre digitos. Satura em 1e15 para nao estourar.
bool py_int(const std::string &raw, long long &value) {
    const auto text = strip(raw);
    size_t i = 0;
    bool negative = false;
    if (i < text.size() && (text[i] == '+' || text[i] == '-')) {
        negative = text[i] == '-';
        ++i;
    }
    if (i >= text.size()) return false;
    long long result = 0;
    bool previous_digit = false;
    for (; i < text.size(); ++i) {
        const char c = text[i];
        if (c >= '0' && c <= '9') {
            if (result < 1000000000000000LL) result = result * 10 + (c - '0');
            previous_digit = true;
        } else if (c == '_' && previous_digit && i + 1 < text.size() && text[i + 1] >= '0' && text[i + 1] <= '9') {
            previous_digit = false;
        } else {
            return false;
        }
    }
    value = negative ? -result : result;
    return true;
}

std::string fixed(double value, int digits) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.*f", digits, value);
    return buffer;
}

struct Item {
    double ref, foreign;
};

bool same_point(const Anchor &a, const Anchor &b) {
    return a.ref == b.ref && a.foreign == b.foreign;
}

double median_of(std::vector<double> values) {
    if (values.empty()) return 0;
    std::sort(values.begin(), values.end());
    const size_t n = values.size();
    if (n % 2) return values[n / 2];
    return 0.5 * (values[n / 2 - 1] + values[n / 2]);
}

Rejected reject(const Anchor &anchor, const char *reason, std::string detail) {
    return {anchor, reason, std::move(detail)};
}

}  // namespace

std::optional<double> parse_timestamp(const std::string &input, std::vector<std::string> &warnings) {
    const auto text = strip(input);
    const auto parts = split(text, ':');
    if (parts.size() != 4) {
        warnings.push_back("Invalid timestamp format '" + text + "' (expected HH:MM:SS:MS)");
        return std::nullopt;
    }
    long long fields[4];
    for (int i = 0; i < 4; ++i) {
        if (!py_int(parts[i], fields[i])) {
            // Mesmo texto que o legado registra a partir do ValueError do Python.
            warnings.push_back("Could not parse timestamp '" + text +
                               "': invalid literal for int() with base 10: '" + parts[i] + "'");
            return std::nullopt;
        }
    }
    const long long hours = fields[0], minutes = fields[1], seconds = fields[2], milliseconds = fields[3];
    if (minutes >= 60 || seconds >= 60 || milliseconds >= 1000) {
        warnings.push_back("Invalid timestamp values in '" + text + "' (MM<60, SS<60, MS<1000)");
        return std::nullopt;
    }
    if (hours < 0 || minutes < 0 || seconds < 0 || milliseconds < 0) {
        warnings.push_back("Timestamp values must be non-negative in '" + text + "'");
        return std::nullopt;
    }
    return static_cast<double>(hours * 3600 + minutes * 60 + seconds) + static_cast<double>(milliseconds) / 1000.0;
}

ForcePointsResult parse_force_points(const std::string &input) {
    ForcePointsResult result;
    const auto text = strip(input);
    if (text.empty()) return result;
    for (const auto &raw : split(text, ',')) {
        const auto pair = strip(raw);
        if (pair.empty()) continue;
        if (pair.find('>') == std::string::npos) {
            result.warnings.push_back("Invalid sync point format '" + pair +
                                      "' (expected 'HH:MM:SS:MS>HH:MM:SS:MS'). Skipping.");
            continue;
        }
        const auto parts = split(pair, '>');
        if (parts.size() != 2) {
            result.warnings.push_back("Invalid sync point format '" + pair +
                                      "' (expected exactly 2 timestamps separated by '>'). Skipping.");
            continue;
        }
        const auto ref = parse_timestamp(parts[0], result.warnings);
        const auto foreign = parse_timestamp(parts[1], result.warnings);
        if (!ref || !foreign) {
            result.warnings.push_back("Skipping sync point '" + pair + "' due to timestamp parsing errors.");
            continue;
        }
        result.points.emplace_back(*ref, *foreign);
    }
    return result;
}

std::string format_time(double seconds) {
    if (!(seconds >= 0)) return "00:00:00:000";  // negativos e NaN, como o legado para None/negativo
    const auto whole = static_cast<long long>(seconds);
    const auto milliseconds = static_cast<long long>((seconds - static_cast<double>(whole)) * 1000);
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%02lld:%02lld:%02lld:%03lld", whole / 3600, (whole % 3600) / 60,
                  whole % 60, milliseconds);
    return buffer;
}

std::vector<Conflict> validate_anchors(const std::vector<Anchor> &anchors, std::optional<double> ref_duration,
                                       std::optional<double> foreign_duration) {
    std::vector<Conflict> conflicts;
    std::vector<int> valid;
    for (int i = 0; i < static_cast<int>(anchors.size()); ++i) {
        const auto &a = anchors[i];
        if (!std::isfinite(a.ref) || !std::isfinite(a.foreign)) {
            conflicts.push_back({"not_finite", "Anchor " + std::to_string(i + 1) + " has a non-numeric time", {i}});
            continue;
        }
        const bool ref_out = a.ref < 0 || (ref_duration && a.ref > *ref_duration);
        const bool foreign_out = a.foreign < 0 || (foreign_duration && a.foreign > *foreign_duration);
        if (ref_out || foreign_out) {
            conflicts.push_back({"out_of_media",
                                 "Anchor " + std::to_string(i + 1) + " is outside the " +
                                     (ref_out && foreign_out ? "reference and foreign media"
                                                             : ref_out ? "reference media" : "foreign media"),
                                 {i}});
            continue;
        }
        valid.push_back(i);
    }
    std::stable_sort(valid.begin(), valid.end(), [&](int x, int y) {
        return anchors[x].ref != anchors[y].ref ? anchors[x].ref < anchors[y].ref
                                                : anchors[x].foreign < anchors[y].foreign;
    });
    for (size_t k = 1; k < valid.size(); ++k) {
        const int a = valid[k - 1], b = valid[k];
        const auto &first = anchors[a], &second = anchors[b];
        const auto label = std::to_string(a + 1) + " and " + std::to_string(b + 1);
        if (first.ref == second.ref || first.foreign == second.foreign) {
            conflicts.push_back({"zero_interval", "Anchors " + label + " define an interval of zero length", {a, b}});
        } else if (second.foreign < first.foreign) {
            conflicts.push_back({"non_monotonic",
                                 "Anchors " + label + " are in opposite temporal order in the two media",
                                 {a, b}});
        }
    }
    return conflicts;
}

SegmentResult compute_segments(const SegmentRequest &request) {
    SegmentResult result;
    const auto &audio = request.audio;
    const double bounds[] = {audio.ref_start, audio.ref_end, audio.foreign_start, audio.foreign_end,
                             request.min_segment_duration, request.max_duration_diff_percent};
    for (double value : bounds) {
        if (!std::isfinite(value)) {
            result.error_code = "invalid_request";
            result.error_message = "Audio bounds and limits must be finite numbers";
            return result;
        }
    }
    for (const auto &a : request.anchors) {
        if (!std::isfinite(a.ref) || !std::isfinite(a.foreign)) {
            result.error_code = "invalid_request";
            result.error_message = "Anchor times must be finite numbers";
            return result;
        }
    }
    const bool project = request.policy == Policy::Project;
    if (project && (audio.ref_end <= audio.ref_start || audio.foreign_end <= audio.foreign_start)) {
        result.error_code = "invalid_audio_bounds";
        result.error_message = "Audio content must end after it starts in both media";
        return result;
    }

    std::vector<Anchor> input;
    input.reserve(request.anchors.size());
    if (project) {
        std::vector<Anchor> manual;
        for (const auto &a : request.anchors) {
            if (a.origin == Origin::Manual) manual.push_back(a);
        }
        const auto conflicts = validate_anchors(manual, std::nullopt, std::nullopt);
        if (!conflicts.empty()) {
            result.error_code = "invalid_anchors";
            result.error_message = "Manual anchors conflict with each other";
            result.conflicts = conflicts;
            return result;
        }
        for (const auto &a : request.anchors) {
            if (a.origin != Origin::Manual) {
                const bool conflicting = std::any_of(manual.begin(), manual.end(), [&](const Anchor &m) {
                    return a.ref == m.ref || a.foreign == m.foreign ||
                           (a.ref - m.ref) * (a.foreign - m.foreign) < 0;
                });
                if (conflicting) {
                    result.rejected.push_back(reject(a, "conflicts_with_manual",
                                                     "A manual anchor takes precedence over this candidate"));
                    ++result.stats.skipped_conflict;
                    continue;
                }
            }
            input.push_back(a);
        }
    } else {
        input = request.anchors;
    }

    // Etapa 4 do legado: limites de audio como primeira e ultima ancora.
    Anchor start;
    start.ref = audio.ref_start;
    start.foreign = audio.foreign_start;
    start.origin = Origin::Boundary;
    Anchor end;
    end.ref = audio.ref_end;
    end.foreign = audio.foreign_end;
    end.origin = Origin::Boundary;

    std::vector<Anchor> all;
    all.push_back(start);
    std::set<double> forced_ref_times;
    for (const auto &a : input) {
        if (a.origin == Origin::Manual) {
            all.push_back(a);
            forced_ref_times.insert(a.ref);
            ++result.stats.manual_added;
            continue;
        }
        const bool within_ref = audio.ref_start <= a.ref && a.ref <= audio.ref_end;
        const bool within_foreign = audio.foreign_start <= a.foreign && a.foreign <= audio.foreign_end;
        if (within_ref && within_foreign) {
            all.push_back(a);
            ++result.stats.visual_added;
        } else {
            result.rejected.push_back(reject(a, "outside_audio_bounds",
                                             std::string(within_ref ? "" : "reference ") +
                                                 (!within_ref && !within_foreign ? "and " : "") +
                                                 (within_foreign ? "" : "foreign ") + "time outside audio content"));
            ++result.stats.skipped_outside;
        }
    }
    all.push_back(end);
    std::stable_sort(all.begin(), all.end(), [](const Anchor &x, const Anchor &y) {
        return x.ref != y.ref ? x.ref < y.ref : x.foreign < y.foreign;
    });
    result.stats.started_with = static_cast<int>(all.size());

    // Filtro 0: ancora visual cujo atraso (foreign-ref) e um outlier isolado.
    // Cortes reais mudam o atraso de um bloco inteiro e o MAD cresce com eles;
    // um falso match de ~10 s no meio de um offset estavel e descartado.
    {
        std::vector<double> offsets;
        for (size_t i = 1; i + 1 < all.size(); ++i) {
            if (all[i].origin == Origin::Visual) offsets.push_back(all[i].foreign - all[i].ref);
        }
        if (offsets.size() >= 5) {
            const double med = median_of(offsets);
            std::vector<double> absdev;
            absdev.reserve(offsets.size());
            for (double offset : offsets) absdev.push_back(std::fabs(offset - med));
            const double mad = median_of(std::move(absdev));
            const double limit = std::max(0.15, 6.0 * mad);
            std::vector<Anchor> filtered;
            filtered.reserve(all.size());
            filtered.push_back(all.front());
            for (size_t i = 1; i + 1 < all.size(); ++i) {
                if (all[i].origin == Origin::Visual) {
                    const double offset = all[i].foreign - all[i].ref;
                    if (std::fabs(offset - med) > limit) {
                        result.rejected.push_back(reject(
                            all[i], "offset_outlier",
                            "Offset of " + fixed(offset * 1000.0, 1) + "ms departs from median " +
                                fixed(med * 1000.0, 1) + "ms by more than " + fixed(limit * 1000.0, 0) + "ms"));
                        ++result.stats.skipped_offset_outlier;
                        continue;
                    }
                }
                filtered.push_back(all[i]);
            }
            filtered.push_back(all.back());
            all = std::move(filtered);
        }
    }

    // Filtro 1: duracao minima do segmento na referencia. Pontos forcados passam sempre.
    std::vector<Anchor> kept;
    kept.push_back(all.front());
    for (size_t i = 1; i < all.size(); ++i) {
        const double duration = all[i].ref - kept.back().ref;
        const bool forced = forced_ref_times.count(all[i].ref) > 0;
        if (forced || duration >= request.min_segment_duration) {
            kept.push_back(all[i]);
        } else if (i + 1 < all.size()) {
            result.rejected.push_back(
                reject(all[i], "min_segment_duration",
                       "Segment of " + fixed(duration, 3) + "s is shorter than " +
                           fixed(request.min_segment_duration, 3) + "s"));
            ++result.stats.skipped_short_ref;
        }
    }
    if (all.size() > 1 && !same_point(kept.back(), all.back())) {
        result.warnings.push_back("Final segment (" + fixed(all.back().ref - kept.back().ref, 2) +
                                  "s) is shorter than minimum (" + fixed(request.min_segment_duration, 1) +
                                  "s), but keeping final endpoint.");
        kept.push_back(all.back());
    }

    // Filtro 2: diferenca percentual maxima. Mede o segmento que seria renderizado
    // (contra a ultima ancora aceita), nao contra um vizinho ja rejeitado.
    std::vector<Anchor> final_anchors;
    final_anchors.push_back(kept.front());
    for (size_t i = 1; i < kept.size(); ++i) {
        const bool forced = forced_ref_times.count(kept[i].ref) > 0;
        const double ref_duration = kept[i].ref - final_anchors.back().ref;
        const double foreign_duration = kept[i].foreign - final_anchors.back().foreign;
        if (forced) {
            final_anchors.push_back(kept[i]);
        } else if (ref_duration > 1e-6) {
            const double percent = std::fabs(ref_duration - foreign_duration) / ref_duration * 100;
            if (percent <= request.max_duration_diff_percent) {
                final_anchors.push_back(kept[i]);
            } else {
                result.rejected.push_back(
                    reject(kept[i], "max_duration_diff",
                           "Duration difference of " + fixed(percent, 2) + "% exceeds " +
                               fixed(request.max_duration_diff_percent, 1) + "%"));
                ++result.stats.skipped_percent_diff;
            }
        } else if (std::fabs(foreign_duration) < 1e-6) {
            final_anchors.push_back(kept[i]);
        } else {
            result.warnings.push_back("Removing anchor at " + fixed(kept[i].ref, 3) +
                                      "s: zero or negative reference duration against a non-zero foreign duration.");
            result.rejected.push_back(reject(kept[i], "invalid_duration",
                                             "Reference duration is zero or negative but foreign is not"));
            ++result.stats.skipped_percent_diff;
        }
    }
    if (!kept.empty() && !same_point(final_anchors.back(), kept.back())) {
        final_anchors.push_back(kept.back());
        if (final_anchors.size() > 1 && same_point(final_anchors.back(), final_anchors[final_anchors.size() - 2])) {
            final_anchors.pop_back();
        }
    }

    result.anchors = final_anchors;
    if (final_anchors.size() < 2) {
        result.error_code = "insufficient_anchors";
        result.error_message = "Need at least 2 final anchors (start and end) to define segments";
        return result;
    }
    for (size_t i = 0; i + 1 < final_anchors.size(); ++i) {
        Segment segment;
        segment.index = static_cast<int>(i) + 1;
        segment.ref_start = final_anchors[i].ref;
        segment.foreign_start = final_anchors[i].foreign;
        segment.ref_end = final_anchors[i + 1].ref;
        segment.foreign_end = final_anchors[i + 1].foreign;
        segment.ref_duration = segment.ref_end - segment.ref_start;
        segment.foreign_duration = segment.foreign_end - segment.foreign_start;
        if (segment.ref_duration > 1e-6) {
            segment.diff_percent =
                std::fabs(segment.ref_duration - segment.foreign_duration) / segment.ref_duration * 100;
            segment.speed_factor = segment.foreign_duration / segment.ref_duration;
        } else if (std::fabs(segment.foreign_duration) < 1e-6) {
            segment.diff_percent = 0.0;
        }
        result.segments.push_back(segment);
    }
    result.ok = true;
    return result;
}

}  // namespace audioswitch::temporal

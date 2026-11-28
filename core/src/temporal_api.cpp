#include "audioswitch.h"

#include <cmath>
#include <cstdio>
#include <optional>
#include <stdexcept>

#include "json_util.hpp"
#include "temporal.hpp"

namespace {
using audioswitch::failure;
using audioswitch::guarded;
using audioswitch::json;
namespace temporal = audioswitch::temporal;

std::string fixed(double value, int digits) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.*f", digits, value);
    return buffer;
}

json number_or_null(const std::optional<double> &value) {
    return value ? json(*value) : json(nullptr);
}

double required_number(const json &object, const char *key) {
    const auto found = object.find(key);
    if (found == object.end() || !found->is_number()) {
        throw std::invalid_argument(std::string("Field '") + key + "' must be a number");
    }
    return found->get<double>();
}

double optional_number(const json &object, const char *key, double fallback) {
    const auto found = object.find(key);
    if (found == object.end() || found->is_null()) return fallback;
    if (!found->is_number()) throw std::invalid_argument(std::string("Field '") + key + "' must be a number");
    return found->get<double>();
}

std::optional<double> optional_duration(const json &object, const char *key) {
    const auto found = object.find(key);
    if (found == object.end() || found->is_null()) return std::nullopt;
    if (!found->is_number()) throw std::invalid_argument(std::string("Field '") + key + "' must be a number");
    return found->get<double>();
}

temporal::Anchor parse_anchor(const json &item, size_t position) {
    if (!item.is_object()) throw std::invalid_argument("Anchor " + std::to_string(position + 1) + " must be an object");
    temporal::Anchor anchor;
    anchor.ref = required_number(item, "ref");
    anchor.foreign = required_number(item, "foreign");
    const auto origin = item.value("origin", std::string("visual"));
    if (origin == "visual") {
        anchor.origin = temporal::Origin::Visual;
    } else if (origin == "manual") {
        anchor.origin = temporal::Origin::Manual;
    } else {
        throw std::invalid_argument("Anchor origin must be 'visual' or 'manual'");
    }
    if (item.contains("refFrame") && item["refFrame"].is_string()) anchor.ref_frame = item["refFrame"];
    if (item.contains("foreignFrame") && item["foreignFrame"].is_string()) anchor.foreign_frame = item["foreignFrame"];
    if (item.contains("score") && item["score"].is_number()) anchor.score = item["score"].get<double>();
    return anchor;
}

std::vector<temporal::Anchor> parse_anchors(const json &request) {
    std::vector<temporal::Anchor> anchors;
    const auto found = request.find("anchors");
    if (found == request.end()) return anchors;
    if (!found->is_array()) throw std::invalid_argument("Field 'anchors' must be an array");
    for (size_t i = 0; i < found->size(); ++i) anchors.push_back(parse_anchor((*found)[i], i));
    return anchors;
}

json anchor_json(const temporal::Anchor &anchor) {
    json out = {{"ref", anchor.ref}, {"foreign", anchor.foreign}, {"origin", temporal::origin_name(anchor.origin)}};
    if (!anchor.ref_frame.empty()) out["refFrame"] = anchor.ref_frame;
    if (!anchor.foreign_frame.empty()) out["foreignFrame"] = anchor.foreign_frame;
    if (anchor.score) out["score"] = *anchor.score;
    return out;
}

json conflicts_json(const std::vector<temporal::Conflict> &conflicts) {
    json out = json::array();
    for (const auto &c : conflicts) {
        out.push_back({{"code", c.code}, {"message", c.message}, {"indices", c.indices}});
    }
    return out;
}

json segment_json(const temporal::Segment &s) {
    return {{"index", s.index},
            {"refStart", s.ref_start},
            {"refEnd", s.ref_end},
            {"foreignStart", s.foreign_start},
            {"foreignEnd", s.foreign_end},
            {"refDuration", s.ref_duration},
            {"foreignDuration", s.foreign_duration},
            {"diffPercent", number_or_null(s.diff_percent)},
            {"speedFactor", s.speed_factor}};
}

// Mesmas colunas e formatacao que o CSV do legado.
json csv_json(const std::vector<temporal::Segment> &segments) {
    json rows = json::array();
    rows.push_back({"Segment", "Ref Start Time", "Ref End Time", "Foreign Start Time", "Foreign End Time",
                    "Ref Duration (s)", "Foreign Duration (s)", "Duration Diff (%)", "Initial Speed Factor"});
    for (const auto &s : segments) {
        rows.push_back({std::to_string(s.index), temporal::format_time(s.ref_start), temporal::format_time(s.ref_end),
                        temporal::format_time(s.foreign_start), temporal::format_time(s.foreign_end),
                        fixed(s.ref_duration, 3), fixed(s.foreign_duration, 3),
                        s.diff_percent ? fixed(*s.diff_percent, 2) : std::string("N/A"),
                        fixed(s.speed_factor, 5)});
    }
    return rows;
}

json compute_segments(const char *text) {
    if (!text) return failure("invalid_request", "Request is empty");
    json request;
    try {
        request = json::parse(text);
    } catch (const json::exception &error) {
        return failure("invalid_request", error.what());
    }
    temporal::SegmentRequest input;
    try {
        if (!request.is_object()) throw std::invalid_argument("Request must be a JSON object");
        const auto version = request.value("schemaVersion", 1);
        if (version != 1) return failure("unsupported_version", "Only schemaVersion 1 is supported");
        const auto policy = request.value("policy", std::string("project"));
        if (policy == "legacy") {
            input.policy = temporal::Policy::Legacy;
        } else if (policy == "project") {
            input.policy = temporal::Policy::Project;
        } else {
            throw std::invalid_argument("Field 'policy' must be 'legacy' or 'project'");
        }
        const auto audio = request.find("audio");
        if (audio == request.end() || !audio->is_object()) throw std::invalid_argument("Field 'audio' is required");
        input.audio = {required_number(*audio, "refStart"), required_number(*audio, "refEnd"),
                       required_number(*audio, "foreignStart"), required_number(*audio, "foreignEnd")};
        input.min_segment_duration = optional_number(request, "minSegmentDuration", input.min_segment_duration);
        input.max_duration_diff_percent =
            optional_number(request, "maxDurationDiffPercent", input.max_duration_diff_percent);
        input.anchors = parse_anchors(request);
    } catch (const std::invalid_argument &error) {
        return failure("invalid_request", error.what());
    } catch (const json::exception &error) {
        return failure("invalid_request", error.what());
    }

    const auto result = temporal::compute_segments(input);
    json rejected = json::array();
    for (const auto &r : result.rejected) {
        auto item = anchor_json(r.anchor);
        item["reason"] = r.reason;
        item["detail"] = r.detail;
        rejected.push_back(std::move(item));
    }
    json stats = {{"startedWith", result.stats.started_with},
                  {"visualAdded", result.stats.visual_added},
                  {"manualAdded", result.stats.manual_added},
                  {"skippedOutside", result.stats.skipped_outside},
                  {"skippedShortRef", result.stats.skipped_short_ref},
                  {"skippedPercentDiff", result.stats.skipped_percent_diff},
                  {"skippedConflict", result.stats.skipped_conflict},
                  {"skippedOffsetOutlier", result.stats.skipped_offset_outlier}};
    if (!result.ok) {
        json out = failure(result.error_code.c_str(), result.error_message);
        out["rejected"] = std::move(rejected);
        out["stats"] = std::move(stats);
        out["warnings"] = result.warnings;
        if (!result.conflicts.empty()) out["conflicts"] = conflicts_json(result.conflicts);
        return out;
    }
    json anchors = json::array();
    for (const auto &a : result.anchors) anchors.push_back(anchor_json(a));
    json segments = json::array();
    for (const auto &s : result.segments) segments.push_back(segment_json(s));
    return {{"schemaVersion", 1}, {"ok", true},
            {"policy", input.policy == temporal::Policy::Legacy ? "legacy" : "project"},
            {"anchors", std::move(anchors)}, {"rejected", std::move(rejected)},
            {"segments", std::move(segments)}, {"csv", csv_json(result.segments)},
            {"stats", std::move(stats)}, {"warnings", result.warnings}};
}

json validate_anchors(const char *text) {
    if (!text) return failure("invalid_request", "Request is empty");
    json request;
    try {
        request = json::parse(text);
        if (!request.is_object()) throw std::invalid_argument("Request must be a JSON object");
        const auto anchors = parse_anchors(request);
        const auto conflicts = temporal::validate_anchors(anchors, optional_duration(request, "refDuration"),
                                                          optional_duration(request, "foreignDuration"));
        return {{"schemaVersion", 1}, {"ok", true}, {"valid", conflicts.empty()},
                {"conflicts", conflicts_json(conflicts)}};
    } catch (const std::invalid_argument &error) {
        return failure("invalid_request", error.what());
    } catch (const json::exception &error) {
        return failure("invalid_request", error.what());
    }
}

json parse_force_points(const char *text) {
    if (!text) return failure("invalid_request", "Text is empty");
    const auto parsed = temporal::parse_force_points(text);
    json points = json::array();
    for (const auto &[ref, foreign] : parsed.points) points.push_back({{"ref", ref}, {"foreign", foreign}});
    return {{"schemaVersion", 1}, {"ok", true}, {"points", std::move(points)}, {"warnings", parsed.warnings}};
}
}  // namespace

extern "C" char *as_compute_segments(const char *request_json) {
    return guarded([&] { return compute_segments(request_json); });
}

extern "C" char *as_validate_anchors(const char *request_json) {
    return guarded([&] { return validate_anchors(request_json); });
}

extern "C" char *as_parse_force_points(const char *text_utf8) {
    return guarded([&] { return parse_force_points(text_utf8); });
}

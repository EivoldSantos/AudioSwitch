#include "job.hpp"

#include "audio.hpp"
#include "cache.hpp"
#include "commit.hpp"
#include "io_utf8.hpp"
#include "job_state.hpp"
#include "log_json.hpp"
#include "mux.hpp"
#include "pairing.hpp"
#include "probe.hpp"
#include "store.hpp"
#include "subtitles.hpp"
#include "temporal.hpp"
#include "tracks.hpp"
#include "visual.hpp"
#include "wav.hpp"
#include "hw/hw_caps.hpp"
#include "hw/hw_policy.hpp"
#include "hw/hw_types.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cwctype>
#include <fstream>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <string_view>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace audioswitch::job {
namespace {

using audioswitch::failure;
namespace diag = audioswitch::diag;

void log_job(diag::Level level, const char *stage, const std::string &message, const JobConfig &config,
             const json &extra = json::object()) {
    if (!config.job_id.empty()) diag::bind_job(config.job_id, config.batch_id);
    diag::emit(level, "job", stage, message, extra, config.job_id, config.batch_id);
}

bool looks_like_episode(const std::string &id) {
    if (id.size() < 6) return false;
    size_t i = 0;
    if (id[i] == 'S' || id[i] == 's') ++i;
    else return false;
    if (i >= id.size() || !std::isdigit(static_cast<unsigned char>(id[i]))) return false;
    while (i < id.size() && std::isdigit(static_cast<unsigned char>(id[i]))) ++i;
    if (i >= id.size() || (id[i] != 'E' && id[i] != 'e')) return false;
    ++i;
    if (i >= id.size() || !std::isdigit(static_cast<unsigned char>(id[i]))) return false;
    while (i < id.size() && std::isdigit(static_cast<unsigned char>(id[i]))) ++i;
    return i == id.size();
}

const JobConfig::TrackMeta *find_track_meta(const JobConfig &config, const std::string &role, int index) {
    for (const auto &item : config.track_meta) {
        if (item.role == role && item.index == index) return &item;
    }
    return nullptr;
}

void apply_track_meta(mux::AddedTrack &track, const JobConfig &config, const std::string &role, int index) {
    const auto *meta = find_track_meta(config, role, index);
    if (!meta) return;
    if (meta->has_language) track.language = meta->language.empty() ? "und" : meta->language;
    if (meta->has_title) track.title = meta->title;
}

std::vector<mux::TrackStamp> reference_stamps_from(const JobConfig &config) {
    std::vector<mux::TrackStamp> stamps;
    for (const auto &item : config.track_meta) {
        if (item.role != "ref" || (!item.has_language && !item.has_title)) continue;
        mux::TrackStamp stamp;
        stamp.index = item.index;
        stamp.stamp_language = item.has_language;
        stamp.language = item.language.empty() ? "und" : item.language;
        stamp.stamp_title = item.has_title;
        stamp.title = item.title;
        stamps.push_back(std::move(stamp));
    }
    return stamps;
}

std::string random_uuid() {
    uint8_t bytes[16]{};
#ifdef _WIN32
    LARGE_INTEGER counter;
    QueryPerformanceCounter(&counter);
    const auto now = std::chrono::high_resolution_clock::now().time_since_epoch().count();
    const auto tid = std::hash<std::thread::id>{}(std::this_thread::get_id());
    uint64_t seed = static_cast<uint64_t>(counter.QuadPart) ^ static_cast<uint64_t>(now) ^ static_cast<uint64_t>(tid);
    for (int i = 0; i < 16; ++i) {
        seed = seed * 6364136223846793005ull + 1;
        bytes[i] = static_cast<uint8_t>(seed >> 32);
    }
#else
    for (int i = 0; i < 16; ++i) bytes[i] = static_cast<uint8_t>(i * 17 + 3);
#endif
    bytes[6] = static_cast<uint8_t>((bytes[6] & 0x0f) | 0x40);
    bytes[8] = static_cast<uint8_t>((bytes[8] & 0x3f) | 0x80);
    static const char hex[] = "0123456789abcdef";
    std::string out;
    out.reserve(36);
    for (int i = 0; i < 16; ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) out.push_back('-');
        out.push_back(hex[bytes[i] >> 4]);
        out.push_back(hex[bytes[i] & 0x0f]);
    }
    return out;
}

std::string make_id(JobConfig &config) {
    if (looks_like_episode(config.job_id)) {
        if (config.display_id.empty()) config.display_id = config.job_id;
        config.job_id.clear();
    }
    if (!config.job_id.empty()) return config.job_id;
    return random_uuid();
}

struct WorkDirGuard {
    std::string path;
    ~WorkDirGuard() {
        if (!path.empty()) io::remove_tree(path);
    }
};

struct StageClock {
    json stages = json::object();
    std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    std::chrono::steady_clock::time_point mark = start;
    void lap(const char *name) {
        const auto now = std::chrono::steady_clock::now();
        stages[name] = std::chrono::duration<double, std::milli>(now - mark).count();
        mark = now;
    }
    json finish() {
        const auto now = std::chrono::steady_clock::now();
        return {{"schemaVersion", 1},
                {"totalMs", std::chrono::duration<double, std::milli>(now - start).count()},
                {"stages", stages}};
    }
};

std::string join(const std::string &dir, const std::string &name) {
    if (dir.empty()) return name;
    const char last = dir.back();
    if (last == '\\' || last == '/') return dir + name;
    return dir + "\\" + name;
}

std::string work_path(const JobConfig &config, const std::string &id) {
    if (!config.work_dir.empty()) return join(config.work_dir, id);
    const auto slash = config.output.find_last_of("\\/");
    const auto dir = slash == std::string::npos ? std::string(".") : config.output.substr(0, slash);
    return join(join(dir, ".audioswitch-work"), id);
}

std::wstring wide_path(const std::string &path) {
#ifdef _WIN32
    int count = MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, nullptr, 0);
    std::wstring wide(count > 1 ? static_cast<size_t>(count - 1) : 0, L'\0');
    if (count > 1) MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, wide.data(), count);
    return wide;
#else
    (void)path;
    return {};
#endif
}

bool ensure_dirs(const std::string &path) {
#ifdef _WIN32
    std::wstring wide = wide_path(path);
    if (wide.empty()) return false;
    for (size_t i = 0; i < wide.size(); ++i) {
        if ((wide[i] == L'\\' || wide[i] == L'/') && i > 0) {
            if (i == 2 && std::iswalpha(wide[0]) && wide[1] == L':') continue;
            const wchar_t saved = wide[i];
            wide[i] = 0;
            CreateDirectoryW(wide.c_str(), nullptr);
            wide[i] = saved;
        }
    }
    return CreateDirectoryW(wide.c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS;
#else
    (void)path;
    return true;
#endif
}

std::optional<int> parse_index(const std::string &text) {
    if (text.empty()) return std::nullopt;
    try {
        return std::stoi(text);
    } catch (...) {
        return std::nullopt;
    }
}

tracks::Stream stream_from_json(const json &item) {
    tracks::Stream stream;
    stream.index = item.value("index", -1);
    stream.type = item.value("type", std::string());
    stream.codec = item.value("codec", std::string());
    if (item.contains("language") && item["language"].is_string()) stream.language = item["language"].get<std::string>();
    if (item.contains("title") && item["title"].is_string()) stream.title = item["title"].get<std::string>();
    return stream;
}

std::string csv_text(const std::vector<temporal::Segment> &segments) {
    std::string text =
        "Segment,Ref Start Time,Ref End Time,Foreign Start Time,Foreign End Time,"
        "Ref Duration (s),Foreign Duration (s),Duration Diff (%),Initial Speed Factor\n";
    auto fixed = [](double value, int digits) {
        char buffer[64];
        std::snprintf(buffer, sizeof(buffer), "%.*f", digits, value);
        return std::string(buffer);
    };
    for (const auto &s : segments) {
        text += std::to_string(s.index) + "," + temporal::format_time(s.ref_start) + "," +
                temporal::format_time(s.ref_end) + "," + temporal::format_time(s.foreign_start) + "," +
                temporal::format_time(s.foreign_end) + "," + fixed(s.ref_duration, 3) + "," +
                fixed(s.foreign_duration, 3) + "," +
                (s.diff_percent ? fixed(*s.diff_percent, 2) : std::string("N/A")) + "," + fixed(s.speed_factor, 5) +
                "\n";
    }
    return text;
}

bool save_row(const std::string &id, std::string status, std::string stage, const JobConfig &config,
              const json &checkpoint, const std::string &error) {
    if (config.db_path.empty()) return true;
    store::JobRow existing;
    const bool had = store::load(id, existing);
    if (had && existing.status == job_state::kCancelling && status != job_state::kCancelled &&
        status != job_state::kFailed) {
        status = existing.status;
        stage = existing.stage.empty() ? stage : existing.stage;
    } else if (had && !job_state::can_transition(existing.status, status) && existing.status != status) {
        return true;
    }
    store::JobRow row = existing;
    row.id = id;
    row.status = status;
    row.stage = stage;
    row.config = job_config_to_json(config).dump();
    row.checkpoint = checkpoint.dump();
    row.output = config.output;
    row.error = error;
    if (had) row.attempt = existing.attempt;
    std::string upsert_error;
    if (!store::upsert(row, upsert_error)) return false;
    return true;
}

// Live samples are process-local. SQLite remains the source of job lifecycle state.
struct ProgressActivity {
    std::string id;
    std::string step;
    double percent = 0;
    std::string detail;
    bool estimated = false;
};

struct ProgressSample {
    std::string step;
    double percent = 0;
    double step_percent = 0;
    bool estimated = false;
    std::vector<ProgressActivity> activities;
};

std::mutex progress_mutex;
std::map<std::string, ProgressSample> active_progress;

enum class ProgressLane : int {
    Probe = 0,
    Audio,
    Scenes,
    Compare,
    Sample,
    Segments,
    Sync,
    Subtitles,
    Encode,
    Upmix,
    Mux,
    Publish,
    Count
};

constexpr int kLaneCount = static_cast<int>(ProgressLane::Count);

// Weights sum to 100. Criteria for tasks without native producer progress:
// - Probe / segments: binary 0 then 1 (work is short or instantaneous).
// - Encode / upmix: PTS vs duration when the demuxer knows it; otherwise bytes
//   read vs file size, marked estimated so the UI does not imply false precision.
// - Mux: packet byte position vs input size.
// Unused lanes (no upmix, cache hit, no subtitles) are completed only when that
// phase is reached or known-skipped — never at job start — so overall begins at 0%.
constexpr double kLaneWeight[kLaneCount] = {
    2,  // probe
    12, // audio extract
    36, // scene analysis (typically longest)
    8,  // compare
    4,  // uniform sample
    1,  // segment math
    12, // sync wav
    3,  // subtitles
    4,  // encode foreign audio
    12, // upmix / Atmos
    5,  // mux
    1   // publish
};

const char *lane_name(ProgressLane lane) {
    switch (lane) {
    case ProgressLane::Probe:
        return "probe";
    case ProgressLane::Audio:
        return "audio";
    case ProgressLane::Scenes:
        return "scenes";
    case ProgressLane::Compare:
        return "compare";
    case ProgressLane::Sample:
        return "sample";
    case ProgressLane::Segments:
        return "segments";
    case ProgressLane::Sync:
        return "sync";
    case ProgressLane::Subtitles:
        return "subtitles";
    case ProgressLane::Encode:
        return "encode";
    case ProgressLane::Upmix:
        return "upmix";
    case ProgressLane::Mux:
        return "mux";
    case ProgressLane::Publish:
        return "publish";
    default:
        return "unknown";
    }
}

ProgressLane lane_for_step(std::string_view step) {
    if (step == "probe_ref" || step == "probe_foreign" || step == "select_tracks") return ProgressLane::Probe;
    if (step == "audio" || step == "read_ref_audio" || step == "scan_ref_audio" || step == "read_foreign_audio" ||
        step == "scan_foreign_audio")
        return ProgressLane::Audio;
    if (step == "load_anchors" || step == "scenes" || step == "scenes_ref" || step == "scenes_foreign")
        return ProgressLane::Scenes;
    if (step == "compare_scenes") return ProgressLane::Compare;
    if (step == "sample_scenes") return ProgressLane::Sample;
    if (step == "compute_segments") return ProgressLane::Segments;
    if (step == "sync_audio") return ProgressLane::Sync;
    if (step == "process_subtitles") return ProgressLane::Subtitles;
    if (step == "encode_audio") return ProgressLane::Encode;
    if (step == "upmix_audio") return ProgressLane::Upmix;
    if (step == "mux_streams" || step == "wait_mux") return ProgressLane::Mux;
    return ProgressLane::Publish;
}

int progress_bucket(double percent) { return static_cast<int>(std::floor(std::max(0.0, percent) / 5.0)); }

class JobProgress {
public:
    explicit JobProgress(const std::string &id) : id_(id) {
        step_ = "probe_ref";
        publish();
        log_event("Progress started");
    }
    ~JobProgress() {
        {
            std::lock_guard<std::mutex> self(mu_);
            publish();
        }
        std::lock_guard<std::mutex> lock(progress_mutex);
        active_progress.erase(id_);
    }

    void set_lane(ProgressLane lane, double fraction, const char *step, bool estimated = false) {
        std::lock_guard<std::mutex> self(mu_);
        apply_lane(lane, fraction, step, estimated);
    }

    void complete(ProgressLane lane, const char *step, const char *reason) {
        std::lock_guard<std::mutex> self(mu_);
        const double before = percent_;
        apply_lane(lane, 1.0, step, false);
        if (percent_ - before >= 0.05) {
            json extra = {{"percent", percent_},
                          {"step", step_},
                          {"stepPercent", step_percent_},
                          {"lane", lane_name(lane)},
                          {"reason", reason ? reason : "skipped"}};
            diag::emit(diag::Level::Info, "job", step_.c_str(), "Progress skipped", extra, id_, {});
        }
    }

    void activity(const char *id, const char *step, double percent, std::string detail = {}, bool estimated = false) {
        std::lock_guard<std::mutex> self(mu_);
        const bool fresh = activities_.find(id) == activities_.end() || activities_[id].step != step;
        const double clamped = std::clamp(percent, 0.0, 100.0);
        ProgressActivity row{id, step, clamped, std::move(detail), estimated};
        activities_[id] = std::move(row);
        maybe_publish(fresh || clamped >= 99.5);
    }

    auto range(ProgressLane lane, const char *step, bool estimated = false) {
        set_lane(lane, 0, step, estimated);
        return [this, lane, step, estimated](double fraction) {
            const double f = std::clamp(fraction, 0.0, 1.0);
            set_lane(lane, f, step, estimated);
            activity(step, step, f * 100.0, {}, estimated);
        };
    }

private:
    void apply_lane(ProgressLane lane, double fraction, const char *step, bool estimated) {
        const int index = static_cast<int>(lane);
        fraction = std::clamp(fraction, lanes_[static_cast<size_t>(index)], 1.0);
        const double prev_overall = percent_;
        const std::string prev_step = step_;
        lanes_[static_cast<size_t>(index)] = fraction;
        if (estimated) estimated_[static_cast<size_t>(index)] = true;
        else if (fraction >= 1.0) estimated_[static_cast<size_t>(index)] = false;

        double overall = 0;
        bool any_estimated = false;
        for (int i = 0; i < kLaneCount; ++i) {
            overall += kLaneWeight[i] * lanes_[static_cast<size_t>(i)];
            if (estimated_[static_cast<size_t>(i)] && lanes_[static_cast<size_t>(i)] > 0.0 &&
                lanes_[static_cast<size_t>(i)] < 1.0)
                any_estimated = true;
        }
        percent_ = std::max(prev_overall, std::min(100.0, overall));
        if (step && *step) {
            step_ = step;
            step_percent_ = fraction * 100.0;
        }
        estimated_overall_ = any_estimated;

        const bool step_changed = step_ != prev_step;
        if (step_changed) {
            for (auto it = activities_.begin(); it != activities_.end();) {
                const ProgressLane other = lane_for_step(it->second.step);
                const int other_i = static_cast<int>(other);
                if (other_i < index && lanes_[static_cast<size_t>(other_i)] >= 1.0) it = activities_.erase(it);
                else ++it;
            }
        }
        const bool moved = step_changed || percent_ - prev_overall >= 0.01;
        if (moved) {
            if (step_changed || progress_bucket(percent_) != progress_bucket(prev_overall)) log_event("Progress");
            maybe_publish(step_changed || percent_ >= 98.5);
        }
    }

    void log_event(const char *message) {
        json extra = {{"percent", percent_},
                      {"step", step_},
                      {"stepPercent", step_percent_},
                      {"estimated", estimated_overall_}};
        diag::emit(diag::Level::Info, "job", step_.c_str(), message, extra, id_, {});
    }

    void maybe_publish(bool force) {
        using namespace std::chrono;
        const auto now = steady_clock::now();
        if (!force && now - last_publish_ < milliseconds(150)) {
            dirty_ = true;
            return;
        }
        last_publish_ = now;
        dirty_ = false;
        publish();
    }

    void publish() {
        std::vector<ProgressActivity> list;
        list.reserve(activities_.size());
        for (const auto &item : activities_) list.push_back(item.second);
        std::lock_guard<std::mutex> lock(progress_mutex);
        active_progress.insert_or_assign(
            id_, ProgressSample{step_, percent_, step_percent_, estimated_overall_, std::move(list)});
    }

    std::string id_;
    std::string step_;
    double percent_ = 0;
    double step_percent_ = 0;
    bool estimated_overall_ = false;
    std::array<double, kLaneCount> lanes_{};
    std::array<bool, kLaneCount> estimated_{};
    std::map<std::string, ProgressActivity> activities_;
    std::chrono::steady_clock::time_point last_publish_{};
    bool dirty_ = false;
    std::mutex mu_;
};

bool cancel_requested(const std::string &id) { return store::peek_command(id) == "cancel"; }

bool env_flag(const char *name) {
#ifdef _WIN32
    char text[8]{};
    size_t n = 0;
    getenv_s(&n, text, name);
    return n > 1 && text[0] == '1';
#else
    const char *env = std::getenv(name);
    return env && env[0] == '1';
#endif
}

bool scene_extract_serial() { return env_flag("AS_SCENE_SERIAL"); }
bool pipeline_serial() { return env_flag("AS_PIPELINE_SERIAL"); }

bool adapter_supports_spec(const audioswitch::hw::CapsSnapshot &caps, const std::string &key,
                           const audioswitch::hw::StreamSpec &spec) {
    if (key.empty() || spec.codec.empty()) return false;
    for (const auto &item : caps.adapters) {
        if (item.info.key != key) continue;
        std::string reason;
        return audioswitch::hw::combination_allowed(item, spec, reason);
    }
    return false;
}

audioswitch::hw::StreamSpec video_spec_from_probe(const json &probe) {
    audioswitch::hw::StreamSpec spec;
    if (!probe.contains("streams") || !probe["streams"].is_array()) return spec;
    for (const auto &stream : probe["streams"]) {
        if (stream.value("type", std::string()) != "video") continue;
        spec.codec = stream.value("codec", std::string());
        spec.width = stream.value("width", 0);
        spec.height = stream.value("height", 0);
        spec.bit_depth = 8;
        spec.chroma = "420";
        break;
    }
    return spec;
}

double duration_from_probe(const json &probe) {
    if (!probe.contains("durationSeconds") || probe["durationSeconds"].is_null()) return 0;
    try {
        return probe["durationSeconds"].get<double>();
    } catch (...) {
        return 0;
    }
}

void pin_parallel_scene_devices(visual::SceneRequest &ref, visual::SceneRequest &foreign, const std::string &hw_mode,
                                const audioswitch::hw::StreamSpec &ref_spec,
                                const audioswitch::hw::StreamSpec &foreign_spec) {
    if (hw_mode == "cpu") return;
    audioswitch::hw::load_cache();
    const auto caps = audioswitch::hw::current_caps();
    std::string dgpu;
    std::string igpu;
    for (const auto &item : caps.adapters) {
        if (!item.info.usable) continue;
        if (item.info.role == "high_performance" && dgpu.empty()) dgpu = item.info.key;
        else if (item.info.role == "minimum_power" && igpu.empty()) igpu = item.info.key;
    }
    auto assign_gpu = [](visual::SceneRequest &req, const std::string &key) {
        req.gpu_adapter = key;
        req.hwaccel = "gpu";
    };
    auto assign_cpu = [](visual::SceneRequest &req) {
        req.gpu_adapter.clear();
        req.hwaccel = "cpu";
    };
    auto supports = [&](const std::string &key, const audioswitch::hw::StreamSpec &spec) {
        if (spec.codec.empty()) return !key.empty();
        return adapter_supports_spec(caps, key, spec);
    };
    const std::string preferred = ref.gpu_adapter;
    if (!dgpu.empty() && !igpu.empty() && dgpu != igpu) {
        std::string ref_key = preferred.empty() ? dgpu : preferred;
        if (!supports(ref_key, ref_spec)) {
            const std::string alt = ref_key == dgpu ? igpu : dgpu;
            ref_key = supports(alt, ref_spec) ? alt : std::string();
        }
        if (ref_key.empty()) assign_cpu(ref);
        else assign_gpu(ref, ref_key);
        const std::string foreign_key = ref_key == dgpu ? igpu : dgpu;
        if (foreign_key.empty() || foreign_key == ref_key || !supports(foreign_key, foreign_spec)) assign_cpu(foreign);
        else assign_gpu(foreign, foreign_key);
        return;
    }
    const std::string only = !dgpu.empty() ? dgpu : igpu;
    if (only.empty()) return;
    const std::string ref_key = preferred.empty() ? only : preferred;
    if (supports(ref_key, ref_spec)) assign_gpu(ref, ref_key);
    else assign_cpu(ref);
    assign_cpu(foreign);
}

struct WavJob {
    tracks::Selected track;
    std::string wav;
    std::string error;
    audio::Bounds bounds;
};

WavJob decode_and_bounds(const std::string &media, int stream_index, const std::string &wav, double db_threshold,
                         const std::function<bool()> &cancel, const std::function<void(double)> &progress) {
    WavJob out;
    out.wav = wav;
    audio::ExtractAudioRequest request{media, stream_index, audio::kDefaultRate, audio::kDefaultChannels, wav};
    request.cancel = cancel;
    request.progress = [&](double fraction) {
        if (progress) progress(0.9 * std::clamp(fraction, 0.0, 1.0));
    };
    auto extracted = audio::extract_audio(request);
    if (extracted.error == "cancelled") {
        out.error = "cancelled";
        return out;
    }
    if (!extracted.ok) {
        out.error = extracted.error;
        return out;
    }
    out.bounds = audio::audio_bounds(extracted.pcm, db_threshold, [&](double fraction) {
        if (progress) progress(0.9 + 0.1 * std::clamp(fraction, 0.0, 1.0));
    });
    extracted.pcm.samples.clear();
    extracted.pcm.samples.shrink_to_fit();
    if (!out.bounds.found) out.error = "bounds_failed";
    if (progress) progress(1.0);
    return out;
}

int foreign_audio_workers(const JobConfig &config, int track_count) {
    if (track_count <= 1 || config.low_memory || pipeline_serial()) return 1;
    int cap = 2;
    if (config.max_workers > 0) cap = std::max(1, std::min(cap, config.max_workers));
    return std::max(1, std::min(track_count, cap));
}

json append_uniform_samples(const JobConfig &config, const temporal::AudioBounds &audio, json &anchors,
                            const std::string &id, JobProgress &progress) {
    if (config.uniform_interval <= 0) {
        progress.complete(ProgressLane::Sample, "sample_scenes", "disabled");
        return json{{"ok", true}};
    }
    visual::UniformOptions uniform;
    uniform.interval = config.uniform_interval;
    uniform.match_threshold = config.uniform_match_threshold;
    uniform.crop_center = config.uniform_crop_center;
    uniform.min_variance = config.uniform_min_variance;
    uniform.min_laplacian = config.uniform_min_blur;
    uniform.min_edge_pixels = config.uniform_min_edges;
    visual::AudioBounds bounds;
    bounds.ref_start = audio.ref_start;
    bounds.ref_end = audio.ref_end;
    bounds.foreign_start = audio.foreign_start;
    bounds.foreign_end = audio.foreign_end;
    std::vector<std::pair<double, double>> existing;
    for (const auto &item : anchors) existing.emplace_back(item["ref"].get<double>(), item["foreign"].get<double>());
    auto sample_report = progress.range(ProgressLane::Sample, "sample_scenes");
    auto sampled = visual::sample_uniform(config.ref, config.foreign, existing, bounds, uniform,
                                          [&](double fraction) {
                                              sample_report(fraction);
                                              return !cancel_requested(id);
                                          });
    if (sampled.error == "cancelled") return failure("cancelled", "Cancelled");
    if (!sampled.error.empty()) return failure("extract_failed", sampled.error);
    for (const auto &pair : sampled.pairs) {
        anchors.push_back({{"ref", pair.ref_time},
                           {"foreign", pair.foreign_time},
                           {"origin", "visual"},
                           {"refFrame", pair.ref_name},
                           {"foreignFrame", pair.foreign_name},
                           {"score", pair.score}});
    }
    return json{{"ok", true}};
}

void merge_scene_frames(visual::SceneResult &into, visual::SceneResult &part) {
    if (part.frames.empty()) return;
    if (into.frames.empty()) {
        if (into.hw_backend.empty() || into.hw_backend == "cpu") {
            into.hw_backend = part.hw_backend;
            into.hw_adapter = part.hw_adapter;
            into.hw_reason = part.hw_reason;
        }
        if (into.duration <= 0) into.duration = part.duration;
        into.frames = std::move(part.frames);
        return;
    }
    if (into.duration <= 0) into.duration = part.duration;
    into.frames.reserve(into.frames.size() + part.frames.size());
    for (auto &frame : part.frames) into.frames.push_back(std::move(frame));
    std::sort(into.frames.begin(), into.frames.end(),
              [](const visual::SceneFrame &a, const visual::SceneFrame &b) { return a.time < b.time; });
    std::vector<visual::SceneFrame> unique;
    unique.reserve(into.frames.size());
    for (auto &frame : into.frames) {
        if (!unique.empty() && std::fabs(frame.time - unique.back().time) < 0.04) continue;
        unique.push_back(std::move(frame));
    }
    for (size_t i = 0; i < unique.size(); ++i) unique[i].number = static_cast<int>(i) + 1;
    into.frames = std::move(unique);
}

json visual_anchors(const JobConfig &config, const temporal::AudioBounds &audio, json &stats,
                    const std::string &id, JobProgress &progress, const json &ref_probe, const json &foreign_probe,
                    std::atomic<bool> *cpu_free) {
    visual::SceneRequest ref_request;
    visual::SceneRequest foreign_request;
    visual::MatchOptions options;
    ref_request.path = config.ref;
    foreign_request.path = config.foreign;
    ref_request.threshold = foreign_request.threshold = config.scene_threshold;
    std::string hw_mode = config.hwaccel;
    if (hw_mode.empty() || hw_mode == "inherit") hw_mode = audioswitch::hw::global_prefs().mode;
    if (hw_mode.empty()) hw_mode = "auto";
    ref_request.hwaccel = foreign_request.hwaccel = hw_mode;
    ref_request.gpu_adapter = foreign_request.gpu_adapter =
        config.gpu_adapter.empty() ? audioswitch::hw::global_prefs().adapter_key : config.gpu_adapter;
    ref_request.require_gpu = foreign_request.require_gpu = config.require_gpu;
    options.match_threshold = config.match_threshold;
    options.similarity_threshold = config.similarity_threshold;
    options.precise = config.precise;
    options.keep_aspect = config.keep_aspect;
    ref_request.keep_aspect = foreign_request.keep_aspect = options.keep_aspect;
    ref_request.with_detail = options.similarity_threshold >= 0;
    const auto ref_spec = video_spec_from_probe(ref_probe);
    const auto foreign_spec = video_spec_from_probe(foreign_probe);
    pin_parallel_scene_devices(ref_request, foreign_request, hw_mode, ref_spec, foreign_spec);
    progress.activity("scenes_ref", "scenes_ref", 0);
    progress.activity("scenes_foreign", "scenes_foreign", 0);
    progress.set_lane(ProgressLane::Scenes, 0, "scenes");
    std::atomic<double> ref_frac{0};
    std::atomic<double> foreign_frac{0};
    std::mutex report_mu;
    auto tick = [&] {
        std::lock_guard<std::mutex> lock(report_mu);
        progress.activity("scenes_ref", "scenes_ref", 100.0 * ref_frac.load());
        progress.activity("scenes_foreign", "scenes_foreign", 100.0 * foreign_frac.load());
        progress.set_lane(ProgressLane::Scenes, (ref_frac.load() + foreign_frac.load()) / 2.0, "scenes");
    };
    auto make_prog = [&](std::atomic<double> *slot) {
        return [slot, &tick, &id](double fraction) {
            double current = slot->load();
            while (fraction > current && !slot->compare_exchange_weak(current, fraction)) {
            }
            tick();
            return !cancel_requested(id);
        };
    };
    visual::SceneResult ref;
    visual::SceneResult foreign;
    const bool serial = scene_extract_serial();
    const double duration = duration_from_probe(ref_probe);
    audioswitch::hw::load_cache();
    const auto caps = audioswitch::hw::current_caps();
    std::string aux_key;
    for (const auto &item : caps.adapters) {
        if (!item.info.usable || item.info.key == ref_request.gpu_adapter) continue;
        if (aux_key.empty() || item.info.role == "minimum_power") aux_key = item.info.key;
    }
    const bool preferred_ok = ref_request.hwaccel != "cpu" &&
                              adapter_supports_spec(caps, ref_request.gpu_adapter, ref_spec);
    const bool aux_ok = adapter_supports_spec(caps, aux_key, ref_spec);
    const auto shares =
        audioswitch::hw::plan_scene_shares(audioswitch::hw::global_prefs().memory_budget, hw_mode,
                                           ref_request.gpu_adapter, preferred_ok, aux_key, aux_ok);
    json share_log = json::array();
    for (const auto &share : shares) {
        share_log.push_back({{"role", share.role},
                             {"adapter", share.adapter_key},
                             {"hwaccel", share.hwaccel},
                             {"weight", share.weight},
                             {"reason", share.reason},
                             {"skipped", share.skipped}});
    }
    log_job(diag::Level::Info, "matching", "Scene extract devices", config,
            {{"refAdapter", ref_request.gpu_adapter},
             {"foreignAdapter", foreign_request.gpu_adapter},
             {"refHw", ref_request.hwaccel},
             {"refCodec", ref_spec.codec},
             {"foreignHw", foreign_request.hwaccel},
             {"foreignCodec", foreign_spec.codec},
             {"durationSeconds", duration},
             {"memoryBudget", audioswitch::hw::global_prefs().memory_budget},
             {"shares", share_log},
             {"serial", serial}});
    struct RefWorker {
        visual::SceneRequest req;
        visual::SceneResult result;
        std::string role;
        std::string reason;
        double range_start = 0;
        double range_end = 0;
        bool wait_cpu = false;
        std::atomic<double> pos{0};
        std::thread thread;
    };
    auto coverage_tick = [&](const std::vector<std::unique_ptr<RefWorker>> &workers) {
        if (duration <= 0) {
            double best = 0;
            for (const auto &w : workers) best = std::max(best, w->pos.load());
            ref_frac.store(best);
        } else {
            double covered = 0;
            for (const auto &w : workers) {
                const double lo = w->range_start;
                const double hi = w->range_end > 0 ? w->range_end : duration;
                const double at = std::clamp(w->pos.load() * duration, lo, hi);
                covered += std::max(0.0, at - lo);
            }
            ref_frac.store(std::clamp(covered / duration, 0.0, 1.0));
        }
        tick();
    };
    if (serial) {
        ref = visual::extract_scene_frames(ref_request, make_prog(&ref_frac));
        if (ref.error == "cancelled") return failure("cancelled", "Cancelled");
        if (!ref.error.empty()) return failure("extract_failed", ref.error);
        foreign = visual::extract_scene_frames(foreign_request, make_prog(&foreign_frac));
    } else {
        std::vector<std::unique_ptr<RefWorker>> workers;
        workers.reserve(4);
        const int cpu_logical = static_cast<int>(std::max(2u, std::thread::hardware_concurrency()));
        const bool split = duration >= 90.0 && hw_mode != "cpu";
        double cursor = 0;
        std::vector<audioswitch::hw::SceneWorkShare> active;
        for (const auto &share : shares) {
            if (share.skipped || share.weight <= 0) continue;
            active.push_back(share);
        }
        if (!split) {
            active.clear();
            audioswitch::hw::SceneWorkShare only;
            only.role = preferred_ok ? "preferred" : "cpu";
            only.adapter_key = preferred_ok ? ref_request.gpu_adapter : std::string();
            only.hwaccel = preferred_ok ? "gpu" : "cpu";
            only.weight = 1.0;
            only.reason = duration < 90.0 ? "too_short_to_split" : "no_split";
            active.push_back(only);
        }
        for (size_t i = 0; i < active.size(); ++i) {
            auto worker = std::make_unique<RefWorker>();
            worker->req = ref_request;
            worker->role = active[i].role;
            worker->reason = active[i].reason;
            worker->range_start = cursor;
            cursor += active[i].weight * duration;
            worker->range_end = (i + 1 == active.size()) ? 0.0 : cursor;
            worker->req.end_limit = nullptr;
            worker->req.start_time = worker->range_start;
            worker->req.end_time = worker->range_end;
            if (active[i].hwaccel == "cpu") {
                worker->req.hwaccel = "cpu";
                worker->req.gpu_adapter.clear();
                worker->req.require_gpu = false;
                worker->req.cpu_threads = std::max(2, cpu_logical / 4);
                worker->wait_cpu = cpu_free != nullptr;
            } else {
                worker->req.hwaccel = "gpu";
                worker->req.gpu_adapter = active[i].adapter_key;
            }
            log_job(diag::Level::Info, "matching", "Scene slice assigned", config,
                    {{"role", worker->role},
                     {"adapter", worker->req.gpu_adapter},
                     {"hwaccel", worker->req.hwaccel},
                     {"startSeconds", worker->range_start},
                     {"endSeconds", worker->range_end},
                     {"weight", active[i].weight},
                     {"reason", worker->reason},
                     {"waitCpu", worker->wait_cpu},
                     {"cpuThreads", worker->req.cpu_threads}});
            workers.push_back(std::move(worker));
        }
        auto start_worker = [&](RefWorker *worker) {
            worker->thread = std::thread([worker, &workers, &coverage_tick, &id] {
                worker->result = visual::extract_scene_frames(worker->req, [worker, &workers, &coverage_tick, &id](double fraction) {
                    double current = worker->pos.load();
                    while (fraction > current && !worker->pos.compare_exchange_weak(current, fraction)) {
                    }
                    coverage_tick(workers);
                    return !cancel_requested(id);
                });
            });
        };
        for (auto &worker : workers) {
            if (!worker->wait_cpu) start_worker(worker.get());
        }
        foreign = visual::extract_scene_frames(foreign_request, make_prog(&foreign_frac));
        foreign_frac.store(1.0);
        tick();
        bool need_cpu = false;
        for (const auto &worker : workers) {
            if (worker->wait_cpu) need_cpu = true;
        }
        if (need_cpu && cpu_free) {
            while (!cpu_free->load() && !cancel_requested(id)) {
                std::this_thread::sleep_for(std::chrono::milliseconds(40));
            }
        }
        for (auto &worker : workers) {
            if (worker->wait_cpu && !cancel_requested(id)) start_worker(worker.get());
        }
        for (auto &worker : workers) {
            if (worker->thread.joinable()) worker->thread.join();
        }
        for (auto &worker : workers) {
            if (worker->result.error == "cancelled") return failure("cancelled", "Cancelled");
            if (!worker->result.error.empty()) return failure("extract_failed", worker->result.error);
            if (ref.frames.empty()) ref = std::move(worker->result);
            else merge_scene_frames(ref, worker->result);
        }
    }
    ref_frac.store(1.0);
    foreign_frac.store(std::max(1.0, foreign_frac.load()));
    tick();
    if (ref.error == "cancelled" || foreign.error == "cancelled") return failure("cancelled", "Cancelled");
    if (!ref.error.empty()) return failure("extract_failed", ref.error);
    if (!foreign.error.empty()) return failure("extract_failed", foreign.error);
    if (ref.frames.empty()) return failure("extract_failed", "Frame extraction yielded zero frames or timestamps");
    options.ref_duration = ref.duration;
    auto compare_report = progress.range(ProgressLane::Compare, "compare_scenes");
    options.progress = [&](double fraction) {
        compare_report(fraction);
        return !cancel_requested(id);
    };
    auto matched = visual::find_anchors(ref.frames, foreign.frames, options);
    if (matched.error == "cancelled") return failure("cancelled", "Cancelled");
    stats = {{"refFrames", matched.stats.ref_frames},
             {"foreignFrames", matched.stats.foreign_frames},
             {"afterTemporal", matched.stats.after_temporal},
             {"hw",
              {{"ref", {{"backend", ref.hw_backend}, {"adapter", ref.hw_adapter}, {"reason", ref.hw_reason}}},
               {"foreign",
                {{"backend", foreign.hw_backend}, {"adapter", foreign.hw_adapter}, {"reason", foreign.hw_reason}}}}}};
    json anchors = json::array();
    auto push = [&](double ref_t, double foreign_t, const std::string &origin, const std::string &rf,
                    const std::string &ff, double score) {
        anchors.push_back({{"ref", ref_t},
                           {"foreign", foreign_t},
                           {"origin", origin},
                           {"refFrame", rf},
                           {"foreignFrame", ff},
                           {"score", score}});
    };
    if (!config.force_sync_only) {
        if (!matched.error.empty() && config.force_sync_points.empty() && config.uniform_interval <= 0) {
            return failure("no_anchors", matched.error);
        }
        for (const auto &pair : matched.pairs) {
            char rf[32], ff[32];
            std::snprintf(rf, sizeof(rf), "frame_%06d.png", pair.ref_number);
            std::snprintf(ff, sizeof(ff), "frame_%06d.png", pair.foreign_number);
            push(pair.ref_time, pair.foreign_time, "visual", rf, ff, pair.score);
        }
    }
    if (audio.ref_end > audio.ref_start && audio.foreign_end > audio.foreign_start) {
        auto extra = append_uniform_samples(config, audio, anchors, id, progress);
        if (extra.value("ok", false) != true) return extra;
    }
    return {{"ok", true}, {"anchors", std::move(anchors)}};
}

json cancelled_result(const std::string &id, const JobConfig &config, json &checkpoint, const char *stage) {
    store::take_command(id);
    save_row(id, "cancelled", stage, config, checkpoint, {});
    log_job(diag::Level::Warning, stage, "Job cancelled", config, {{"status", "cancelled"}});
    return {{"schemaVersion", 1}, {"ok", true}, {"id", id}, {"status", "cancelled"}, {"stage", stage}};
}

json halt_if_requested(const std::string &id, const JobConfig &config, json &checkpoint, const char *stage) {
    const auto cmd = store::peek_command(id);
    if (cmd == "cancel") return cancelled_result(id, config, checkpoint, stage);
    if (cmd == "pause") {
        store::take_command(id);
        save_row(id, "paused", stage, config, checkpoint, {});
        log_job(diag::Level::Info, stage, "Job paused", config, {{"status", "paused"}});
        return {{"schemaVersion", 1},
                {"ok", true},
                {"id", id},
                {"status", "paused"},
                {"stage", stage},
                {"checkpoint", checkpoint}};
    }
    return json();
}

json segments_json(const std::vector<temporal::Segment> &segments) {
    json out = json::array();
    for (const auto &s : segments) {
        json row = {{"index", s.index},
                    {"refStart", s.ref_start},
                    {"refEnd", s.ref_end},
                    {"foreignStart", s.foreign_start},
                    {"foreignEnd", s.foreign_end},
                    {"refDuration", s.ref_duration},
                    {"foreignDuration", s.foreign_duration},
                    {"speedFactor", s.speed_factor}};
        if (s.diff_percent) row["diffPercent"] = *s.diff_percent;
        out.push_back(std::move(row));
    }
    return out;
}

json run_job_with(JobConfig config, json checkpoint, bool skip_matching) {
    const std::string id = make_id(config);
    config.job_id = id;
    if (checkpoint.is_null() || !checkpoint.is_object()) checkpoint = json::object();
    StageClock clock;
    json warnings = json::array();
    diag::bind_job(id, config.batch_id);
    log_job(diag::Level::Info, "start", "Job started", config,
            {{"input", {{"ref", config.ref}, {"foreign", config.foreign}}},
             {"output", config.output},
             {"kind", config.kind},
             {"muxCodec", config.mux_codec}});
    auto fail = [&](const char *code, const std::string &message, const char *stage) {
        save_row(id, "failed", stage, config, checkpoint, message);
        log_job(diag::Level::Error, stage, message, config,
                {{"errorCode", code}, {"status", "failed"}, {"profile", clock.finish()}});
        return failure(code, message);
    };
    if (!config.db_path.empty()) {
        auto opened = store::open(config.db_path);
        if (!opened.ok) return failure("store_failed", opened.error);
    }
    if (config.ref.empty() || config.foreign.empty() || config.output.empty()) {
        return fail("invalid_request", "Reference, foreign and output paths are required", "prepare");
    }
    if (!config.auto_detect && config.ref_stream_idx.empty() && config.foreign_stream_idx.empty()) {
        return fail("invalid_request", "autoDetect is off; set refStreamIdx and foreignStreamIdx", "prepare");
    }
    if (mux::file_exists(config.output) && !config.overwrite) {
        save_row(id, "skipped", "prepare", config, checkpoint, "Output already exists");
        log_job(diag::Level::Warning, "prepare", "Output already exists", config,
                {{"errorCode", "output_exists"}, {"status", "skipped"}, {"output", config.output}});
        return {{"schemaVersion", 1},
                {"ok", false},
                {"id", id},
                {"status", "skipped"},
                {"error", {{"code", "output_exists"}, {"message", "Output already exists"}}},
                {"output", config.output}};
    }
    save_row(id, "analyzing", "prepare", config, checkpoint, {});
    if (auto halt = halt_if_requested(id, config, checkpoint, "prepare"); halt.contains("status")) return halt;
    JobProgress progress(id);
    progress.set_lane(ProgressLane::Probe, 0, "probe_ref");
    const json ref_probe = probe_media(config.ref);
    progress.set_lane(ProgressLane::Probe, 0.5, "probe_foreign");
    const json foreign_probe = probe_media(config.foreign);
    if (ref_probe["ok"] != true) return fail("probe_failed", "Cannot probe reference", "probe");
    if (foreign_probe["ok"] != true) return fail("probe_failed", "Cannot probe foreign", "probe");

    progress.set_lane(ProgressLane::Probe, 1, "select_tracks");
    tracks::SelectRequest select;
    for (const auto &item : foreign_probe["streams"]) select.streams.push_back(stream_from_json(item));
    select.foreign_tracks = config.foreign_tracks;
    select.ref_lang = config.ref_lang;
    select.foreign_lang = config.foreign_lang;
    select.ref_stream_index = parse_index(config.ref_stream_idx);
    select.foreign_stream_index = parse_index(config.foreign_stream_idx);
    tracks::SelectRequest ref_select = select;
    ref_select.streams.clear();
    for (const auto &item : ref_probe["streams"]) ref_select.streams.push_back(stream_from_json(item));

    int ref_index = -1;
    std::vector<tracks::Selected> foreign_tracks;
    std::vector<int> mux_foreign_indices;
    bool filter_ref_audio = false;
    std::vector<int> keep_ref_audio;
    if (!config.output_tracks.empty() || !config.diagnostic_tracks.empty()) {
        tracks::PlanRequest plan;
        plan.ref_streams = ref_select.streams;
        plan.foreign_streams = select.streams;
        plan.skip_diagnostic = config.skip_diagnostic;
        plan.output_path = config.output;
        plan.mux_codec = config.mux_codec;
        for (const auto &pick : config.diagnostic_tracks) plan.diagnostic.push_back({pick.role, pick.index});
        for (const auto &pick : config.output_tracks) plan.output.push_back({pick.role, pick.index});
        auto planned = tracks::plan_tracks(plan);
        for (const auto &warning : planned.warnings) {
            warnings.push_back({{"code", warning.code},
                                {"message", warning.message},
                                {"role", warning.role},
                                {"index", warning.index}});
            log_job(diag::Level::Warning, "tracks", warning.message, config,
                    {{"errorCode", warning.code}, {"role", warning.role}, {"index", warning.index}});
        }
        if (!planned.ok) return fail(planned.error_code.c_str(), planned.error_message, "tracks");
        ref_index = planned.ref_index;
        foreign_tracks = planned.sync_tracks;
        mux_foreign_indices = planned.mux_foreign_indices;
        filter_ref_audio = planned.filter_reference_audio;
        keep_ref_audio = planned.keep_reference_audio;
        if (foreign_tracks.empty() && planned.matching_foreign_index >= 0) {
            tracks::Selected matching;
            matching.stream_index = planned.matching_foreign_index;
            for (const auto &stream : plan.foreign_streams) {
                if (stream.index == planned.matching_foreign_index) {
                    matching.language = stream.language;
                    matching.title = stream.title;
                    break;
                }
            }
            foreign_tracks.push_back(matching);
        }
    } else {
        auto ref_chosen = tracks::select_tracks(ref_select);
        auto foreign_chosen = tracks::select_tracks(select);
        if (!foreign_chosen.ok) return fail(foreign_chosen.error_code.c_str(), foreign_chosen.error_message, "tracks");
        ref_index = ref_chosen.ref_index.value_or(ref_chosen.foreign_index.value_or(-1));
        foreign_tracks = foreign_chosen.tracks;
        for (const auto &track : foreign_tracks) mux_foreign_indices.push_back(track.stream_index);
    }
    if (ref_index < 0) return fail("no_ref_audio", "Reference audio track was not found", "tracks");
    if (foreign_tracks.empty()) return fail("no_foreign_audio", "No foreign audio tracks selected", "tracks");

    std::vector<mux::UpmixTrack> upmix;
    std::vector<int> upmix_foreign;
    if (config.upmix_enabled) {
        if (config.upmix_tracks.empty()) return fail("invalid_upmix", "Select stereo tracks for upmix", "tracks");
        for (const auto &output : {config.output, config.output_audio}) {
            if (output.empty()) continue;
            for (const auto &input : {config.ref, config.foreign}) {
                std::error_code ec;
                if (std::filesystem::equivalent(std::filesystem::u8path(output), std::filesystem::u8path(input), ec)) {
                    return fail("invalid_upmix", "The output must not overwrite an input file", "tracks");
                }
            }
        }
        std::vector<int> upmix_ref;
        for (const auto &pick : config.upmix_tracks) {
            const bool ref = pick.role == "ref";
            const auto &streams = ref ? ref_probe["streams"] : foreign_probe["streams"];
            const auto &selected = ref ? keep_ref_audio : mux_foreign_indices;
            const auto item = std::find_if(streams.begin(), streams.end(), [&](const json &stream) {
                return stream.value("index", -1) == pick.index && stream.value("type", "") == "audio";
            });
            if (item == streams.end() || ((!ref || filter_ref_audio) &&
                std::find(selected.begin(), selected.end(), pick.index) == selected.end())) {
                return fail("invalid_upmix", "Upmix track is not selected for the final file: " +
                            pick.role + " #" + std::to_string(pick.index), "tracks");
            }
            const auto layout = item->value("channelLayout", std::string());
            if (item->value("channels", 0) != 2 || (!layout.empty() && layout != "stereo")) {
                return fail("invalid_upmix", "Selected track is not stereo: " +
                            pick.role + " #" + std::to_string(pick.index), "tracks");
            }
            auto &indices = ref ? upmix_ref : upmix_foreign;
            if (std::find(indices.begin(), indices.end(), pick.index) != indices.end()) continue;
            indices.push_back(pick.index);
            if (ref) {
                mux::AddedTrack source;
                source.path = config.ref;
                if ((*item)["language"].is_string()) source.language = (*item)["language"].get<std::string>();
                if ((*item)["title"].is_string()) source.title = (*item)["title"].get<std::string>();
                source.start_seconds = item->value("startSeconds", 0.0);
                apply_track_meta(source, config, "ref", pick.index);
                upmix.push_back({std::move(source), pick.index});
            }
        }
        if (!config.upmix_keep_stereo && !upmix_ref.empty()) {
            if (!filter_ref_audio) {
                for (const auto &stream : ref_select.streams)
                    if (stream.type == "audio") keep_ref_audio.push_back(stream.index);
                filter_ref_audio = true;
            }
            for (int index : upmix_ref) {
                keep_ref_audio.erase(std::remove(keep_ref_audio.begin(), keep_ref_audio.end(), index), keep_ref_audio.end());
            }
        }
    }

    const std::string work = work_path(config, id);
    std::string dir_error;
    if (!io::ensure_dirs(work, dir_error)) return fail("work_dir_failed", dir_error, "prepare");
    WorkDirGuard work_guard;
    work_guard.path = work;
    {
        const std::string owner = join(work, "owner.json");
#ifdef _WIN32
        json body = {{"jobId", id}, {"pid", static_cast<int>(GetCurrentProcessId())}};
#else
        json body = {{"jobId", id}, {"pid", 0}};
#endif
        std::string ignored;
        const auto text = body.dump();
        io::write_file(owner, text.data(), text.size(), ignored);
    }
    clock.lap("prepare");

    const std::string ref_wav = join(work, "ref.wav");
    std::vector<std::pair<tracks::Selected, std::string>> foreign_wavs;
    temporal::AudioBounds audio_bounds;
    json anchors = json::array();
    json stats;
    const bool resume_matching = skip_matching && checkpoint.contains("anchors") && checkpoint["anchors"].is_array() &&
                                 !checkpoint["anchors"].empty();
    std::string cache_key;
    bool cache_hit = false;
    if (resume_matching) {
        anchors = checkpoint["anchors"];
        checkpoint["cache"] = "resume";
    } else {
        if (cancel_requested(id)) return cancelled_result(id, config, checkpoint, "matching");
        cache_key = config.use_cache ? cache::cache_key(config) : std::string();
        auto cached = cache::load_anchors(config, cache_key);
        if (cached.hit && !config.force_sync_only) {
            anchors = cached.anchors;
            checkpoint["cache"] = "hit";
            cache_hit = true;
        }
    }
    const bool run_visual = !resume_matching && !cache_hit;
    if (run_visual && config.max_workers > 0) {
#ifdef _WIN32
        _putenv_s("OMP_NUM_THREADS", std::to_string(config.max_workers).c_str());
#endif
    }

    json found;
    std::thread visual_thread;
    std::atomic<bool> audio_done{false};
    const bool overlap = run_visual && !pipeline_serial();
    if (overlap) {
        log_job(diag::Level::Info, "audio", "Overlapping audio extract with scene matching", config,
                {{"foreignTracks", static_cast<int>(foreign_tracks.size())},
                 {"audioWorkers", foreign_audio_workers(config, static_cast<int>(foreign_tracks.size()))}});
        visual_thread = std::thread([&] {
            temporal::AudioBounds pending;
            found = visual_anchors(config, pending, stats, id, progress, ref_probe, foreign_probe, &audio_done);
        });
    }

    const int units = static_cast<int>(foreign_tracks.size()) + 1;
    std::vector<double> unit_frac(static_cast<size_t>(units), 0.0);
    std::mutex frac_mu;
    auto tick_audio = [&](int unit, double fraction) {
        std::lock_guard<std::mutex> lock(frac_mu);
        unit_frac[static_cast<size_t>(unit)] = std::clamp(fraction, 0.0, 1.0);
        double sum = 0;
        for (double value : unit_frac) sum += value;
        const double audio_pct = 100.0 * sum / static_cast<double>(units);
        progress.activity("audio", "audio", audio_pct);
        progress.set_lane(ProgressLane::Audio, sum / static_cast<double>(units), "audio");
    };
    auto cancel_fn = [&] { return cancel_requested(id); };

    WavJob ref_job;
    std::thread ref_thread([&] {
        ref_job = decode_and_bounds(config.ref, ref_index, ref_wav, config.db_threshold, cancel_fn,
                                    [&](double fraction) { tick_audio(0, fraction); });
    });
    std::vector<WavJob> foreign_jobs(foreign_tracks.size());
    const int workers = foreign_audio_workers(config, static_cast<int>(foreign_tracks.size()));
    std::atomic<int> next_track{0};
    std::vector<std::thread> pool;
    pool.reserve(static_cast<size_t>(workers));
    for (int w = 0; w < workers; ++w) {
        pool.emplace_back([&] {
            for (;;) {
                const int i = next_track.fetch_add(1);
                if (i >= static_cast<int>(foreign_tracks.size())) break;
                const std::string wav = join(work, "foreign-" + std::to_string(i) + ".wav");
                auto job = decode_and_bounds(config.foreign, foreign_tracks[static_cast<size_t>(i)].stream_index, wav,
                                             config.db_threshold, cancel_fn,
                                             [&, i](double fraction) { tick_audio(i + 1, fraction); });
                job.track = foreign_tracks[static_cast<size_t>(i)];
                foreign_jobs[static_cast<size_t>(i)] = std::move(job);
            }
        });
    }
    ref_thread.join();
    for (auto &worker : pool) worker.join();
    audio_done.store(true);
    progress.set_lane(ProgressLane::Audio, 1, "audio");

    auto join_visual = [&] {
        if (visual_thread.joinable()) visual_thread.join();
    };
    if (ref_job.error == "cancelled") {
        join_visual();
        return cancelled_result(id, config, checkpoint, "audio");
    }
    if (!ref_job.error.empty()) {
        join_visual();
        if (ref_job.error == "bounds_failed") return fail("bounds_failed", "Reference audio bounds not found", "audio");
        return fail("extract_failed", ref_job.error, "audio");
    }
    audio_bounds.ref_start = ref_job.bounds.start;
    audio_bounds.ref_end = ref_job.bounds.end;
    for (size_t i = 0; i < foreign_jobs.size(); ++i) {
        auto &job = foreign_jobs[i];
        if (job.error == "cancelled") {
            join_visual();
            return cancelled_result(id, config, checkpoint, "audio");
        }
        if (!job.error.empty()) {
            join_visual();
            if (job.error == "bounds_failed") return fail("bounds_failed", "Foreign audio bounds not found", "audio");
            return fail("extract_failed", job.error, "audio");
        }
        if (i == 0) {
            audio_bounds.foreign_start = job.bounds.start;
            audio_bounds.foreign_end = job.bounds.end;
        }
        foreign_wavs.emplace_back(job.track, job.wav);
    }
    if (auto halt = halt_if_requested(id, config, checkpoint, "audio"); halt.contains("status")) {
        join_visual();
        return halt;
    }
    clock.lap("audio");

    if (overlap) {
        join_visual();
        if (found["ok"] != true) {
            const auto code = found["error"]["code"].get<std::string>();
            if (code == "cancelled") return cancelled_result(id, config, checkpoint, "matching");
            return fail(code.c_str(), found["error"]["message"].get<std::string>(), "matching");
        }
        anchors = found["anchors"];
        if (stats.contains("hw")) checkpoint["hw"] = stats["hw"];
        auto extra = append_uniform_samples(config, audio_bounds, anchors, id, progress);
        if (extra.value("ok", false) != true) {
            const auto code = extra["error"]["code"].get<std::string>();
            if (code == "cancelled") return cancelled_result(id, config, checkpoint, "matching");
            return fail(code.c_str(), extra["error"]["message"].get<std::string>(), "matching");
        }
        std::string cache_error;
        if (config.use_cache && !cache::save_anchors(config, cache_key, anchors, cache_error)) {
            warnings.push_back({{"code", "cache_write_failed"}, {"message", cache_error}});
        }
        checkpoint["cache"] = "miss";
    } else if (run_visual) {
        auto serial_found = visual_anchors(config, audio_bounds, stats, id, progress, ref_probe, foreign_probe, nullptr);
        if (serial_found["ok"] != true) {
            const auto code = serial_found["error"]["code"].get<std::string>();
            if (code == "cancelled") return cancelled_result(id, config, checkpoint, "matching");
            return fail(code.c_str(), serial_found["error"]["message"].get<std::string>(), "matching");
        }
        anchors = serial_found["anchors"];
        if (stats.contains("hw")) checkpoint["hw"] = stats["hw"];
        std::string cache_error;
        if (config.use_cache && !cache::save_anchors(config, cache_key, anchors, cache_error)) {
            warnings.push_back({{"code", "cache_write_failed"}, {"message", cache_error}});
        }
        checkpoint["cache"] = "miss";
        auto extra = append_uniform_samples(config, audio_bounds, anchors, id, progress);
        if (extra.value("ok", false) != true) {
            const auto code = extra["error"]["code"].get<std::string>();
            if (code == "cancelled") return cancelled_result(id, config, checkpoint, "matching");
            return fail(code.c_str(), extra["error"]["message"].get<std::string>(), "matching");
        }
    }
    if (!run_visual) {
        const char *reason = resume_matching ? "resume" : "cache_hit";
        progress.complete(ProgressLane::Scenes, "load_anchors", reason);
        progress.complete(ProgressLane::Compare, "load_anchors", reason);
        progress.complete(ProgressLane::Sample, "load_anchors", reason);
    }
    if (!config.force_sync_points.empty()) {
        auto forced = temporal::parse_force_points(config.force_sync_points);
        int index = 1;
        for (const auto &point : forced.points) {
            char rf[40], ff[40];
            std::snprintf(rf, sizeof(rf), "FORCED_SYNC_%03d_ref", index);
            std::snprintf(ff, sizeof(ff), "FORCED_SYNC_%03d_foreign", index);
            anchors.push_back({{"ref", point.first},
                               {"foreign", point.second},
                               {"origin", "manual"},
                               {"refFrame", rf},
                               {"foreignFrame", ff}});
            ++index;
        }
    }

    progress.set_lane(ProgressLane::Segments, 1, "compute_segments");
    temporal::SegmentRequest segments;
    segments.policy = temporal::Policy::Legacy;
    segments.audio = audio_bounds;
    segments.min_segment_duration = config.min_segment_duration;
    for (const auto &item : anchors) {
        temporal::Anchor anchor;
        anchor.ref = item["ref"].get<double>();
        anchor.foreign = item["foreign"].get<double>();
        const auto origin = item.value("origin", std::string("visual"));
        anchor.origin = origin == "manual" ? temporal::Origin::Manual : temporal::Origin::Visual;
        if (item.contains("refFrame") && item["refFrame"].is_string()) anchor.ref_frame = item["refFrame"].get<std::string>();
        if (item.contains("foreignFrame") && item["foreignFrame"].is_string())
            anchor.foreign_frame = item["foreignFrame"].get<std::string>();
        segments.anchors.push_back(anchor);
    }
    auto segmented = temporal::compute_segments(segments);
    if (!segmented.ok) return fail(segmented.error_code.c_str(), segmented.error_message, "segments");
    checkpoint["anchors"] = anchors;
    checkpoint["segments"] = segments_json(segmented.segments);
    checkpoint["audio"] = {{"refStart", audio_bounds.ref_start},
                           {"refEnd", audio_bounds.ref_end},
                           {"foreignStart", audio_bounds.foreign_start},
                           {"foreignEnd", audio_bounds.foreign_end}};
    clock.lap("matching");
    save_row(id, "analyzing", "matching", config, checkpoint, {});
    if (auto halt = halt_if_requested(id, config, checkpoint, "matching"); halt.contains("status")) return halt;
    if (config.pause_after == "matching") {
        log_job(diag::Level::Info, "matching", "Paused after matching for diagnostic review", config,
                {{"reviewBeforeRender", config.review_before_render}, {"pauseAfter", config.pause_after}});
        save_row(id, "paused", "matching", config, checkpoint, {});
        return {{"schemaVersion", 1},
                {"ok", true},
                {"id", id},
                {"status", "paused"},
                {"stage", "matching"},
                {"checkpoint", checkpoint}};
    }
    log_job(diag::Level::Info, "matching", "Continuing pipeline without diagnostic pause", config,
            {{"reviewBeforeRender", config.review_before_render}});

    save_row(id, "rendering", "audio", config, checkpoint, {});
    if (auto halt = halt_if_requested(id, config, checkpoint, "audio"); halt.contains("status")) return halt;
    std::vector<mux::AddedTrack> synced_audio;
    std::vector<std::pair<double, double>> times;
    for (const auto &anchor : segmented.anchors) times.emplace_back(anchor.ref, anchor.foreign);
    int mux_track_count = 0;
    for (const auto &item : foreign_wavs) {
        if (std::find(mux_foreign_indices.begin(), mux_foreign_indices.end(), item.first.stream_index) !=
            mux_foreign_indices.end())
            ++mux_track_count;
    }
    if (mux_track_count <= 0) progress.complete(ProgressLane::Sync, "sync_audio", "no_tracks");
    int out_n = 0;
    for (const auto &item : foreign_wavs) {
        if (std::find(mux_foreign_indices.begin(), mux_foreign_indices.end(), item.first.stream_index) ==
            mux_foreign_indices.end()) {
            continue;
        }
        const std::string synced = config.output_audio.empty() || out_n > 0
                                       ? join(work, "synced-" + std::to_string(out_n) + ".wav")
                                       : config.output_audio;
        audio::SyncRequest sync;
        sync.foreign_wav = item.second;
        sync.output = synced;
        sync.anchors = times;
        sync.first_adjust_ms = config.first_segment_adjust;
        sync.last_adjust_ms = config.last_segment_adjust;
        sync.cancel = [&] { return cancel_requested(id); };
        const int track_i = out_n;
        const double denom = static_cast<double>(std::max(1, mux_track_count));
        sync.progress = [&progress, track_i, denom](double fraction) {
            const double f = std::clamp(fraction, 0.0, 1.0);
            progress.set_lane(ProgressLane::Sync, (static_cast<double>(track_i) + f) / denom, "sync_audio");
            progress.activity("sync_audio", "sync_audio", f * 100.0);
        };
        auto result = audio::sync_audio(sync);
        if (result.error == "cancelled") return cancelled_result(id, config, checkpoint, "audio");
        if (!result.ok) return fail("sync_failed", result.error, "audio");
        mux::AddedTrack added;
        added.path = synced;
        added.language = item.first.language.empty() ? config.foreign_lang : item.first.language;
        if (added.language.empty()) added.language = "und";
        added.title = item.first.title;
        apply_track_meta(added, config, "foreign", item.first.stream_index);
        const bool upmix_selected = std::find(upmix_foreign.begin(), upmix_foreign.end(),
                                              item.first.stream_index) != upmix_foreign.end();
        if (upmix_selected) {
            upmix.push_back({added, -1});
        }
        if (!upmix_selected || config.upmix_keep_stereo) synced_audio.push_back(std::move(added));
        ++out_n;
    }
    clock.lap("sync");

    std::vector<mux::AddedTrack> subtitles;
    if (!config.no_subtitles) {
        audio::ExtractSubtitlesRequest request;
        request.path = config.foreign;
        request.output_dir = work;
        request.anchors = times;
        request.remap = true;
        request.cancel = [&] { return cancel_requested(id); };
        request.progress = progress.range(ProgressLane::Subtitles, "process_subtitles");
        auto extracted = audio::extract_subtitles(request);
        if (extracted.error == "cancelled") return cancelled_result(id, config, checkpoint, "subtitles");
        if (extracted.ok) {
            for (const auto &file : extracted.files) {
                mux::AddedTrack track;
                track.path = file.path;
                track.language = file.language.empty() ? config.foreign_lang : file.language;
                if (track.language.empty()) track.language = "und";
                subtitles.push_back(std::move(track));
            }
        } else if (!extracted.error.empty()) {
            warnings.push_back({{"code", "subtitle_extract_failed"}, {"message", extracted.error}});
        }
        if (!config.subtitle.empty()) {
            std::string text_error;
            const std::string text = subtitles::read_text_file(config.subtitle, text_error);
            if (text.empty()) {
                warnings.push_back({{"code", "external_subtitle_failed"},
                                    {"message", text_error.empty() ? "Cannot read external subtitle" : text_error}});
            } else {
                const auto kind = subtitles::detect_kind(config.subtitle, "");
                auto remapped = subtitles::remap_text(text, kind, times);
                if (!remapped.ok || remapped.output.empty()) {
                    warnings.push_back({{"code", "external_subtitle_failed"},
                                        {"message", remapped.error_message.empty() ? "Cannot remap external subtitle"
                                                                                   : remapped.error_message}});
                } else {
                    const std::string dest = join(work, kind == subtitles::Kind::Ass ? "external-sub.ass" : "external-sub.srt");
                    std::string write_error;
                    if (!subtitles::write_text_file(dest, remapped.output, write_error)) {
                        warnings.push_back({{"code", "external_subtitle_failed"}, {"message", write_error}});
                    } else {
                        mux::AddedTrack track;
                        track.path = dest;
                        track.language = config.foreign_lang.empty() ? "und" : config.foreign_lang;
                        subtitles.push_back(std::move(track));
                    }
                }
            }
        }
        progress.set_lane(ProgressLane::Subtitles, 1, "process_subtitles");
    } else {
        progress.complete(ProgressLane::Subtitles, "process_subtitles", "disabled");
    }

    save_row(id, "publishing", "mux", config, checkpoint, {});
    if (auto halt = halt_if_requested(id, config, checkpoint, "mux"); halt.contains("status")) return halt;
    mux::MuxRequest mux_request;
    mux_request.reference = config.ref;
    mux_request.output = config.output;
    mux_request.audio = synced_audio;
    mux_request.subtitles = subtitles;
    mux_request.codec = config.mux_codec;
    mux_request.bitrate = config.mux_bitrate;
    mux_request.overwrite = config.overwrite;
    mux_request.clean_track_names = config.clean_track_names;
    mux_request.filter_reference_audio = filter_ref_audio;
    mux_request.keep_reference_audio = keep_ref_audio;
    mux_request.reference_stamps = reference_stamps_from(config);
    mux_request.upmix = std::move(upmix);
    mux_request.upmix_codec = config.upmix_codec;
    mux_request.upmix_bitrate = config.upmix_bitrate;
    mux_request.upmix_work_dir = work;
    mux_request.cancel = [&] { return cancel_requested(id); };
    if (mux_request.upmix.empty()) progress.complete(ProgressLane::Upmix, "upmix_audio", "disabled");
    if (config.mux_codec == "copy" || config.mux_codec == "pcm_s16le")
        progress.complete(ProgressLane::Encode, "encode_audio", "copy");
    progress.set_lane(ProgressLane::Mux, 0, "wait_mux");
    mux_request.progress = [&](const char *step, double fraction) {
        const double f = std::clamp(fraction, 0.0, 1.0);
        const std::string_view name(step ? step : "");
        if (name == "upmix_audio") {
            progress.set_lane(ProgressLane::Upmix, f, step);
            progress.activity("upmix_audio", step, f * 100.0);
        } else if (name == "encode_audio") {
            progress.set_lane(ProgressLane::Encode, f, step);
            progress.activity("encode_audio", step, f * 100.0);
        } else if (name == "mux_streams") {
            progress.set_lane(ProgressLane::Mux, f, step);
            progress.activity("mux_streams", step, f * 100.0);
        } else {
            progress.set_lane(ProgressLane::Publish, f, step);
            progress.activity(step, step, f * 100.0);
        }
    };
    auto muxed = mux::mux(mux_request);
    if (muxed.error_code == "cancelled") return cancelled_result(id, config, checkpoint, "mux");
    if (!muxed.ok) return fail(muxed.error_code.c_str(), muxed.error, "mux");
    progress.complete(ProgressLane::Encode, "encode_audio", "mux_done");
    progress.complete(ProgressLane::Upmix, "upmix_audio", "mux_done");
    progress.set_lane(ProgressLane::Mux, 1, "mux_streams");
    checkpoint["published"] = true;
    checkpoint["publishedPath"] = config.output;

    if (config.extract_audio || config.extract_subtitles) {
        mux::ExtractSyncedRequest extract;
        extract.output_video = config.output;
        extract.reference = config.ref;
        extract.audio_count = config.extract_audio ? static_cast<int>(synced_audio.size() + mux_request.upmix.size()) : 0;
        extract.subtitle_count = config.extract_subtitles ? static_cast<int>(subtitles.size()) : 0;
        if (mux_request.filter_reference_audio) {
            extract.retained_reference_audio_count = static_cast<int>(mux_request.keep_reference_audio.size());
        }
        extract.progress = progress.range(ProgressLane::Publish, "export_tracks");
        auto extracted = mux::extract_synced(extract);
        if (!extracted.ok) return fail(extracted.error_code.c_str(), extracted.error, "extract");
        if (config.delete_after_extract) mux::remove_file(config.output);
    }
    progress.set_lane(ProgressLane::Publish, 1, "finalize");
    if (!config.output_csv.empty()) {
        const auto csv = csv_text(segmented.segments);
        std::string csv_error;
        if (!io::write_file(config.output_csv, csv.data(), csv.size(), csv_error)) {
            warnings.push_back({{"code", "csv_write_failed"}, {"message", csv_error}});
        }
    }
    clock.lap("mux");
    checkpoint["profile"] = clock.finish();
    checkpoint["warnings"] = warnings;
    save_row(id, "completed", "done", config, checkpoint, {});
    log_job(diag::Level::Info, "done", "Job completed", config,
            {{"status", "completed"}, {"output", config.output}, {"profile", checkpoint["profile"]}});
    return {{"schemaVersion", 1},
            {"ok", true},
            {"id", id},
            {"status", "completed"},
            {"output", config.output},
            {"inventory", muxed.inventory},
            {"trackCount", synced_audio.size()},
            {"subtitleCount", subtitles.size()},
            {"cache", checkpoint["cache"]},
            {"warnings", warnings},
            {"profile", checkpoint["profile"]},
            {"checkpoint", checkpoint}};
}

}  // namespace

json progress_snapshot() {
    std::lock_guard<std::mutex> lock(progress_mutex);
    json jobs = json::object();
    for (const auto &[id, sample] : active_progress) {
        json activities = json::array();
        for (const auto &item : sample.activities) {
            json row = {{"id", item.id}, {"step", item.step}, {"percent", item.percent}, {"estimated", item.estimated}};
            if (!item.detail.empty()) row["detail"] = item.detail;
            activities.push_back(std::move(row));
        }
        jobs[id] = {{"step", sample.step},
                    {"percent", sample.percent},
                    {"stepPercent", sample.step_percent},
                    {"estimated", sample.estimated},
                    {"activities", std::move(activities)}};
    }
    return {{"schemaVersion", 1}, {"ok", true}, {"progress", std::move(jobs)}};
}

json run_job(JobConfig config) {
    if (config.review_before_render && config.pause_after.empty()) {
        config.pause_after = "matching";
        log_job(diag::Level::Info, "start", "Interactive review requested; will pause after matching", config,
                {{"reviewBeforeRender", true}, {"pauseAfter", "matching"}});
    }
    json checkpoint = json::object();
    bool skip = false;
    if (!config.db_path.empty() && !config.job_id.empty()) {
        auto opened = store::open(config.db_path);
        if (!opened.ok) return failure("store_failed", opened.error);
        store::JobRow row;
        if (store::load(config.job_id, row)) {
            try {
                auto stored = job_config_from_json(json::parse(row.config.empty() ? "{}" : row.config));
                config.overwrite = stored.overwrite;
                if (config.display_id.empty()) config.display_id = stored.display_id;
            } catch (...) {
            }
            if (!row.checkpoint.empty()) {
                try {
                    checkpoint = json::parse(row.checkpoint);
                    skip = checkpoint.contains("anchors") && checkpoint["anchors"].is_array() &&
                           !checkpoint["anchors"].empty();
                } catch (...) {
                }
            }
        }
    }
    return run_job_with(std::move(config), std::move(checkpoint), skip);
}

json enqueue_job(JobConfig config) {
    if (config.db_path.empty()) return failure("invalid_request", "dbPath is required to enqueue");
    auto opened = store::open(config.db_path);
    if (!opened.ok) return failure("store_failed", opened.error);
    if (config.kind != "batch" && (config.ref.empty() || config.foreign.empty() || config.output.empty())) {
        return failure("invalid_request", "Reference, foreign and output paths are required");
    }
    const std::string id = make_id(config);
    config.job_id = id;
    store::allow_write(id);
    store::clear_command(id);
    json checkpoint = json::object();
    save_row(id, "queued", "queued", config, checkpoint, {});
    log_job(diag::Level::Info, "queued", "Job enqueued", config,
            {{"status", "queued"},
             {"reviewBeforeRender", config.review_before_render},
             {"pauseAfter", config.pause_after},
             {"input", {{"ref", config.ref}, {"foreign", config.foreign}}},
             {"output", config.output}});
    return {{"schemaVersion", 1},
            {"ok", true},
            {"id", id},
            {"status", "queued"},
            {"stage", "queued"},
            {"config", job_config_to_json(config)}};
}

json resume_job(const std::string &id, bool defer) {
    store::JobRow row;
    if (!store::load(id, row)) return failure("not_found", "Job was not found");
    if (!job_state::can_resume(row.status)) {
        return failure("invalid_state", "Job cannot be resumed from status " + row.status);
    }
    JobConfig config;
    try {
        config = job_config_from_json(json::parse(row.config.empty() ? "{}" : row.config));
    } catch (...) {
        return failure("invalid_request", "Stored config is invalid");
    }
    config.job_id = id;
    config.review_before_render = false;
    config.pause_after.clear();
    store::clear_command(id);
    store::allow_write(id);
    row.status = job_state::kQueued;
    row.stage = "queued";
    row.attempt = row.attempt + 1;
    row.config = job_config_to_json(config).dump();
    row.error.clear();
    std::string error;
    if (!store::upsert(row, error)) return failure("store_failed", error);
    log_job(diag::Level::Info, "queued", "Job resumed", config, {{"status", "queued"}, {"attempt", row.attempt}});
    json checkpoint = json::object();
    if (!row.checkpoint.empty()) {
        try {
            checkpoint = json::parse(row.checkpoint);
        } catch (...) {
        }
    }
    json queued = {{"schemaVersion", 1},
                   {"ok", true},
                   {"id", id},
                   {"status", job_state::kQueued},
                   {"stage", "queued"},
                   {"checkpoint", checkpoint},
                   {"config", job_config_to_json(config)}};
    if (defer) return queued;
    return run_job(std::move(config));
}

json scan_batch(const JobConfig &config) {
    if (config.ref_dir.empty() || config.foreign_dir.empty()) {
        return failure("invalid_request", "Batch requires refDir and foreignDir");
    }
#ifdef _WIN32
    auto is_dir = [](const std::string &path) {
        int count = MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, nullptr, 0);
        std::wstring wide(count > 1 ? static_cast<size_t>(count - 1) : 0, L'\0');
        if (count > 1) MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, wide.data(), count);
        const DWORD attr = GetFileAttributesW(wide.c_str());
        return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY);
    };
#else
    auto is_dir = [](const std::string &path) { return !path.empty(); };
#endif
    if (!is_dir(config.ref_dir)) return failure("missing_ref_dir", "Reference directory not found");
    if (!is_dir(config.foreign_dir)) return failure("missing_foreign_dir", "Foreign directory not found");
    auto scanned = pairing::scan_directories(config.ref_dir, config.foreign_dir);
    if (!scanned.ok) return failure(scanned.error_code.c_str(), scanned.error);
    json pairs = json::array();
    for (const auto &item : scanned.pairs) {
        pairs.push_back({{"id", item.id}, {"ref", item.ref}, {"foreign", item.foreign}, {"output", item.output}});
    }
    return {{"schemaVersion", 1},
            {"ok", true},
            {"pairs", std::move(pairs)},
            {"unmatchedRef", scanned.unmatched_ref},
            {"unmatchedForeign", scanned.unmatched_foreign},
            {"ignoredRef", scanned.ignored_ref},
            {"ignoredForeign", scanned.ignored_foreign},
            {"refWithId", scanned.ref_with_id},
            {"foreignWithId", scanned.foreign_with_id}};
}

json run_batch(JobConfig config) {
    auto scanned = scan_batch(config);
    if (scanned["ok"] != true) return scanned;
    if (!config.output_dir.empty()) ensure_dirs(config.output_dir);
    if (config.db_path.empty() && !config.output_dir.empty()) config.db_path = join(config.output_dir, ".audioswitch.db");
    if (!config.db_path.empty()) store::open(config.db_path);
    if (config.batch_id.empty()) config.batch_id = diag::bind_batch();
    diag::emit(diag::Level::Info, "batch", "start", "Batch started",
               {{"refDir", config.ref_dir},
                {"foreignDir", config.foreign_dir},
                {"outputDir", config.output_dir},
                {"pairCount", scanned["pairs"].size()}},
               {}, config.batch_id);
    json jobs = json::array();
    int failed = 0;
    int skipped = 0;
    int completed = 0;
    for (const auto &item : scanned["pairs"]) {
        JobConfig one = config;
        one.kind = "single";
        one.ref = join(config.ref_dir, item["ref"].get<std::string>());
        one.foreign = join(config.foreign_dir, item["foreign"].get<std::string>());
        one.output = join(config.output_dir, item["output"].get<std::string>());
        one.job_id = item["id"].get<std::string>();
        one.batch_id = config.batch_id;
        auto result = run_job(one);
        if (result.value("status", "") == "skipped") ++skipped;
        else if (result["ok"] == true) ++completed;
        else ++failed;
        jobs.push_back({{"id", item["id"]}, {"ok", result["ok"]}, {"status", result.value("status", json("failed"))},
                        {"output", one.output},
                        {"error", result.contains("error") ? result["error"] : json(nullptr)}});
    }
    diag::emit(failed == 0 ? diag::Level::Info : diag::Level::Error, "batch", "done", "Batch finished",
               {{"completed", completed}, {"skipped", skipped}, {"failed", failed}}, {}, config.batch_id);
    return {{"schemaVersion", 1},
            {"ok", failed == 0},
            {"completed", completed},
            {"skipped", skipped},
            {"failed", failed},
            {"jobs", std::move(jobs)},
            {"unmatchedRef", scanned["unmatchedRef"]},
            {"unmatchedForeign", scanned["unmatchedForeign"]}};
}

}  // namespace audioswitch::job

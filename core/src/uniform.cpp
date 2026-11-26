// Amostragem uniforme: porta de run_uniform_sampling_stage / check_frame_quality /
// center_crop_and_resize do AVSync.py v18.1.

#include "visual.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>
#include <set>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

namespace audioswitch::visual {
namespace {

cv::Mat view(const GrayImage &image) {
    return cv::Mat(image.height, image.width, CV_8UC1, const_cast<uint8_t *>(image.pixels.data()));
}

double population_variance_u8(const GrayImage &gray) {
    const size_t n = gray.pixels.size();
    if (n == 0) return 0.0;
    double sum = 0.0;
    for (uint8_t p : gray.pixels) sum += p;
    const double mean = sum / static_cast<double>(n);
    double acc = 0.0;
    for (uint8_t p : gray.pixels) {
        const double d = static_cast<double>(p) - mean;
        acc += d * d;
    }
    return acc / static_cast<double>(n);
}

double population_variance_f64(const cv::Mat &mat) {
    const int n = mat.rows * mat.cols;
    if (n <= 0) return 0.0;
    double sum = 0.0;
    for (int y = 0; y < mat.rows; ++y) {
        const double *row = mat.ptr<double>(y);
        for (int x = 0; x < mat.cols; ++x) sum += row[x];
    }
    const double mean = sum / static_cast<double>(n);
    double acc = 0.0;
    for (int y = 0; y < mat.rows; ++y) {
        const double *row = mat.ptr<double>(y);
        for (int x = 0; x < mat.cols; ++x) {
            const double d = row[x] - mean;
            acc += d * d;
        }
    }
    return acc / static_cast<double>(n);
}

// np.median: media dos dois do meio quando N e par.
double median_u8(const GrayImage &gray) {
    std::vector<uint8_t> copy = gray.pixels;
    const size_t n = copy.size();
    if (n == 0) return 0.0;
    const size_t mid = n / 2;
    std::nth_element(copy.begin(), copy.begin() + static_cast<std::ptrdiff_t>(mid), copy.end());
    if (n % 2 == 1) return copy[mid];
    const uint8_t high = copy[mid];
    const uint8_t low = *std::max_element(copy.begin(), copy.begin() + static_cast<std::ptrdiff_t>(mid));
    return 0.5 * (static_cast<double>(low) + static_cast<double>(high));
}

double interpolate_foreign(double sample_ref, const std::vector<std::pair<double, double>> &anchors,
                           double audio_start_foreign) {
    for (size_t i = 0; i + 1 < anchors.size(); ++i) {
        const double r0 = anchors[i].first, f0 = anchors[i].second;
        const double r1 = anchors[i + 1].first, f1 = anchors[i + 1].second;
        if (r0 <= sample_ref && sample_ref <= r1) {
            const double ratio = r1 > r0 ? (sample_ref - r0) / (r1 - r0) : 0.0;
            return f0 + ratio * (f1 - f0);
        }
    }
    if (anchors.size() >= 2) {
        const auto &a0 = anchors[anchors.size() - 2];
        const auto &a1 = anchors[anchors.size() - 1];
        const double ratio = a1.first > a0.first ? (sample_ref - a0.first) / (a1.first - a0.first) : 1.0;
        return a0.second + ratio * (a1.second - a0.second);
    }
    return audio_start_foreign;
}

std::optional<double> safe_uniform_score(const GrayImage &foreign, const GrayImage &ref) {
    try {
        cv::Mat result;
        cv::matchTemplate(view(foreign), view(ref), result, cv::TM_CCOEFF_NORMED);
        double max_value = -1.0;
        cv::minMaxLoc(result, nullptr, &max_value);
        return max_value;
    } catch (const cv::Exception &) {
        return std::nullopt;
    }
}

}  // namespace

GrayImage center_crop_and_resize(const GrayImage &gray, double crop_center, int width, int height) {
    GrayImage out;
    if (gray.pixels.empty() || gray.width <= 0 || gray.height <= 0) return out;
    int crop_h = static_cast<int>(gray.height * crop_center);
    int crop_w = static_cast<int>(gray.width * crop_center);
    if (crop_h < 1 || crop_w < 1) return out;
    if (crop_h > gray.height) crop_h = gray.height;
    if (crop_w > gray.width) crop_w = gray.width;
    const int y0 = (gray.height - crop_h) / 2;
    const int x0 = (gray.width - crop_w) / 2;
    cv::Mat cropped = view(gray)(cv::Rect(x0, y0, crop_w, crop_h));
    if (cropped.empty()) return out;
    cv::Mat resized;
    cv::resize(cropped, resized, cv::Size(width, height), 0, 0, cv::INTER_AREA);
    out.width = resized.cols;
    out.height = resized.rows;
    out.pixels.assign(resized.data, resized.data + static_cast<size_t>(resized.cols) * resized.rows);
    return out;
}

bool check_frame_quality(const GrayImage &gray, double min_variance, double min_laplacian, double min_edge_pixels,
                         std::string *reason) {
    const auto reject = [&](const std::string &text) {
        if (reason) *reason = text;
        return false;
    };
    if (gray.pixels.empty() || gray.width <= 0 || gray.height <= 0) return reject("empty image");
    const double variance = population_variance_u8(gray);
    if (variance < min_variance) return reject("blank/solid frame");
    cv::Mat laplacian;
    cv::Laplacian(view(gray), laplacian, CV_64F);
    const double lap_var = population_variance_f64(laplacian);
    if (lap_var < min_laplacian) return reject("blurry frame");
    const double median = median_u8(gray);
    const double lo = std::max(0.0, median * 0.5);
    const double hi = std::min(255.0, median * 1.5);
    cv::Mat edges;
    cv::Canny(view(gray), edges, lo, hi);
    const int edge_pixels = cv::countNonZero(edges);
    if (static_cast<double>(edge_pixels) < min_edge_pixels) return reject("insufficient edges");
    return true;
}

UniformResult sample_uniform(const std::string &ref_path, const std::string &foreign_path,
                             const std::vector<std::pair<double, double>> &existing, const AudioBounds &audio,
                             const UniformOptions &options, const ProgressFn &progress) {
    UniformResult result;
    const double content = audio.ref_end - audio.ref_start;
    if (content <= 0.0 || options.interval <= 0.0) return result;

    std::vector<std::pair<double, double>> interp;
    interp.emplace_back(audio.ref_start, audio.foreign_start);
    auto scene = existing;
    std::stable_sort(scene.begin(), scene.end(),
                     [](const auto &a, const auto &b) { return a.first < b.first; });
    interp.insert(interp.end(), scene.begin(), scene.end());
    interp.emplace_back(audio.ref_end, audio.foreign_end);
    std::vector<std::pair<double, double>> dedup;
    std::set<double> seen;
    for (const auto &pair : interp) {
        if (seen.insert(pair.first).second) dedup.push_back(pair);
    }
    std::stable_sort(dedup.begin(), dedup.end(), [](const auto &a, const auto &b) { return a.first < b.first; });

    const int n_samples = std::max(1, static_cast<int>(content / options.interval));
    const double step = content / (n_samples + 1);
    std::vector<double> sample_times;
    sample_times.reserve(static_cast<size_t>(n_samples));
    for (int k = 0; k < n_samples; ++k) sample_times.push_back(audio.ref_start + step * (k + 1));

    result.stats.attempted = sample_times.size();
    double last_foreign = audio.foreign_start;
    const int n_candidates = std::max(1, options.candidates);
    GrabRequest ref_grab;
    ref_grab.path = ref_path;
    ref_grab.width = options.width;
    ref_grab.height = options.height;
    GrabRequest foreign_grab = ref_grab;
    foreign_grab.path = foreign_path;

    for (int i = 0; i < n_samples; ++i) {
        if (progress && !progress(static_cast<double>(i) / static_cast<double>(n_samples))) {
            result.error = "cancelled";
            return result;
        }
        const double sample_ref = sample_times[static_cast<size_t>(i)];
        char ref_name[64];
        std::snprintf(ref_name, sizeof(ref_name), "UNIFORM_SAMPLE_%04d_ref", i + 1);

        ref_grab.time = sample_ref;
        auto ref_frame = grab_frame(ref_grab);
        if (!ref_frame.error.empty() || ref_frame.gray.pixels.empty()) {
            ++result.stats.quality_rejected;
            continue;
        }
        std::string reason;
        if (!check_frame_quality(ref_frame.gray, options.min_variance, options.min_laplacian, options.min_edge_pixels,
                                 &reason)) {
            ++result.stats.quality_rejected;
            continue;
        }
        GrayImage ref_template = center_crop_and_resize(ref_frame.gray, options.crop_center, options.width, options.height);
        if (ref_template.pixels.empty()) {
            ++result.stats.quality_rejected;
            continue;
        }

        double interp_foreign = interpolate_foreign(sample_ref, dedup, audio.foreign_start);
        interp_foreign = std::max(audio.foreign_start, std::min(audio.foreign_end, interp_foreign));

        const double search_low = std::max(last_foreign + 0.001, interp_foreign - options.search_window_s);
        const double search_high = std::min(audio.foreign_end, interp_foreign + options.search_window_s);
        if (search_low >= search_high) {
            ++result.stats.no_match;
            continue;
        }

        const double candidate_step = (search_high - search_low) / (n_candidates + 1);
        double best_score = -1.0;
        std::optional<double> best_foreign;
        for (int c = 0; c < n_candidates; ++c) {
            const double cand = search_low + candidate_step * (c + 1);
            foreign_grab.time = cand;
            auto foreign_frame = grab_frame(foreign_grab);
            if (!foreign_frame.error.empty() || foreign_frame.gray.pixels.empty()) continue;
            if (population_variance_u8(foreign_frame.gray) < options.min_variance * 0.5) continue;
            GrayImage foreign_prep =
                center_crop_and_resize(foreign_frame.gray, options.crop_center, options.width, options.height);
            if (foreign_prep.pixels.empty()) continue;
            const auto score = safe_uniform_score(foreign_prep, ref_template);
            if (!score) continue;
            if (*score > best_score) {
                best_score = *score;
                best_foreign = cand;
            }
        }

        if (!best_foreign || best_score < options.match_threshold) {
            ++result.stats.no_match;
            continue;
        }
        if (*best_foreign <= last_foreign) {
            ++result.stats.no_match;
            continue;
        }

        last_foreign = *best_foreign;
        UniformPair pair;
        pair.ref_name = ref_name;
        char foreign_name[64];
        std::snprintf(foreign_name, sizeof(foreign_name), "UNIFORM_SAMPLE_%04d_foreign", i + 1);
        pair.foreign_name = foreign_name;
        pair.ref_time = sample_ref;
        pair.foreign_time = *best_foreign;
        pair.score = best_score;
        result.pairs.push_back(std::move(pair));
        ++result.stats.accepted;
    }
    if (progress) progress(1.0);
    return result;
}

}  // namespace audioswitch::visual

#include "visual.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <set>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

namespace audioswitch::visual {
namespace {

constexpr int kResizeWidth = 640;
constexpr int kResizeHeight = 360;
constexpr int kSize = 32;  // lado da imagem do pHash antes da DCT
constexpr int kLow = 8;    // lado do bloco de baixa frequencia (hash 8x8)

// ---------------------------------------------------------------------------
// Reamostragem LANCZOS do Pillow (ImagingResample, imagens de 8 bits).
// Reproduz precompute_coeffs + normalize_coeffs_8bpc + passes horizontal e vertical.
// ---------------------------------------------------------------------------

constexpr int kPrecisionBits = 32 - 8 - 2;

double sinc_filter(double x) {
    if (x == 0.0) return 1.0;
    x *= 3.14159265358979323846;
    return std::sin(x) / x;
}

double lanczos_filter(double x) {
    if (-3.0 <= x && x < 3.0) return sinc_filter(x) * sinc_filter(x / 3.0);
    return 0.0;
}

struct Coefficients {
    int ksize = 0;
    std::vector<int> bounds;      // pares (xmin, xcount)
    std::vector<int32_t> kernel;  // ksize por saida
};

Coefficients precompute_coeffs(int in_size, int out_size) {
    const double scale = static_cast<double>(in_size) / out_size;
    const double filterscale = std::max(scale, 1.0);
    const double support = 3.0 * filterscale;
    Coefficients c;
    c.ksize = static_cast<int>(std::ceil(support)) * 2 + 1;
    c.bounds.assign(static_cast<size_t>(out_size) * 2, 0);
    c.kernel.assign(static_cast<size_t>(out_size) * c.ksize, 0);
    std::vector<double> weights(static_cast<size_t>(c.ksize));
    const double ss = 1.0 / filterscale;
    for (int xx = 0; xx < out_size; ++xx) {
        const double center = (xx + 0.5) * scale;
        int xmin = static_cast<int>(center - support + 0.5);
        if (xmin < 0) xmin = 0;
        int xmax = static_cast<int>(center + support + 0.5);
        if (xmax > in_size) xmax = in_size;
        xmax -= xmin;
        double ww = 0.0;
        std::fill(weights.begin(), weights.end(), 0.0);
        for (int x = 0; x < xmax; ++x) {
            const double w = lanczos_filter((x + xmin - center + 0.5) * ss);
            weights[static_cast<size_t>(x)] = w;
            ww += w;
        }
        for (int x = 0; x < xmax; ++x) {
            if (ww != 0.0) weights[static_cast<size_t>(x)] /= ww;
        }
        c.bounds[static_cast<size_t>(xx) * 2] = xmin;
        c.bounds[static_cast<size_t>(xx) * 2 + 1] = xmax;
        int32_t *out = &c.kernel[static_cast<size_t>(xx) * c.ksize];
        for (int x = 0; x < c.ksize; ++x) {
            const double k = weights[static_cast<size_t>(x)];
            out[x] = static_cast<int32_t>(k < 0 ? -0.5 + k * (1 << kPrecisionBits) : 0.5 + k * (1 << kPrecisionBits));
        }
    }
    return c;
}

uint8_t clip8(int64_t value) {
    const int64_t shifted = value >> kPrecisionBits;
    return static_cast<uint8_t>(shifted < 0 ? 0 : (shifted > 255 ? 255 : shifted));
}

std::vector<uint8_t> pillow_resize_l(const std::vector<uint8_t> &src, int width, int height, int out_w, int out_h) {
    const Coefficients horizontal = precompute_coeffs(width, out_w);
    const Coefficients vertical = precompute_coeffs(height, out_h);
    std::vector<uint8_t> temp(static_cast<size_t>(out_w) * height);
    for (int y = 0; y < height; ++y) {
        const uint8_t *row = &src[static_cast<size_t>(y) * width];
        for (int x = 0; x < out_w; ++x) {
            const int xmin = horizontal.bounds[static_cast<size_t>(x) * 2];
            const int count = horizontal.bounds[static_cast<size_t>(x) * 2 + 1];
            const int32_t *k = &horizontal.kernel[static_cast<size_t>(x) * horizontal.ksize];
            int64_t sum = int64_t{1} << (kPrecisionBits - 1);
            for (int i = 0; i < count; ++i) sum += static_cast<int64_t>(row[xmin + i]) * k[i];
            temp[static_cast<size_t>(y) * out_w + x] = clip8(sum);
        }
    }
    std::vector<uint8_t> out(static_cast<size_t>(out_w) * out_h);
    for (int y = 0; y < out_h; ++y) {
        const int ymin = vertical.bounds[static_cast<size_t>(y) * 2];
        const int count = vertical.bounds[static_cast<size_t>(y) * 2 + 1];
        const int32_t *k = &vertical.kernel[static_cast<size_t>(y) * vertical.ksize];
        for (int x = 0; x < out_w; ++x) {
            int64_t sum = int64_t{1} << (kPrecisionBits - 1);
            for (int i = 0; i < count; ++i) sum += static_cast<int64_t>(temp[static_cast<size_t>(ymin + i) * out_w + x]) * k[i];
            out[static_cast<size_t>(y) * out_w + x] = clip8(sum);
        }
    }
    return out;
}

// ---------------------------------------------------------------------------
// Busca ancora-e-segue
// ---------------------------------------------------------------------------

struct InitialMatch {
    int ref_index;      // posicao em `ref`
    int foreign_index;  // posicao em `foreign`
    double score;
};

cv::Mat view(const GrayImage &image) {
    return cv::Mat(image.height, image.width, CV_8UC1, const_cast<uint8_t *>(image.pixels.data()));
}

// Pontuacao que o legado ignora quando o OpenCV lanca excecao.
std::optional<double> safe_score(const GrayImage &foreign, const GrayImage &ref) {
    try {
        return match_score(foreign, ref);
    } catch (const cv::Exception &) {
        return std::nullopt;
    }
}

std::vector<InitialMatch> anchor_and_follow(const std::vector<SceneFrame> &ref, const std::vector<SceneFrame> &foreign,
                                            const MatchOptions &options, size_t &skipped) {
    const double inf = std::numeric_limits<double>::infinity();
    const double initial_window = options.ref_duration > 0 ? options.ref_duration * options.window_percent : inf;

    std::vector<size_t> order(ref.size());
    std::iota(order.begin(), order.end(), size_t{0});
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return ref[a].time < ref[b].time; });

    std::vector<InitialMatch> matches;
    bool has_anchor = false;
    double anchor_ref = 0.0;
    double anchor_foreign = 0.0;

    size_t processed = 0;
    for (const size_t ref_index : order) {
        if (options.progress && !options.progress(static_cast<double>(processed++) / order.size())) return {};
        const SceneFrame &frame = ref[ref_index];
        if (frame.match.pixels.empty()) {
            ++skipped;
            continue;
        }
        double min_t;
        double max_t;
        double estimated;
        if (!has_anchor) {
            min_t = frame.time - initial_window;
            max_t = frame.time + initial_window;
            estimated = frame.time;
        } else {
            const double estimate = anchor_foreign + (frame.time - anchor_ref);
            min_t = estimate;
            max_t = estimate + options.follow_window_s;
            estimated = estimate;
        }
        std::vector<size_t> candidates;
        for (size_t i = 0; i < foreign.size(); ++i) {
            if (foreign[i].time >= min_t && foreign[i].time <= max_t) candidates.push_back(i);
        }
        if (candidates.empty()) continue;
        std::stable_sort(candidates.begin(), candidates.end(), [&](size_t a, size_t b) {
            return std::fabs(foreign[a].time - estimated) < std::fabs(foreign[b].time - estimated);
        });

        double best_score = -1.0;
        std::optional<size_t> best;
        for (const size_t candidate : candidates) {
            const SceneFrame &other = foreign[candidate];
            if (other.match.pixels.empty()) continue;
            const auto score = safe_score(other.match, frame.match);
            if (!score) continue;
            if (*score > best_score) {
                best_score = *score;
                best = candidate;
                if (best_score >= options.match_threshold) break;
            }
        }
        if (best && best_score >= options.match_threshold) {
            matches.push_back({static_cast<int>(ref_index), static_cast<int>(*best), best_score});
            if (!has_anchor) {
                has_anchor = true;
                anchor_ref = frame.time;
                anchor_foreign = foreign[*best].time;
            }
        }
    }
    return matches;
}

std::vector<InitialMatch> precise_matching(const std::vector<SceneFrame> &ref, const std::vector<SceneFrame> &foreign,
                                           const MatchOptions &options, size_t &skipped) {
    const double inf = std::numeric_limits<double>::infinity();
    const double window = options.ref_duration > 0 ? options.ref_duration * options.window_percent : inf;
    std::vector<InitialMatch> matches;
    for (size_t r = 0; r < ref.size(); ++r) {
        if (options.progress && !options.progress(static_cast<double>(r) / ref.size())) return {};
        const SceneFrame &frame = ref[r];
        if (frame.match.pixels.empty()) {
            ++skipped;
            continue;
        }
        double best_score = -1.0;
        std::optional<size_t> best;
        for (size_t f = 0; f < foreign.size(); ++f) {
            if (!(foreign[f].time >= frame.time - window && foreign[f].time <= frame.time + window)) continue;
            if (foreign[f].match.pixels.empty()) continue;
            const auto score = safe_score(foreign[f].match, frame.match);
            if (!score) continue;
            if (*score > best_score) {
                best_score = *score;
                best = f;
            }
        }
        if (best && best_score >= options.match_threshold) {
            matches.push_back({static_cast<int>(r), static_cast<int>(*best), best_score});
        }
    }
    return matches;
}

// ---------------------------------------------------------------------------
// filter_similar_ref_images: dicionario {pHash -> (quadro, tamanho)} com a semantica do Python
// (ordem de insercao, chave repetida sobrescreve no lugar, remocao + reinsercao vai ao fim).
// ---------------------------------------------------------------------------

struct HashEntry {
    uint64_t hash;
    int ref_index;
    uint64_t size;
};

struct OrderedHashDict {
    std::vector<HashEntry> entries;

    auto find(uint64_t hash) {
        return std::find_if(entries.begin(), entries.end(), [&](const HashEntry &e) { return e.hash == hash; });
    }
    void set(const HashEntry &entry) {
        const auto found = find(entry.hash);
        if (found != entries.end()) {
            *found = entry;
        } else {
            entries.push_back(entry);
        }
    }
    void erase(uint64_t hash) {
        const auto found = find(hash);
        if (found != entries.end()) entries.erase(found);
    }
};

std::vector<InitialMatch> filter_similar(const std::vector<InitialMatch> &initial, const std::vector<SceneFrame> &ref,
                                         int threshold) {
    if (threshold < 0 || initial.empty()) return initial;

    std::vector<size_t> sorted(initial.size());
    std::iota(sorted.begin(), sorted.end(), size_t{0});
    std::stable_sort(sorted.begin(), sorted.end(), [&](size_t a, size_t b) {
        return ref[static_cast<size_t>(initial[a].ref_index)].number < ref[static_cast<size_t>(initial[b].ref_index)].number;
    });

    OrderedHashDict hashes;
    std::set<int> removed;  // por indice em `ref`

    for (const size_t position : sorted) {
        const int ref_index = initial[position].ref_index;
        if (removed.count(ref_index)) continue;
        const SceneFrame &frame = ref[static_cast<size_t>(ref_index)];
        if (!frame.has_detail) continue;  // legado: falha ao processar -> segue sem remover

        const uint64_t hash = frame.hash;
        const uint64_t size = frame.png_size;
        bool found_similar = false;
        std::vector<HashEntry> to_update;
        std::vector<uint64_t> to_delete;

        const auto snapshot = hashes.entries;
        for (const auto &existing : snapshot) {
            if (removed.count(existing.ref_index)) {
                to_delete.push_back(existing.hash);
                continue;
            }
            if (hamming(hash, existing.hash) < threshold) {
                found_similar = true;
                if (size >= existing.size) {
                    removed.insert(existing.ref_index);
                    to_update.push_back({hash, ref_index, size});
                    to_delete.push_back(existing.hash);
                } else {
                    removed.insert(ref_index);
                }
                break;
            }
        }
        for (const uint64_t h : to_delete) hashes.erase(h);
        for (const auto &entry : to_update) hashes.set(entry);
        if (!found_similar && !removed.count(ref_index)) hashes.set({hash, ref_index, size});
    }

    std::vector<InitialMatch> kept;
    for (const auto &match : initial) {
        if (!removed.count(match.ref_index)) kept.push_back(match);
    }
    return kept;
}

}  // namespace

// ---------------------------------------------------------------------------
// API publica dos blocos
// ---------------------------------------------------------------------------

GrayImage resize_for_match(const GrayImage &gray, bool keep_aspect) {
    int out_w = kResizeWidth;
    if (keep_aspect) {
        const double scaled = static_cast<double>(gray.width) * kResizeHeight / gray.height;
        out_w = std::max(1, static_cast<int>(std::nearbyint(scaled)));  // round() do Python: metade para par
    }
    cv::Mat resized;
    cv::resize(view(gray), resized, cv::Size(out_w, kResizeHeight), 0, 0, cv::INTER_AREA);
    GrayImage out;
    out.width = resized.cols;
    out.height = resized.rows;
    out.pixels.assign(resized.data, resized.data + static_cast<size_t>(resized.cols) * resized.rows);
    return out;
}

double match_score(const GrayImage &foreign, const GrayImage &ref) {
    cv::Mat result;
    if (ref.width > foreign.width) {
        cv::matchTemplate(view(ref), view(foreign), result, cv::TM_CCOEFF_NORMED);
    } else {
        cv::matchTemplate(view(foreign), view(ref), result, cv::TM_CCOEFF_NORMED);
    }
    double max_value = 0.0;
    cv::minMaxLoc(result, nullptr, &max_value);
    return max_value;
}

int hamming(uint64_t a, uint64_t b) {
    uint64_t x = a ^ b;
    int count = 0;
    while (x) {
        x &= x - 1;
        ++count;
    }
    return count;
}

uint8_t gray_png_rgb8(uint8_t r, uint8_t g, uint8_t b) {
    // png_set_rgb_to_gray(0.299, 0.587) do libpng no cv2.imread: pesos de 15 bits truncados, sem arredondar.
    constexpr int wr = 9797;
    constexpr int wg = 19234;
    constexpr int wb = 32768 - wr - wg;
    return static_cast<uint8_t>((r * wr + g * wg + b * wb) >> 15);
}

uint64_t phash_rgb8(const uint8_t *rgb, int width, int height, ptrdiff_t stride) {
    // Image.convert("L"): (R*19595 + G*38470 + B*7471 + 0x8000) >> 16
    std::vector<uint8_t> luma(static_cast<size_t>(width) * height);
    for (int y = 0; y < height; ++y) {
        const uint8_t *row = rgb + y * stride;
        uint8_t *out = &luma[static_cast<size_t>(y) * width];
        for (int x = 0; x < width; ++x) {
            const uint32_t value = row[x * 3] * 19595u + row[x * 3 + 1] * 38470u + row[x * 3 + 2] * 7471u + 0x8000u;
            out[x] = static_cast<uint8_t>(value >> 16);
        }
    }
    const auto small = pillow_resize_l(luma, width, height, kSize, kSize);

    // scipy.fft.dct tipo 2 (sem normalizacao) nos eixos 0 e 1; so as 8x8 de menor frequencia importam.
    static const std::vector<double> basis = [] {
        std::vector<double> c(static_cast<size_t>(kLow) * kSize);
        for (int k = 0; k < kLow; ++k)
            for (int n = 0; n < kSize; ++n)
                c[static_cast<size_t>(k) * kSize + n] = 2.0 * std::cos(3.14159265358979323846 * k * (2 * n + 1) / (2.0 * kSize));
        return c;
    }();
    std::vector<double> rows(static_cast<size_t>(kLow) * kSize, 0.0);  // DCT no eixo 0 (colunas)
    for (int k = 0; k < kLow; ++k)
        for (int x = 0; x < kSize; ++x) {
            double sum = 0.0;
            for (int n = 0; n < kSize; ++n) sum += basis[static_cast<size_t>(k) * kSize + n] * small[static_cast<size_t>(n) * kSize + x];
            rows[static_cast<size_t>(k) * kSize + x] = sum;
        }
    double low[kLow * kLow];
    for (int k = 0; k < kLow; ++k)
        for (int l = 0; l < kLow; ++l) {
            double sum = 0.0;
            for (int n = 0; n < kSize; ++n) sum += basis[static_cast<size_t>(l) * kSize + n] * rows[static_cast<size_t>(k) * kSize + n];
            low[k * kLow + l] = sum;
        }
    double sorted[kLow * kLow];
    std::copy(low, low + kLow * kLow, sorted);
    std::sort(sorted, sorted + kLow * kLow);
    const double median = (sorted[31] + sorted[32]) / 2.0;  // numpy.median de 64 valores
    uint64_t hash = 0;
    for (int i = 0; i < kLow * kLow; ++i) {
        if (low[i] > median) hash |= uint64_t{1} << i;
    }
    return hash;
}

MatchResult find_anchors(const std::vector<SceneFrame> &ref, const std::vector<SceneFrame> &foreign,
                         const MatchOptions &options) {
    MatchResult result;
    result.stats.ref_frames = ref.size();
    result.stats.foreign_frames = foreign.size();

    const auto initial = options.precise ? precise_matching(ref, foreign, options, result.stats.skipped)
                                         : anchor_and_follow(ref, foreign, options, result.stats.skipped);
    if (options.progress && !options.progress(1.0)) {
        result.error = "cancelled";
        return result;
    }
    result.stats.initial_pairs = initial.size();
    if (initial.empty()) {
        result.error = "No initial matches found between reference and foreign frames. Cannot proceed.";
        return result;
    }
    if (!options.precise) {
        const auto &first = initial.front();
        result.stats.first_anchor_offset = foreign[static_cast<size_t>(first.foreign_index)].time - ref[static_cast<size_t>(first.ref_index)].time;
    }

    const auto similar = filter_similar(initial, ref, options.similarity_threshold);
    result.stats.after_similarity = similar.size();
    if (similar.empty()) {
        result.error = "No matches remaining after similarity filtering.";
        return result;
    }

    // filter_temporal_inconsistency: ordena por numero do quadro de referencia e exige numero estrangeiro nao decrescente.
    std::vector<InitialMatch> ordered = similar;
    std::stable_sort(ordered.begin(), ordered.end(), [&](const InitialMatch &a, const InitialMatch &b) {
        return ref[static_cast<size_t>(a.ref_index)].number < ref[static_cast<size_t>(b.ref_index)].number;
    });
    int last_foreign = -1;
    for (const auto &match : ordered) {
        const SceneFrame &r = ref[static_cast<size_t>(match.ref_index)];
        const SceneFrame &f = foreign[static_cast<size_t>(match.foreign_index)];
        if (f.number >= last_foreign) {
            result.pairs.push_back({r.number, f.number, r.time, f.time, match.score});
            last_foreign = f.number;
        }
    }
    result.stats.after_temporal = result.pairs.size();
    if (result.pairs.empty()) result.error = "No matches remaining after temporal filtering.";
    return result;
}

}  // namespace audioswitch::visual

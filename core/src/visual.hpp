#pragma once

// Matching visual da fase 2: porta fiel das etapas de imagem do AVSync.py v18.1
// (extract_frames_ffmpeg, run_image_pairing_stage, run_precise_image_pairing_stage,
// filter_similar_ref_images, filter_temporal_inconsistency, extract_single_frame,
// run_uniform_sampling_stage).
//
// A parte pura (pHash, filtros, busca ancora-e-segue) nao depende de FFmpeg e e testada
// isoladamente; a extracao de cenas (scene.cpp) usa libavfilter com o mesmo grafo do legado.

#include <atomic>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace audioswitch::visual {

struct GrayImage {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> pixels;  // linhas contiguas, 1 byte por pixel
};

// Quadro de cena. `number` e o indice do arquivo frame_%06d.png do legado (base 1).
struct SceneFrame {
    int number = 0;
    double time = 0.0;
    GrayImage match;           // cinza redimensionado para o matchTemplate
    uint64_t hash = 0;         // pHash (bit i = elemento i do hash 8x8 achatado)
    uint64_t png_size = 0;     // tamanho do PNG que o legado gravaria em disco
    bool has_detail = false;   // hash e png_size foram calculados
};

struct MatchOptions {
    double match_threshold = 0.7;
    int similarity_threshold = 4;  // negativo desliga o filtro de similaridade
    bool precise = false;
    bool keep_aspect = false;
    double ref_duration = 0.0;     // <= 0: janela infinita (como o legado sem duracao)
    double window_percent = 0.06;
    double follow_window_s = 10.0;
    std::function<bool(double)> progress;
};

struct Pair {
    int ref_number = 0;
    int foreign_number = 0;
    double ref_time = 0.0;
    double foreign_time = 0.0;
    double score = 0.0;
};

struct MatchStats {
    size_t ref_frames = 0;
    size_t foreign_frames = 0;
    size_t skipped = 0;
    size_t initial_pairs = 0;
    size_t after_similarity = 0;
    size_t after_temporal = 0;
    std::optional<double> first_anchor_offset;
};

struct MatchResult {
    std::vector<Pair> pairs;  // ordenados como o legado (numero de quadro de referencia)
    MatchStats stats;
    std::string error;        // vazio quando ha ancoras
};

// --- Blocos reutilizaveis (testados contra o oraculo) ---

// Redimensiona como `resize_for_match` do legado (INTER_AREA).
GrayImage resize_for_match(const GrayImage &gray, bool keep_aspect);

// Pontuacao de pico TM_CCOEFF_NORMED; o quadro mais estreito e o template.
double match_score(const GrayImage &foreign, const GrayImage &ref);

// imagehash.phash do quadro RGB de 8 bits (convert("L") e resize LANCZOS de Pillow).
uint64_t phash_rgb8(const uint8_t *rgb, int width, int height, ptrdiff_t stride);

int hamming(uint64_t a, uint64_t b);

// Gray identico ao de cv2.imread(IMREAD_GRAYSCALE) sobre PNG RGB de 8 bits.
uint8_t gray_png_rgb8(uint8_t r, uint8_t g, uint8_t b);

MatchResult find_anchors(const std::vector<SceneFrame> &ref, const std::vector<SceneFrame> &foreign,
                         const MatchOptions &options);

// --- Extracao (FFmpeg) ---

struct SceneRequest {
    std::string path;
    double threshold = 0.25;
    bool keep_aspect = false;
    bool with_detail = false;  // calcula pHash e tamanho do PNG (quadros de referencia)
    std::string dump_dir;      // diagnostico: grava o cinza integral (.full) e o redimensionado (.match) de cada quadro
    std::string hwaccel = "auto";
    std::string gpu_adapter;
    bool require_gpu = false;
    int cpu_threads = 0;       // 0 = automatico do FFmpeg; limitado quando a GPU tambem filtra cenas
    double start_time = 0;     // segundos; 0 = do inicio
    double end_time = 0;       // segundos; 0 = ate o EOF
    std::atomic<double> *end_limit = nullptr;  // limite ao vivo (o produtor para ao atingir)
};

struct SceneResult {
    std::vector<SceneFrame> frames;
    double duration = 0.0;     // duracao do contêiner (0 se desconhecida)
    std::string error;
    std::string hw_backend = "cpu";
    std::string hw_adapter;
    std::string hw_reason;
};

using ProgressFn = std::function<bool(double fraction)>;  // false cancela

SceneResult extract_scene_frames(const SceneRequest &request, const ProgressFn &progress = {});

// --- Amostragem uniforme (extract_single_frame + run_uniform_sampling_stage) ---

struct GrabRequest {
    std::string path;
    double time = 0.0;  // -ss do CLI, impresso com %.6f
    int width = 854;
    int height = 480;
    std::string hwaccel = "auto";
    std::string gpu_adapter;
    bool require_gpu = false;
    double seek_interval = 0;
};

struct GrabResult {
    GrayImage gray;  // cinza 8 bits apos scale+pad, como cv2.imread(GRAYSCALE) do PNG
    std::string error;
};

GrabResult grab_frame(const GrabRequest &request);

struct AudioBounds {
    double ref_start = 0.0;
    double ref_end = 0.0;
    double foreign_start = 0.0;
    double foreign_end = 0.0;
};

struct UniformOptions {
    double interval = 0.0;
    double match_threshold = 0.7;
    double crop_center = 0.70;
    double min_variance = 150.0;
    double min_laplacian = 40.0;
    double min_edge_pixels = 300.0;
    int candidates = 5;
    double search_window_s = 45.0;
    int width = 854;
    int height = 480;
};

struct UniformPair {
    std::string ref_name;
    std::string foreign_name;
    double ref_time = 0.0;
    double foreign_time = 0.0;
    double score = 0.0;
};

struct UniformStats {
    size_t attempted = 0;
    size_t quality_rejected = 0;
    size_t no_match = 0;
    size_t accepted = 0;
};

struct UniformResult {
    std::vector<UniformPair> pairs;
    UniformStats stats;
    std::string error;
};

// Recorte central + INTER_AREA, como center_crop_and_resize do legado.
GrayImage center_crop_and_resize(const GrayImage &gray, double crop_center, int width, int height);

// Gate de qualidade do legado (variancia, Laplaciano CV_64F, Canny com limiar da mediana).
bool check_frame_quality(const GrayImage &gray, double min_variance, double min_laplacian, double min_edge_pixels,
                         std::string *reason = nullptr);

// existing: pares (ref_time, foreign_time) das ancoras de cena, so para interpolar.
UniformResult sample_uniform(const std::string &ref_path, const std::string &foreign_path,
                             const std::vector<std::pair<double, double>> &existing, const AudioBounds &audio,
                             const UniformOptions &options, const ProgressFn &progress = {});

}  // namespace audioswitch::visual

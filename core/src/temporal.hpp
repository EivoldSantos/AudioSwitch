#pragma once

// Logica temporal pura: pontos forcados, filtros de ancoras e segmentos.
// Porta AVSync.py v18.1: parse_force_sync_points, inject_forced_sync_points,
// o filtro de ancoras e o CSV de segmentos de run_progressive_sync_iterative.
// Nao depende de FFmpeg nem de OpenCV; todas as entradas e saidas sao valores.

#include <optional>
#include <string>
#include <vector>

namespace audioswitch::temporal {

enum class Origin { Visual, Manual, Boundary };

const char *origin_name(Origin origin);

struct Anchor {
    double ref = 0.0;
    double foreign = 0.0;
    Origin origin = Origin::Visual;
    std::string ref_frame;      // evidencia de frame, quando existir
    std::string foreign_frame;
    std::optional<double> score;  // score bruto do algoritmo, quando existir
};

struct Rejected {
    Anchor anchor;
    std::string reason;  // codigo estavel
    std::string detail;  // texto para diagnostico
};

struct Segment {
    int index = 0;  // base 1
    double ref_start = 0, ref_end = 0, foreign_start = 0, foreign_end = 0;
    double ref_duration = 0, foreign_duration = 0;
    std::optional<double> diff_percent;  // vazio quando o legado escreve "N/A"
    double speed_factor = 1.0;
};

struct AudioBounds {
    double ref_start = 0, ref_end = 0, foreign_start = 0, foreign_end = 0;
};

// legacy: reproduz o AVSync.py, inclusive suas falhas conhecidas.
// project: pontos manuais validos tem prioridade e conflitos viram rejeicoes com motivo.
enum class Policy { Legacy, Project };

struct SegmentRequest {
    Policy policy = Policy::Project;
    AudioBounds audio;
    double min_segment_duration = 5.0;
    double max_duration_diff_percent = 6.0;
    std::vector<Anchor> anchors;
};

struct Stats {
    int started_with = 0;
    int visual_added = 0;
    int manual_added = 0;
    int skipped_outside = 0;
    int skipped_short_ref = 0;
    int skipped_percent_diff = 0;
    int skipped_conflict = 0;
    int skipped_offset_outlier = 0;
};

struct Conflict {
    std::string code;     // out_of_media, zero_interval, non_monotonic, not_finite
    std::string message;
    std::vector<int> indices;  // posicoes na lista de entrada
};

struct SegmentResult {
    bool ok = false;
    std::string error_code;
    std::string error_message;
    std::vector<Conflict> conflicts;
    std::vector<Anchor> anchors;  // ancoras finais, inclusive os limites de audio
    std::vector<Rejected> rejected;
    std::vector<Segment> segments;
    std::vector<std::string> warnings;
    Stats stats;
};

struct ForcePointsResult {
    std::vector<std::pair<double, double>> points;
    std::vector<std::string> warnings;
};

// "HH:MM:SS:MS" -> segundos. Vazio com aviso quando o formato e invalido.
std::optional<double> parse_timestamp(const std::string &text, std::vector<std::string> &warnings);
// "ref>foreign,ref>foreign". Entradas invalidas sao ignoradas com aviso, como no legado.
ForcePointsResult parse_force_points(const std::string &text);
// Replica format_time: trunca para milissegundos e usa zero para negativos.
std::string format_time(double seconds);

SegmentResult compute_segments(const SegmentRequest &request);

// Validacao para o editor: ordem temporal, intervalos nulos e limites da midia.
// ref_duration e foreign_duration vazios significam duracao desconhecida.
std::vector<Conflict> validate_anchors(const std::vector<Anchor> &anchors,
                                       std::optional<double> ref_duration,
                                       std::optional<double> foreign_duration);

}  // namespace audioswitch::temporal

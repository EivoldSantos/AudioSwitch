// Testes da logica temporal. Sem framework: cada CHECK imprime a falha e conta.
// A paridade contra o AVSync.py esta em tests/characterization/temporal_parity.py.

#include <cmath>
#include <cstdio>
#include <string>

#include "audioswitch.h"
#include "json_util.hpp"
#include "temporal.hpp"

namespace t = audioswitch::temporal;
using audioswitch::json;

static int failures = 0;

#define CHECK(condition)                                                              \
    do {                                                                              \
        if (!(condition)) {                                                           \
            std::printf("FALHOU %s:%d: %s\n", __FILE__, __LINE__, #condition);        \
            ++failures;                                                               \
        }                                                                             \
    } while (0)

static bool near(double a, double b, double tolerance = 1e-9) {
    return std::fabs(a - b) <= tolerance;
}

static t::Anchor visual(double ref, double foreign) {
    t::Anchor a;
    a.ref = ref;
    a.foreign = foreign;
    return a;
}

static t::Anchor manual(double ref, double foreign) {
    auto a = visual(ref, foreign);
    a.origin = t::Origin::Manual;
    return a;
}

static t::SegmentRequest base_request(t::Policy policy) {
    t::SegmentRequest request;
    request.policy = policy;
    request.audio = {1.0, 47.0, 2.0, 42.0};
    request.min_segment_duration = 5.0;
    return request;
}

static void test_format_time() {
    CHECK(t::format_time(0.0) == "00:00:00:000");
    CHECK(t::format_time(3661.5) == "01:01:01:500");
    CHECK(t::format_time(-1.0) == "00:00:00:000");
    // Trunca em vez de arredondar, como o legado (conferido contra o Python).
    CHECK(t::format_time(12.3459) == "00:00:12:345");
    CHECK(t::format_time(46.999) == "00:00:46:999");
    CHECK(t::format_time(35.479167) == "00:00:35:479");
}

static void test_force_points() {
    auto ok = t::parse_force_points("00:00:10:500>00:00:10:800, 00:02:00:300>00:02:01:000");
    CHECK(ok.points.size() == 2 && ok.warnings.empty());
    CHECK(near(ok.points[0].first, 10.5) && near(ok.points[0].second, 10.8));
    CHECK(near(ok.points[1].first, 120.3) && near(ok.points[1].second, 121.0));

    CHECK(t::parse_force_points("").points.empty());
    CHECK(t::parse_force_points("   ").warnings.empty());

    auto mixed = t::parse_force_points("abc,00:00:01:000>00:00:02:000,00:00:01:000>00:00:02:000>00:00:03:000");
    CHECK(mixed.points.size() == 1);
    CHECK(mixed.warnings.size() == 2);
    CHECK(mixed.warnings[0] == "Invalid sync point format 'abc' (expected 'HH:MM:SS:MS>HH:MM:SS:MS'). Skipping.");

    auto range = t::parse_force_points("00:60:00:000>00:00:00:000");
    CHECK(range.points.empty());
    CHECK(range.warnings[0] == "Invalid timestamp values in '00:60:00:000' (MM<60, SS<60, MS<1000)");
    CHECK(range.warnings.back() == "Skipping sync point '00:60:00:000>00:00:00:000' due to timestamp parsing errors.");

    auto negative = t::parse_force_points("-1:00:00:000>00:00:00:000");
    CHECK(negative.points.empty());
    CHECK(negative.warnings[0] == "Timestamp values must be non-negative in '-1:00:00:000'");
}

static void test_legacy_offset() {
    auto request = base_request(t::Policy::Legacy);
    for (double ref : {6.0, 12.0, 18.0, 24.0, 30.0, 36.0}) request.anchors.push_back(visual(ref, ref + 2.0));
    request.audio = {1.0, 47.0, 3.0, 49.0};
    auto result = t::compute_segments(request);
    CHECK(result.ok);
    CHECK(result.segments.size() == 7);
    for (const auto &s : result.segments) CHECK(near(s.speed_factor, 1.0));
}

static void test_min_segment_filter() {
    auto request = base_request(t::Policy::Legacy);
    request.audio = {1.0, 47.0, 3.0, 49.0};
    request.min_segment_duration = 15.0;
    for (double ref : {6.0, 12.0, 18.0, 24.0, 30.0, 36.0}) request.anchors.push_back(visual(ref, ref + 2.0));
    auto result = t::compute_segments(request);
    CHECK(result.ok);
    // Ancoras aceitas: 1, 18 (17 s), 36 (18 s). O fim (47) entra pela regra do ponto final.
    // Descartadas por duracao: 6, 12, 24 e 30; o fim nao conta como descarte.
    CHECK(result.segments.size() == 3);
    CHECK(result.stats.skipped_short_ref == 4);
    for (const auto &r : result.rejected) CHECK(r.reason == "min_segment_duration");
}

static void test_max_diff_filter() {
    auto request = base_request(t::Policy::Legacy);
    request.audio = {0.0, 60.0, 0.0, 60.0};
    request.anchors = {visual(10.0, 10.0), visual(20.0, 40.0), visual(30.0, 40.5)};
    request.min_segment_duration = 5.0;
    auto result = t::compute_segments(request);
    CHECK(result.ok);
    bool found = false;
    for (const auto &r : result.rejected) found |= r.reason == "max_duration_diff" && r.anchor.ref == 20.0;
    CHECK(found);
}

static void test_legacy_duplicate_forced_creates_zero_segment() {
    // Bug conhecido do legado: ponto forcado sobre ancora detectada gera segmento de 0 s.
    auto request = base_request(t::Policy::Legacy);
    request.audio = {1.0, 47.0, 3.0, 49.0};
    request.anchors = {visual(12.0, 14.0), manual(12.0, 14.0)};
    auto result = t::compute_segments(request);
    CHECK(result.ok);
    bool zero = false;
    for (const auto &s : result.segments) zero |= near(s.ref_duration, 0.0);
    CHECK(zero);
}

static void test_project_manual_precedence() {
    auto request = base_request(t::Policy::Project);
    request.audio = {1.0, 47.0, 3.0, 49.0};
    request.anchors = {visual(12.0, 14.0), manual(12.0, 14.0), visual(20.0, 22.0)};
    auto result = t::compute_segments(request);
    CHECK(result.ok);
    for (const auto &s : result.segments) CHECK(s.ref_duration > 0);
    CHECK(result.stats.skipped_conflict == 1);
    CHECK(result.rejected.size() == 1 && result.rejected[0].reason == "conflicts_with_manual");
}

static void test_project_rejects_conflicting_manual() {
    auto request = base_request(t::Policy::Project);
    request.anchors = {manual(10.0, 12.0), manual(10.0, 13.0)};
    auto result = t::compute_segments(request);
    CHECK(!result.ok && result.error_code == "invalid_anchors");
    CHECK(result.conflicts.size() == 1 && result.conflicts[0].code == "zero_interval");
    CHECK(result.conflicts[0].indices == std::vector<int>({0, 1}));
}

static void test_manual_edit_fixes_cut() {
    // Caso sync_cut do baseline: a unica ancora que sobra e 12->13, e o ultimo segmento vira
    // um bloco unico com fator ~0,83. Verdade de terreno: [18,24) da referencia nao existe
    // no estrangeiro; depois do corte, estrangeiro = ref - 5.
    auto request = base_request(t::Policy::Legacy);
    request.audio = {1.0, 46.999, 2.0, 41.999};
    request.anchors = {visual(12.0, 13.0)};
    auto before = t::compute_segments(request);
    CHECK(before.ok && before.segments.size() == 2);
    CHECK(near(before.segments[1].speed_factor, 29.0 / 35.0, 1e-4));

    request.policy = t::Policy::Project;
    request.anchors.push_back(manual(18.0, 19.0));
    request.anchors.push_back(manual(30.0, 25.0));
    auto after = t::compute_segments(request);
    CHECK(after.ok);
    int outside_cut = 0;
    for (const auto &s : after.segments) {
        const bool inside_cut = s.ref_start >= 18.0 && s.ref_end <= 30.0;
        if (!inside_cut) {
            CHECK(near(s.speed_factor, 1.0, 2e-3));
            ++outside_cut;
        }
    }
    CHECK(outside_cut >= 2);
}

static void test_offset_outlier_isolated() {
    auto request = base_request(t::Policy::Legacy);
    request.audio = {0.0, 120.0, 0.04, 120.04};
    request.min_segment_duration = 5.0;
    for (double ref : {10.0, 20.0, 30.0, 40.0, 50.0, 60.0, 70.0, 80.0, 90.0, 100.0}) {
        request.anchors.push_back(visual(ref, ref + 0.04));
    }
    request.anchors.push_back(visual(55.0, 55.8));  // falso match ~0.8 s
    auto result = t::compute_segments(request);
    CHECK(result.ok);
    CHECK(result.stats.skipped_offset_outlier >= 1);
    bool dropped = false;
    for (const auto &r : result.rejected) dropped |= r.reason == "offset_outlier" && near(r.anchor.ref, 55.0);
    CHECK(dropped);
    for (const auto &s : result.segments) CHECK(near(s.speed_factor, 1.0, 1e-3));
}

static void test_offset_outlier_keeps_real_cut() {
    // Recap de 30 s: a segunda metade muda de offset em bloco. MAD cresce e os dois modos ficam.
    auto request = base_request(t::Policy::Legacy);
    request.audio = {0.0, 120.0, 0.0, 150.0};
    request.min_segment_duration = 5.0;
    for (double ref : {10.0, 20.0, 30.0, 40.0, 50.0}) request.anchors.push_back(visual(ref, ref));
    for (double ref : {70.0, 80.0, 90.0, 100.0, 110.0}) request.anchors.push_back(visual(ref, ref + 30.0));
    auto result = t::compute_segments(request);
    CHECK(result.ok);
    CHECK(result.stats.skipped_offset_outlier == 0);
    bool saw_cut = false;
    for (const auto &s : result.segments) {
        if (s.ref_start < 70.0 && s.ref_end > 50.0) saw_cut = true;
    }
    CHECK(saw_cut || result.segments.size() >= 2);
}

static void test_validation() {
    std::vector<t::Anchor> anchors = {visual(10, 12), visual(20, 8), visual(30, 40), visual(46, 50), visual(50, -1)};
    auto conflicts = t::validate_anchors(anchors, 45.0, 60.0);
    bool non_monotonic = false, out = false;
    for (const auto &c : conflicts) {
        non_monotonic |= c.code == "non_monotonic" && c.indices == std::vector<int>({0, 1});
        out |= c.code == "out_of_media" && c.indices == std::vector<int>({3});
        out |= c.code == "out_of_media" && c.indices == std::vector<int>({4});
    }
    CHECK(non_monotonic);
    CHECK(out);
    CHECK(conflicts.size() == 3);  // opostos 0/1, fora da midia 3 e 4
    CHECK(t::validate_anchors({visual(1, 2), visual(3, 4)}, std::nullopt, std::nullopt).empty());
}

static json call(char *(*function)(const char *), const std::string &input) {
    char *raw = function(input.c_str());
    CHECK(raw != nullptr);
    if (!raw) return nullptr;
    auto parsed = json::parse(raw);
    as_string_free(raw);
    return parsed;
}

static void test_abi() {
    auto bad = call(as_compute_segments, "not json");
    CHECK(bad["ok"] == false && bad["error"]["code"] == "invalid_request");
    auto version = call(as_compute_segments, R"({"schemaVersion":2})");
    CHECK(version["error"]["code"] == "unsupported_version");
    auto missing = call(as_compute_segments, R"({"policy":"legacy"})");
    CHECK(missing["error"]["code"] == "invalid_request");

    auto good = call(as_compute_segments, R"({
        "schemaVersion":1,"policy":"legacy",
        "audio":{"refStart":1,"refEnd":47,"foreignStart":3,"foreignEnd":49},
        "anchors":[{"ref":12,"foreign":14}]})");
    CHECK(good["ok"] == true);
    CHECK(good["segments"].size() == 2);
    CHECK(good["csv"][0][0] == "Segment");
    CHECK(good["csv"][1][1] == "00:00:01:000");
    CHECK(good["csv"][1][8] == "1.00000");

    auto points = call(as_parse_force_points, "00:00:01:500>00:00:03:250");
    CHECK(points["ok"] == true && points["points"].size() == 1);
    CHECK(near(points["points"][0]["foreign"].get<double>(), 3.25));

    auto validation = call(as_validate_anchors, R"({"anchors":[{"ref":1,"foreign":2},{"ref":1,"foreign":3}]})");
    CHECK(validation["valid"] == false && validation["conflicts"][0]["code"] == "zero_interval");
    CHECK(as_compute_segments(nullptr) != nullptr);
}

int main() {
    test_format_time();
    test_force_points();
    test_legacy_offset();
    test_min_segment_filter();
    test_max_diff_filter();
    test_legacy_duplicate_forced_creates_zero_segment();
    test_project_manual_precedence();
    test_project_rejects_conflicting_manual();
    test_manual_edit_fixes_cut();
    test_offset_outlier_isolated();
    test_offset_outlier_keeps_real_cut();
    test_validation();
    test_abi();
    if (failures) {
        std::printf("%d verificacao(oes) falharam\n", failures);
        return 1;
    }
    std::printf("temporal: todas as verificacoes passaram\n");
    return 0;
}

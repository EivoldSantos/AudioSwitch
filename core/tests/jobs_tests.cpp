// Testes de JobConfig, pareamento SxxExx, cache JSON e recuperacao SQLite. Sem FFmpeg.
// A paridade de lote/CLI contra o AVSync_batch.py esta em tests/characterization/jobs_parity.py.

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "cache.hpp"
#include "config.hpp"
#include "io_utf8.hpp"
#include "job_state.hpp"
#include "log_json.hpp"
#include "pairing.hpp"
#include "store.hpp"

namespace fs = std::filesystem;
namespace pairing = audioswitch::pairing;
namespace store = audioswitch::store;
namespace cache = audioswitch::cache;
using audioswitch::job_config_from_json;
using audioswitch::job_config_to_json;
using audioswitch::json;

static int failures = 0;

#define CHECK(condition)                                                              \
    do {                                                                              \
        if (!(condition)) {                                                           \
            std::printf("FALHOU %s:%d: %s\n", __FILE__, __LINE__, #condition);        \
            ++failures;                                                               \
        }                                                                             \
    } while (0)

static std::string write_file(const fs::path &path, const std::string &contents) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    out << contents;
    return path.string();
}

static std::vector<std::string> ids_of(const pairing::ScanResult &scan) {
    std::vector<std::string> ids;
    for (const auto &item : scan.pairs) ids.push_back(item.id);
    return ids;
}

static void test_config_roundtrip() {
    json raw = {{"schemaVersion", 1},
                {"kind", "batch"},
                {"refDir", "r"},
                {"foreignDir", "f"},
                {"outputDir", "o"},
                {"refLang", "eng"},
                {"foreignLang", "por"},
                {"foreignTracks", "all"},
                {"diagnosticTracks", json::array({json({{"role", "ref"}, {"index", 1}})})},
                {"outputTracks", json::array({json({{"role", "foreign"}, {"index", 2}})})},
                {"trackMeta", json::array({json({{"role", "foreign"}, {"index", 2}, {"language", "por"}, {"title", "Dublagem"}})})},
                {"skipDiagnostic", true},
                {"hwaccel", "gpu"},
                {"requireGpu", true},
                {"sceneThreshold", 0.3},
                {"useCache", false},
                {"overwrite", true}};
    auto config = job_config_from_json(raw);
    CHECK(config.kind == "batch");
    CHECK(config.ref_dir == "r");
    CHECK(config.foreign_lang == "por");
    CHECK(config.foreign_tracks == "all");
    CHECK(config.diagnostic_tracks.size() == 1 && config.diagnostic_tracks[0].index == 1);
    CHECK(config.output_tracks.size() == 1 && config.output_tracks[0].role == "foreign");
    CHECK(config.track_meta.size() == 1 && config.track_meta[0].language == "por" && config.track_meta[0].has_language);
    CHECK(config.skip_diagnostic);
    CHECK(config.hwaccel == "gpu");
    CHECK(config.require_gpu);
    CHECK(config.scene_threshold == 0.3);
    CHECK(!config.use_cache);
    CHECK(config.overwrite);
    auto back = job_config_from_json(job_config_to_json(config));
    CHECK(back.ref_lang == "eng");
    CHECK(back.mux_codec == "aac");
    CHECK(back.output_tracks.size() == 1 && back.output_tracks[0].index == 2);
    CHECK(back.skip_diagnostic);
    CHECK(back.hwaccel == "gpu");
    CHECK(back.require_gpu);
}

static void test_pairing_goldens() {
    auto basic = pairing::scan_names({"Show.S01E01.mkv", "Show.S01E02.mkv"},
                                     {"dub_s01e01_x.mkv", "Dub.S01E02.1080p.mp4"});
    CHECK(basic.ok);
    CHECK(ids_of(basic) == std::vector<std::string>({"S01E01", "S01E02"}));
    CHECK(basic.pairs[0].ref == "Show.S01E01.mkv");
    CHECK(basic.pairs[0].foreign == "dub_s01e01_x.mkv");
    CHECK(basic.pairs[0].output == "Show.S01E01.mkv");

    auto formats = pairing::scan_names({"A.S1E1.mkv", "A.s01e02.mkv", "A.S01E03.S01E04.mkv"},
                                       {"B.S1E1.mkv", "B.S01E02.mkv", "B.S01E03.mkv", "B.S01E04.mkv"});
    CHECK(formats.ok);
    CHECK(ids_of(formats) == std::vector<std::string>({"S01E02", "S01E03"}));
    CHECK(formats.pairs[1].output == "A.S01E03.S01E04.mkv");
    CHECK(formats.ignored_ref == std::vector<std::string>({"A.S1E1.mkv"}));
    CHECK(formats.unmatched_foreign == std::vector<std::string>({"S01E04"}));

    auto unmatched = pairing::scan_names({"A.S01E01.mkv", "A.S01E02.mkv", "A.S01E03.mkv"},
                                         {"B.S01E02.mkv", "B.S01E04.mkv"});
    CHECK(unmatched.ok);
    CHECK(ids_of(unmatched) == std::vector<std::string>({"S01E02"}));
    CHECK(unmatched.unmatched_ref == std::vector<std::string>({"S01E01", "S01E03"}));
    CHECK(unmatched.unmatched_foreign == std::vector<std::string>({"S01E04"}));

    auto ignored = pairing::scan_names({"filme.mkv", "A.S01E01.mkv"}, {"extra.mkv", "B.S01E01.mkv"});
    CHECK(ignored.ok);
    CHECK(ignored.ignored_ref.size() == 1);
    CHECK(ignored.ignored_foreign.size() == 1);

    CHECK(pairing::is_video_name("A.S01E01.MKV"));
    CHECK(!pairing::is_video_name("A.S01E02.txt"));
    CHECK(!pairing::is_video_name("A.S01E03.srt"));

    auto dup_ref = pairing::scan_names({"A.S01E01.mkv", "B.S01E01.avi"}, {"C.S01E01.mkv"});
    CHECK(!dup_ref.ok);
    CHECK(dup_ref.error_code == "duplicate_reference");
    auto dup_foreign = pairing::scan_names({"A.S01E01.mkv"}, {"C.S01E01.mkv", "D.S01E01.mp4"});
    CHECK(!dup_foreign.ok);
    CHECK(dup_foreign.error_code == "duplicate_foreign");
}

static void test_pairing_directories() {
    const fs::path root = fs::temp_directory_path() / "audioswitch_jobs_pair";
    fs::remove_all(root);
    const fs::path ref = root / "ref";
    const fs::path foreign = root / "foreign";
    fs::create_directories(ref);
    fs::create_directories(foreign);
    write_file(ref / "Show.S01E01.mkv", "x");
    write_file(ref / "Show.S01E02.mkv", "x");
    write_file(foreign / "dub_s01e01_x.mkv", "x");
    write_file(foreign / "Dub.S01E02.1080p.mp4", "x");
    write_file(ref / "leiame.txt", "x");
    auto scan = pairing::scan_directories(ref.string(), foreign.string());
    CHECK(scan.ok);
    CHECK(scan.pairs.size() == 2);
    CHECK(scan.pairs[0].id == "S01E01");
    fs::remove_all(root);
}

static void test_cache_roundtrip() {
    const fs::path root = fs::temp_directory_path() / "audioswitch_jobs_cache";
    fs::remove_all(root);
    fs::create_directories(root);
    const auto ref = write_file(root / "ref.bin", "abc");
    const auto foreign = write_file(root / "foreign.bin", "xyz");
    const auto first = cache::file_sha256(ref);
    CHECK(!first.empty());
    CHECK(first == cache::file_sha256(ref));

    audioswitch::JobConfig config;
    config.ref = ref;
    config.foreign = foreign;
    config.output = (root / "out.mkv").string();
    json anchors = json::array({{{"ref", 1.0}, {"foreign", 2.0}, {"origin", "visual"}}});
    std::string error;
    CHECK(cache::save_anchors(config, anchors, error));
    auto hit = cache::load_anchors(config);
    CHECK(hit.hit);
    CHECK(hit.anchors.size() == 1);
    CHECK(hit.anchors[0]["ref"] == 1.0);

    write_file(root / "ref.bin", "abcd");
    auto miss = cache::load_anchors(config);
    CHECK(!miss.hit);

    config.use_cache = false;
    write_file(root / "ref.bin", "abc");
    auto disabled = cache::load_anchors(config);
    CHECK(!disabled.hit);
    fs::remove_all(root);
}

static void test_store_recover() {
    const fs::path root = fs::temp_directory_path() / "audioswitch_jobs_store";
    fs::remove_all(root);
    fs::create_directories(root);
    const auto db = (root / "jobs.db").string();
    const auto published = write_file(root / "done.mkv", "saida");
    const auto missing = (root / "missing.mkv").string();

    auto opened = store::open(db);
    CHECK(opened.ok);
    store::JobRow flying;
    flying.id = "lost";
    flying.status = "rendering";
    flying.stage = "audio";
    flying.config = "{}";
    flying.output = missing;
    std::string error;
    CHECK(store::upsert(flying, error));
    store::JobRow done;
    done.id = "kept";
    done.status = "publishing";
    done.stage = "mux";
    done.config = "{}";
    done.output = published;
    CHECK(store::upsert(done, error));
    store::JobRow published_row;
    published_row.id = "published";
    published_row.status = "publishing";
    published_row.stage = "mux";
    published_row.config = "{}";
    published_row.output = published;
    published_row.checkpoint = "{\"published\":true}";
    CHECK(store::upsert(published_row, error));
    store::close();

    auto recovered = store::open(db);
    CHECK(recovered.ok);
    CHECK(recovered.recovered.size() == 3);
    store::JobRow lost;
    CHECK(store::load("lost", lost));
    CHECK(lost.status == "interrupted");
    store::JobRow kept;
    CHECK(store::load("kept", kept));
    CHECK(kept.status == "interrupted");
    store::JobRow finished;
    CHECK(store::load("published", finished));
    CHECK(finished.status == "completed");
    store::close();
    fs::remove_all(root);
}

static void test_store_remove() {
    const fs::path root = fs::temp_directory_path() / "audioswitch_jobs_delete";
    fs::remove_all(root);
    fs::create_directories(root);
    const auto db = (root / "jobs.db").string();
    auto opened = store::open(db);
    CHECK(opened.ok);
    store::JobRow row;
    row.id = "gone";
    row.status = "completed";
    row.stage = "done";
    row.config = "{\"output\":\"out.mkv\"}";
    row.output = (root / "out.mkv").string();
    std::string error;
    CHECK(store::upsert(row, error));
    CHECK(store::remove("gone", error));
    store::JobRow missing;
    CHECK(!store::load("gone", missing));
    CHECK(store::list().empty());
    row.status = "cancelled";
    CHECK(store::upsert(row, error));
    CHECK(!store::load("gone", missing));
    CHECK(store::take_command("gone") == "cancel");
    store::allow_write("gone");
    CHECK(store::upsert(row, error));
    CHECK(store::load("gone", missing));
    CHECK(missing.status == "cancelled");
    store::close();
    fs::remove_all(root);
}

static void test_store_purge() {
    const fs::path root = fs::temp_directory_path() / "audioswitch_jobs_purge";
    fs::remove_all(root);
    fs::create_directories(root);
    const auto db = (root / "jobs.db").string();
    auto opened = store::open(db);
    CHECK(opened.ok);
    store::JobRow first;
    first.id = "keep-out";
    first.status = "completed";
    first.config = "{}";
    store::JobRow second;
    second.id = "also-out";
    second.status = "queued";
    second.config = "{}";
    std::string error;
    CHECK(store::upsert(first, error));
    CHECK(store::upsert(second, error));
    CHECK(store::list().size() == 2);
    CHECK(store::purge(error));
    CHECK(store::list().empty());
    first.status = "queued";
    CHECK(store::upsert(first, error));
    CHECK(!store::load("keep-out", first));
    CHECK(store::take_command("keep-out") == "cancel");
    store::close();
    fs::remove_all(root);
}

static void test_store_control() {
    store::request_command("job-a", "pause");
    CHECK(store::peek_command("job-a") == "pause");
    CHECK(store::take_command("job-a") == "pause");
    CHECK(store::take_command("job-a").empty());
    CHECK(store::peek_command("job-a").empty());
    store::request_command("job-a", "cancel");
    CHECK(store::peek_command("job-a") == "cancel");
    CHECK(store::take_command("job-a") == "cancel");
}

static void test_job_state() {
    CHECK(audioswitch::job_state::can_transition("queued", "analyzing"));
    CHECK(audioswitch::job_state::can_transition("paused", "queued"));
    CHECK(!audioswitch::job_state::can_transition("completed", "analyzing"));
    CHECK(audioswitch::job_state::can_resume("interrupted"));
    CHECK(!audioswitch::job_state::can_resume("completed"));
}

static std::string read_all(const std::string &path) {
    std::string text;
    std::string error;
    audioswitch::io::read_file(path, text, error);
    return text;
}

static void test_diag_logs() {
    const auto root = (fs::temp_directory_path() / "audioswitch_logs_test").string();
    audioswitch::io::remove_tree(root);
    std::string error;
    audioswitch::diag::OpenRequest req;
    req.root = root;
    req.min_level = "DEBUG";
    req.retention_days = 30;
    CHECK(audioswitch::diag::open(req, error));
    const auto batch = audioswitch::diag::bind_batch();
    CHECK(batch == "lote_0001");
    const auto path_a = audioswitch::diag::bind_job("job-a", {});
    const auto path_b = audioswitch::diag::bind_job("job-b", batch);
    CHECK(path_a.find("individuais") != std::string::npos);
    CHECK(path_a.find("job_0001") != std::string::npos);
    CHECK(path_b.find("lote_0001") != std::string::npos);
    CHECK(path_b.find("job_0002") != std::string::npos);
    CHECK(path_a != path_b);
    audioswitch::diag::emit(audioswitch::diag::Level::Debug, "test", "start", "hello",
                            {{"password", "super-secret"}, {"codec", "h264"}}, "job-a", {});
    audioswitch::diag::emit(audioswitch::diag::Level::Error, "preview", "open", "Cannot open source",
                            {{"errorCode", "open_failed"}, {"token", "abc"}}, "job-a", {});
    audioswitch::diag::emit(audioswitch::diag::Level::Info, "job", "start", "batch job", json::object(), "job-b", batch);
    audioswitch::diag::flush();
    audioswitch::diag::close();

    const auto app_log = read_all(audioswitch::io::join(root, "aplicacao.jsonl"));
    const auto job_a = read_all(path_a);
    const auto job_b = read_all(path_b);
    const auto resumo = read_all(audioswitch::io::join(audioswitch::io::join(root, batch), "resumo.jsonl"));
    CHECK(job_a.find("DEBUG") != std::string::npos);
    CHECK(job_a.find("preview") != std::string::npos);
    CHECK(job_a.find("super-secret") == std::string::npos);
    CHECK(job_a.find("[redacted]") != std::string::npos);
    CHECK(job_a.find("h264") != std::string::npos);
    CHECK(app_log.find("open_failed") != std::string::npos);
    CHECK(resumo.find("batch job") != std::string::npos);
    CHECK(job_b.find("job-b") != std::string::npos);

    CHECK(audioswitch::diag::open(req, error));
    const auto path_a2 = audioswitch::diag::bind_job("job-a", {});
    const auto path_c = audioswitch::diag::bind_job("job-c", {});
    CHECK(path_a2 == path_a);
    CHECK(path_c.find("job_0003") != std::string::npos);
    audioswitch::diag::close();
    audioswitch::io::remove_tree(root);
}

static void test_io_utf8() {
    const fs::path root = fs::temp_directory_path() / "audioswitch_io";
    fs::remove_all(root);
    fs::create_directories(root);
    const auto path = (root / "note.txt").string();
    std::string error;
    CHECK(audioswitch::io::write_file(path, "hi", 2, error));
    std::string text;
    CHECK(audioswitch::io::read_file(path, text, error));
    CHECK(text == "hi");
    CHECK(audioswitch::io::exists(path));
    fs::remove_all(root);
}

int main() {
    test_config_roundtrip();
    test_pairing_goldens();
    test_pairing_directories();
    test_cache_roundtrip();
    test_store_recover();
    test_store_remove();
    test_store_purge();
    test_store_control();
    test_job_state();
    test_io_utf8();
    test_diag_logs();
    if (failures) {
        std::printf("%d verificacao(oes) falharam\n", failures);
        return 1;
    }
    std::printf("jobs: todas as verificacoes passaram\n");
    return 0;
}

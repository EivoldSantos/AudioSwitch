// Testes da logica de faixas (SRT/ASS, selecao, limites WAV). Sem FFmpeg.
// A paridade contra o AVSync.py esta em tests/characterization/tracks_parity.py.

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "audioswitch.h"
#include "json_util.hpp"
#include "subtitles.hpp"
#include "tracks.hpp"
#include "wav.hpp"

namespace sub = audioswitch::subtitles;
namespace tr = audioswitch::tracks;
namespace wav = audioswitch::audio;
using audioswitch::json;
namespace fs = std::filesystem;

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

static json call(char *(*fn)(const char *), const std::string &text) {
    char *raw = fn(text.c_str());
    json value = json::parse(raw ? raw : "null");
    as_string_free(raw);
    return value;
}

static void test_srt_roundtrip() {
    CHECK(sub::seconds_to_srt_time(0) == "00:00:00,000");
    CHECK(sub::seconds_to_srt_time(3661.5) == "01:01:01,500");
    CHECK(near(sub::srt_time_to_seconds("00:00:01,250"), 1.25));
    // O legado trunca o milissegundo, nao arredonda.
    CHECK(sub::seconds_to_srt_time(12.3459) == "00:00:12,345");

    const char *srt =
        "1\n00:00:01,000 --> 00:00:04,000\nCena 1: abertura\n\n"
        "2\n00:00:07,500 --> 00:00:10,500\nCafe com acucar\n";
    const auto cues = sub::parse_srt(srt);
    CHECK(cues.size() == 2);
    CHECK(near(cues[0].start, 1.0) && near(cues[0].end, 4.0));
    CHECK(cues[0].text == "Cena 1: abertura");
    CHECK(sub::write_srt(cues).find("00:00:07,500 --> 00:00:10,500") != std::string::npos);
}

static void test_ass_commas_and_round() {
    CHECK(sub::seconds_to_ass_time(1.006) == "0:00:01.01");  // Python round 0.6 -> 1? 0.006*100=0.6 -> 1? round 0.6 = 1
    CHECK(sub::seconds_to_ass_time(1.004) == "0:00:01.00");
    const char *ass =
        "[Script Info]\nTitle: test\n\n[V4+ Styles]\n"
        "Format: Name, Fontname, Fontsize, PrimaryColour, Bold, Italic, Encoding\n"
        "Style: Default,Arial,20,&H00FFFFFF,0,0,1\n\n"
        "[Events]\n"
        "Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n"
        "Dialogue: 0,0:00:01.00,0:00:02.00,Default,,0,0,0,,Hello, world\n"
        "Dialogue: 0,0:00:05.00,0:00:06.50,Default,,0,0,0,,{\\i1}tag{\\i0}\n";
    const auto file = sub::parse_ass(ass);
    CHECK(file.dialogues.size() == 2);
    CHECK(file.dialogues[0].rest.find("Hello, world") != std::string::npos);
    CHECK(near(file.dialogues[1].end, 6.5));
    const auto written = sub::write_ass(file, file.dialogues);
    CHECK(written.find("Hello, world") != std::string::npos);
    CHECK(written.find("[Script Info]") != std::string::npos);
}

static void test_remap_and_drop() {
    // Segmentos [3,9] e [9,15] no estrangeiro -> [1,7] e [7,13] na ref.
    std::vector<std::pair<double, double>> anchors = {{1.0, 3.0}, {7.0, 9.0}, {13.0, 15.0}};
    std::vector<sub::Cue> cues(3);
    cues[0] = {2.0, 2.5, "before"};          // antes do primeiro
    cues[1] = {3.0, 5.0, "on edge"};         // inicio exatamente na borda
    cues[2] = {8.0, 10.0, "crosses"};        // atravessa a borda; usa o segmento do inicio
    std::vector<sub::Dropped> dropped;
    sub::adjust_timing(cues, anchors, dropped);
    CHECK(dropped.size() == 1);
    CHECK(dropped[0].index == 1);
    CHECK(dropped[0].reason.find("before first") != std::string::npos);
    CHECK(cues.size() == 2);
    CHECK(near(cues[0].start, 1.0));  // 3.0 mapeia para 1.0
    // trecho 8-10 no seg [3,9]->[1,7]: stretch=1, relative start=5, new=1+5=6; end relative=7 -> 8
    CHECK(near(cues[1].start, 6.0));
    CHECK(near(cues[1].end, 8.0));
}

static void test_bitmap_passthrough() {
    CHECK(sub::is_bitmap_codec("hdmv_pgs_subtitle"));
    CHECK(sub::is_bitmap_codec("dvd_subtitle"));
    CHECK(!sub::is_bitmap_codec("subrip"));
    auto result = sub::remap_text("binary-payload", sub::Kind::Bitmap, {{0, 0}, {10, 10}});
    CHECK(result.ok && result.passthrough && result.output == "binary-payload");
}

static void test_tracks() {
    std::vector<tr::Stream> streams = {
        {0, "video", "h264", "", ""},
        {1, "audio", "aac", "por", "Dublagem PT"},
        {2, "audio", "ac3", "spa", "Doblaje ES"},
        {3, "subtitle", "subrip", "por", ""},
    };
    bool fallback = false;
    CHECK(*tr::find_audio_by_lang(streams, "spa", &fallback) == 2 && !fallback);
    CHECK(*tr::find_audio_by_lang(streams, "jpn", &fallback) == 1 && fallback);
    CHECK(tr::valid_language("por") && tr::valid_language("und") && !tr::valid_language("x1"));

    tr::SelectRequest all;
    all.streams = streams;
    all.foreign_tracks = "all";
    all.primary_index = 1;
    auto selected = tr::select_tracks(all);
    CHECK(selected.ok && selected.tracks.size() == 2);
    CHECK(selected.tracks[0].stream_index == 1 && selected.tracks[1].stream_index == 2);

    tr::SelectRequest indices;
    indices.streams = streams;
    indices.foreign_tracks = "2,9";
    selected = tr::select_tracks(indices);
    CHECK(selected.ok && selected.tracks.size() == 1 && selected.tracks[0].stream_index == 2);
    CHECK(selected.warnings.size() == 1);

    tr::SelectRequest none;
    none.streams = streams;
    none.foreign_tracks = "7,8";
    selected = tr::select_tracks(none);
    CHECK(!selected.ok && selected.error_code == "no_valid_tracks");

    std::vector<tr::Stream> ref = {
        {0, "video", "h264", "", ""},
        {1, "audio", "aac", "eng", "English 5.1"},
    };
    tr::PlanRequest plan;
    plan.ref_streams = ref;
    plan.foreign_streams = streams;
    plan.output_path = "out.mkv";
    plan.diagnostic = {{"ref", 1}, {"foreign", 1}};
    plan.output = {{"foreign", 2}, {"foreign", 2}, {"ref", 1}};
    auto planned = tr::plan_tracks(plan);
    CHECK(planned.ok);
    CHECK(planned.ref_index == 1);
    CHECK(planned.mux_foreign_indices.size() == 1 && planned.mux_foreign_indices[0] == 2);
    CHECK(planned.keep_reference_audio.size() == 1 && planned.keep_reference_audio[0] == 1);
    CHECK(planned.filter_reference_audio);
    CHECK(planned.sync_tracks.size() == 1 && planned.sync_tracks[0].title == "Doblaje ES");
    CHECK(planned.mux_foreign_indices.size() == 1);

    tr::PlanRequest ref_only = plan;
    ref_only.output = {{"ref", 1}};
    ref_only.diagnostic = {{"foreign", 1}};
    planned = tr::plan_tracks(ref_only);
    CHECK(planned.ok);
    CHECK(planned.mux_foreign_indices.empty());
    CHECK(planned.matching_foreign_index == 1);
    CHECK(planned.keep_reference_audio.size() == 1 && planned.keep_reference_audio[0] == 1);

    tr::PlanRequest missing = plan;
    missing.output = {{"foreign", 9}};
    planned = tr::plan_tracks(missing);
    CHECK(!planned.ok && planned.error_code == "missing_stream");

    tr::PlanRequest empty_out = plan;
    empty_out.output.clear();
    planned = tr::plan_tracks(empty_out);
    CHECK(!planned.ok && planned.error_code == "no_output_audio");
}

static void test_wav_bounds() {
    wav::Pcm pcm;
    pcm.rate = 8000;
    pcm.channels = 2;
    // 1 s silencio, 1 s tom a 0.5, 1 s silencio.
    pcm.samples.assign(8000 * 3 * 2, 0);
    const int16_t amp = 16384;  // 0.5 * 32768
    for (int i = 8000; i < 16000; ++i) {
        pcm.samples[i * 2] = amp;
        pcm.samples[i * 2 + 1] = amp;
    }
    const auto bounds = wav::audio_bounds(pcm, -40.0);
    CHECK(bounds.ok && bounds.found);
    CHECK(bounds.start_sample == 8000);
    CHECK(bounds.end_sample == 16000);
    CHECK(near(bounds.start, 1.0) && near(bounds.end, 2.0));

    const auto work = fs::temp_directory_path() / "audioswitch_bounds.wav";
    std::string error;
    CHECK(wav::write_wav(work.string(), pcm, error));
    const auto from_file = wav::audio_bounds_file(work.string(), -40.0);
    CHECK(from_file.found && from_file.start_sample == 8000 && from_file.end_sample == 16000);
    fs::remove(work);

    CHECK(near(wav::clamp_atempo(0.1), 0.5) && near(wav::clamp_atempo(200), 100));
    const double next = wav::next_atempo(1.0, 1.010, 1.0);
    CHECK(next > 1.0 && next < 1.02);
}

static void test_abi() {
    const char *srt =
        "1\n00:00:03,000 --> 00:00:05,000\nHello\n\n"
        "2\n00:00:00,500 --> 00:00:01,000\nToo early\n";
    json request = {{"text", srt},
                    {"format", "srt"},
                    {"anchors", json::array({json::array({1.0, 3.0}), json::array({7.0, 9.0})})}};
    auto remapped = call(as_remap_subtitles, request.dump());
    CHECK(remapped["ok"] == true);
    CHECK(remapped["kept"] == 1);
    CHECK(remapped["dropped"].size() == 1);
    CHECK(remapped["text"].get<std::string>().find("00:00:01,000") != std::string::npos);

    json streams = json::array();
    streams.push_back({{"index", 0}, {"type", "video"}, {"codec", "h264"}});
    streams.push_back({{"index", 1}, {"type", "audio"}, {"codec", "aac"}, {"language", "por"}});
    streams.push_back({{"index", 2}, {"type", "audio"}, {"codec", "ac3"}, {"language", "spa"}});
    auto selected = call(as_select_tracks, json({{"streams", streams}, {"foreignTracks", "all"}}).dump());
    CHECK(selected["ok"] == true && selected["tracks"].size() == 2);
}

int main() {
    test_srt_roundtrip();
    test_ass_commas_and_round();
    test_remap_and_drop();
    test_bitmap_passthrough();
    test_tracks();
    test_wav_bounds();
    test_abi();
    if (failures) {
        std::printf("%d verificacao(oes) falharam\n", failures);
        return 1;
    }
    std::printf("tracks: todas as verificacoes passaram\n");
    return 0;
}

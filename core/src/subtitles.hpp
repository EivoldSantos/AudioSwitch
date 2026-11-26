#pragma once

// Legendas textuais e passthrough bitmap. Porta AVSync.py v18.1:
// parse/write SRT e ASS, adjust_subtitle_timing, BITMAP_CODECS.
// Nao depende de FFmpeg: a extracao do contêiner fica em audio.cpp.

#include <cstdint>
#include <string>
#include <vector>

namespace audioswitch::subtitles {

struct Cue {
    double start = 0;
    double end = 0;
    std::string text;     // SRT: texto; ASS: nao usado
    std::string prefix;   // ASS: "Dialogue: "
    std::string layer;    // ASS: Layer
    std::string rest;     // ASS: Style,Name,...,Text
};

struct Dropped {
    int index = 0;  // base 1, posicao na lista de entrada
    double start = 0;
    double end = 0;
    std::string preview;
    std::string reason;
};

struct SegmentSpan {
    double ref_start = 0;
    double ref_end = 0;
    double foreign_start = 0;
    double foreign_end = 0;
};

struct AssFile {
    std::vector<std::string> header_lines;
    std::string format_line;
    std::vector<Cue> dialogues;
    std::vector<std::string> tail_lines;
};

enum class Kind { Srt, Ass, Bitmap };

struct RemapResult {
    bool ok = false;
    std::string error_code;
    std::string error_message;
    Kind kind = Kind::Srt;
    bool passthrough = false;
    std::vector<Cue> cues;
    AssFile ass;
    std::vector<Dropped> dropped;
    std::string output;  // arquivo serializado (SRT/ASS) ou vazio no passthrough
};

const char *kind_name(Kind kind);
bool is_bitmap_codec(const std::string &codec);

std::string seconds_to_srt_time(double seconds);
double srt_time_to_seconds(const std::string &text);
std::string seconds_to_ass_time(double seconds);
double ass_time_to_seconds(const std::string &text);

std::string read_text_file(const std::string &path, std::string &error);
bool write_text_file(const std::string &path, const std::string &text, std::string &error);

std::vector<Cue> parse_srt(const std::string &content);
std::string write_srt(const std::vector<Cue> &cues);
AssFile parse_ass(const std::string &content);
std::string write_ass(const AssFile &file, const std::vector<Cue> &dialogues);

// segment_anchors: pares (ref, foreign) ordenados, como o legado. ref_delay e ignorado.
void adjust_timing(std::vector<Cue> &cues, const std::vector<std::pair<double, double>> &anchors,
                   std::vector<Dropped> &dropped);

Kind detect_kind(const std::string &path, const std::string &codec);
RemapResult remap_text(const std::string &content, Kind kind,
                       const std::vector<std::pair<double, double>> &anchors);
RemapResult remap_file(const std::string &path, const std::string &codec,
                       const std::vector<std::pair<double, double>> &anchors);

}  // namespace audioswitch::subtitles

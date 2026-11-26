#include "subtitles.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <regex>
#include <sstream>

namespace audioswitch::subtitles {
namespace {

std::string to_lower(std::string text) {
    for (char &c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

std::string strip(const std::string &text) {
    size_t a = 0, b = text.size();
    while (a < b && std::isspace(static_cast<unsigned char>(text[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(text[b - 1]))) --b;
    return text.substr(a, b - a);
}

std::vector<std::string> split_lines(const std::string &text) {
    // Equivale a str.split('\\n') do Python, inclusive o elemento vazio apos newline final.
    std::vector<std::string> lines;
    std::string line;
    for (char c : text) {
        if (c == '\n') {
            lines.push_back(line);
            line.clear();
        } else {
            line.push_back(c);
        }
    }
    lines.push_back(line);
    return lines;
}

// Python 3 round-half-to-even, so para tempos positivos (ASS).
int python_round(double value) {
    if (value < 0) value = 0;
    const double floor = std::floor(value);
    const double frac = value - floor;
    const int n = static_cast<int>(floor);
    if (frac > 0.5) return n + 1;
    if (frac < 0.5) return n;
    return (n % 2 == 0) ? n : n + 1;
}

bool parse_srt_stamp(const std::string &text, double &seconds) {
    // HH:MM:SS,mmm
    if (text.size() < 12) return false;
    int h = 0, m = 0, s = 0, ms = 0;
    if (std::sscanf(text.c_str(), "%d:%d:%d,%d", &h, &m, &s, &ms) != 4) return false;
    seconds = h * 3600.0 + m * 60.0 + s + ms / 1000.0;
    return true;
}

std::string latin1_to_utf8(const std::vector<unsigned char> &bytes) {
    std::string out;
    out.reserve(bytes.size() * 2);
    for (unsigned char b : bytes) {
        if (b < 0x80) {
            out.push_back(static_cast<char>(b));
        } else {
            out.push_back(static_cast<char>(0xC0 | (b >> 6)));
            out.push_back(static_cast<char>(0x80 | (b & 0x3F)));
        }
    }
    return out;
}

bool utf8_ok(const std::string &text) {
    const auto *p = reinterpret_cast<const unsigned char *>(text.data());
    const auto *end = p + text.size();
    while (p < end) {
        if (*p < 0x80) {
            ++p;
            continue;
        }
        int extra = 0;
        if ((*p & 0xE0) == 0xC0) extra = 1;
        else if ((*p & 0xF0) == 0xE0) extra = 2;
        else if ((*p & 0xF8) == 0xF0) extra = 3;
        else return false;
        if (p + extra >= end) return false;
        for (int i = 1; i <= extra; ++i) {
            if ((p[i] & 0xC0) != 0x80) return false;
        }
        p += extra + 1;
    }
    return true;
}

}  // namespace

const char *kind_name(Kind kind) {
    switch (kind) {
        case Kind::Ass:
            return "ass";
        case Kind::Bitmap:
            return "bitmap";
        default:
            return "srt";
    }
}

bool is_bitmap_codec(const std::string &codec) {
    const auto name = to_lower(codec);
    return name == "hdmv_pgs_subtitle" || name == "pgssub" || name == "dvd_subtitle" || name == "dvdsub" ||
           name == "xsub";
}

std::string seconds_to_srt_time(double seconds) {
    if (seconds < 0) seconds = 0;
    const int hours = static_cast<int>(seconds / 3600.0);
    const int minutes = static_cast<int>(std::fmod(seconds, 3600.0) / 60.0);
    const int secs = static_cast<int>(std::fmod(seconds, 60.0));
    const int millis = static_cast<int>((seconds - std::floor(seconds)) * 1000.0);
    char text[32];
    std::snprintf(text, sizeof(text), "%02d:%02d:%02d,%03d", hours, minutes, secs, millis);
    return text;
}

double srt_time_to_seconds(const std::string &text) {
    double seconds = 0;
    parse_srt_stamp(text, seconds);
    return seconds;
}

std::string seconds_to_ass_time(double seconds) {
    if (seconds < 0) seconds = 0;
    const int hours = static_cast<int>(seconds / 3600.0);
    const int minutes = static_cast<int>(std::fmod(seconds, 3600.0) / 60.0);
    const int secs = static_cast<int>(std::fmod(seconds, 60.0));
    int centisecs = python_round((seconds - std::floor(seconds)) * 100.0);
    if (centisecs >= 100) centisecs = 99;
    char text[32];
    std::snprintf(text, sizeof(text), "%d:%02d:%02d.%02d", hours, minutes, secs, centisecs);
    return text;
}

double ass_time_to_seconds(const std::string &text) {
    const auto stamp = strip(text);
    const auto p1 = stamp.find(':');
    const auto p2 = stamp.find(':', p1 == std::string::npos ? 0 : p1 + 1);
    if (p1 == std::string::npos || p2 == std::string::npos) return 0;
    try {
        const int h = std::stoi(stamp.substr(0, p1));
        const int m = std::stoi(stamp.substr(p1 + 1, p2 - p1 - 1));
        const auto rest = stamp.substr(p2 + 1);
        const auto dot = rest.find('.');
        const int s = std::stoi(dot == std::string::npos ? rest : rest.substr(0, dot));
        const int cs = dot == std::string::npos ? 0 : std::stoi(rest.substr(dot + 1));
        return h * 3600.0 + m * 60.0 + s + cs / 100.0;
    } catch (...) {
        return 0;
    }
}

std::string read_text_file(const std::string &path, std::string &error) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        error = "Cannot read subtitle file";
        return {};
    }
    std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    size_t skip = 0;
    if (bytes.size() >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF) skip = 3;
    std::string utf8(bytes.begin() + static_cast<std::ptrdiff_t>(skip), bytes.end());
    if (skip > 0 || utf8_ok(utf8)) return utf8;
    return latin1_to_utf8(bytes);
}

bool write_text_file(const std::string &path, const std::string &text, std::string &error) {
    std::ofstream out(path, std::ios::binary);
    if (!out) {
        error = "Cannot write subtitle file";
        return false;
    }
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    if (!out) {
        error = "Cannot write subtitle file";
        return false;
    }
    return true;
}

std::vector<Cue> parse_srt(const std::string &content) {
    std::vector<Cue> cues;
    const auto trimmed = strip(content);
    // re.split(r'\n\s*\n', content.strip())
    std::vector<std::string> blocks;
    std::string current;
    const auto lines = split_lines(trimmed);
    auto flush = [&] {
        const auto block = strip(current);
        if (!block.empty()) blocks.push_back(block);
        current.clear();
    };
    int blank_run = 0;
    for (const auto &line : lines) {
        if (strip(line).empty()) {
            ++blank_run;
            if (blank_run == 1) {
                flush();
            }
        } else {
            blank_run = 0;
            if (!current.empty()) current.push_back('\n');
            current += line;
        }
    }
    flush();

    static const std::regex timing(R"((\d{2}:\d{2}:\d{2},\d{3})\s*-->\s*(\d{2}:\d{2}:\d{2},\d{3}))");
    for (const auto &block : blocks) {
        const auto block_lines = split_lines(block);
        if (block_lines.size() < 3) continue;
        std::smatch match;
        if (!std::regex_search(block_lines[1], match, timing)) continue;
        Cue cue;
        cue.start = srt_time_to_seconds(match[1].str());
        cue.end = srt_time_to_seconds(match[2].str());
        std::ostringstream text;
        for (size_t i = 2; i < block_lines.size(); ++i) {
            if (i > 2) text << '\n';
            text << block_lines[i];
        }
        cue.text = text.str();
        cues.push_back(std::move(cue));
    }
    return cues;
}

std::string write_srt(const std::vector<Cue> &cues) {
    std::ostringstream out;
    for (size_t i = 0; i < cues.size(); ++i) {
        out << (i + 1) << '\n';
        out << seconds_to_srt_time(cues[i].start) << " --> " << seconds_to_srt_time(cues[i].end) << '\n';
        out << cues[i].text << "\n\n";
    }
    return out.str();
}

AssFile parse_ass(const std::string &content) {
    AssFile file;
    const auto lines = split_lines(content);
    bool in_events = false;
    bool past_dialogues = false;
    static const std::regex dialogue(
        R"(^(Dialogue:\s*)(\d+),\s*(\d+:\d{2}:\d{2}\.\d{2}),\s*(\d+:\d{2}:\d{2}\.\d{2}),\s*(.*)$)");

    for (const auto &line : lines) {
        const auto stripped = strip(line);
        const auto lowered = to_lower(stripped);
        if (lowered == "[events]") {
            in_events = true;
            file.header_lines.push_back(line);
            continue;
        }
        if (in_events && lowered.rfind("format:", 0) == 0 && file.format_line.empty()) {
            file.format_line = line;
            continue;
        }
        if (in_events && stripped.rfind("Dialogue:", 0) == 0) {
            std::smatch match;
            if (std::regex_match(stripped, match, dialogue)) {
                Cue cue;
                cue.start = ass_time_to_seconds(match[3].str());
                cue.end = ass_time_to_seconds(match[4].str());
                cue.prefix = match[1].str();
                cue.layer = match[2].str();
                cue.rest = match[5].str();
                file.dialogues.push_back(std::move(cue));
            } else {
                file.tail_lines.push_back(line);
            }
            continue;
        }
        if (in_events && !stripped.empty() && stripped.front() == '[' && !file.dialogues.empty()) {
            in_events = false;
            past_dialogues = true;
            file.tail_lines.push_back(line);
            continue;
        }
        if (past_dialogues || (in_events && !file.dialogues.empty() && stripped.rfind("Dialogue:", 0) != 0)) {
            file.tail_lines.push_back(line);
        } else {
            file.header_lines.push_back(line);
        }
    }
    return file;
}

std::string write_ass(const AssFile &file, const std::vector<Cue> &dialogues) {
    std::ostringstream out;
    for (const auto &line : file.header_lines) out << line << '\n';
    if (!file.format_line.empty()) out << file.format_line << '\n';
    for (const auto &dlg : dialogues) {
        out << dlg.prefix << dlg.layer << ',' << seconds_to_ass_time(dlg.start) << ','
            << seconds_to_ass_time(dlg.end) << ',' << dlg.rest << '\n';
    }
    for (const auto &line : file.tail_lines) out << line << '\n';
    return out.str();
}

void adjust_timing(std::vector<Cue> &cues, const std::vector<std::pair<double, double>> &anchors,
                   std::vector<Dropped> &dropped) {
    dropped.clear();
    const int num_segments = static_cast<int>(anchors.size()) - 1;
    const double foreign_min = num_segments > 0 ? anchors.front().second : 0;
    const double foreign_max = num_segments > 0 ? anchors.back().second : 0;
    std::vector<Cue> kept;
    kept.reserve(cues.size());
    for (size_t idx = 0; idx < cues.size(); ++idx) {
        const auto &sub = cues[idx];
        int segment_idx = -1;
        for (int i = 0; i < num_segments; ++i) {
            const double foreign_start = anchors[i].second;
            const double foreign_end = anchors[i + 1].second;
            if (foreign_start <= sub.start && sub.start < foreign_end) {
                segment_idx = i;
                break;
            }
        }
        if (segment_idx < 0) {
            Dropped drop;
            drop.index = static_cast<int>(idx) + 1;
            drop.start = sub.start;
            drop.end = sub.end;
            drop.preview = sub.text.empty() ? sub.rest.substr(0, 60) : sub.text.substr(0, 60);
            if (sub.start < foreign_min) {
                char reason[80];
                std::snprintf(reason, sizeof(reason), "before first segment boundary (%.2fs)", foreign_min);
                drop.reason = reason;
            } else if (sub.start >= foreign_max) {
                char reason[80];
                std::snprintf(reason, sizeof(reason), "after last segment boundary (%.2fs)", foreign_max);
                drop.reason = reason;
            } else {
                drop.reason = "falls in gap between segments";
            }
            dropped.push_back(std::move(drop));
            continue;
        }
        const double ref_seg_start = anchors[segment_idx].first;
        const double ref_seg_end = anchors[segment_idx + 1].first;
        const double foreign_seg_start = anchors[segment_idx].second;
        const double foreign_seg_end = anchors[segment_idx + 1].second;
        const double ref_dur = ref_seg_end - ref_seg_start;
        const double foreign_dur = foreign_seg_end - foreign_seg_start;
        const double stretch = foreign_dur > 0 ? ref_dur / foreign_dur : 1.0;
        Cue adjusted = sub;
        adjusted.start = std::max(0.0, ref_seg_start + (sub.start - foreign_seg_start) * stretch);
        adjusted.end = std::max(0.0, ref_seg_start + (sub.end - foreign_seg_start) * stretch);
        kept.push_back(std::move(adjusted));
    }
    cues.swap(kept);
}

Kind detect_kind(const std::string &path, const std::string &codec) {
    if (is_bitmap_codec(codec)) return Kind::Bitmap;
    auto lower = to_lower(codec);
    if (lower == "ass" || lower == "ssa") return Kind::Ass;
    if (lower == "subrip" || lower == "srt" || lower == "mov_text" || lower == "webvtt") return Kind::Srt;
    const auto dot = path.find_last_of('.');
    if (dot != std::string::npos) {
        const auto ext = to_lower(path.substr(dot));
        if (ext == ".ass" || ext == ".ssa") return Kind::Ass;
        if (ext == ".sup" || ext == ".sub" || ext == ".idx") return Kind::Bitmap;
    }
    return Kind::Srt;
}

RemapResult remap_text(const std::string &content, Kind kind,
                       const std::vector<std::pair<double, double>> &anchors) {
    RemapResult result;
    result.kind = kind;
    if (kind == Kind::Bitmap) {
        result.ok = true;
        result.passthrough = true;
        result.output = content;
        return result;
    }
    if (kind == Kind::Ass) {
        result.ass = parse_ass(content);
        if (result.ass.dialogues.empty()) {
            result.error_code = "empty_subtitles";
            result.error_message = "No Dialogue lines found in ASS file";
            return result;
        }
        result.cues = result.ass.dialogues;
        adjust_timing(result.cues, anchors, result.dropped);
        result.output = write_ass(result.ass, result.cues);
        result.ok = true;
        return result;
    }
    result.cues = parse_srt(content);
    if (result.cues.empty()) {
        result.error_code = "empty_subtitles";
        result.error_message = "No subtitles parsed from SRT";
        return result;
    }
    adjust_timing(result.cues, anchors, result.dropped);
    result.output = write_srt(result.cues);
    result.ok = true;
    return result;
}

RemapResult remap_file(const std::string &path, const std::string &codec,
                       const std::vector<std::pair<double, double>> &anchors) {
    RemapResult result;
    result.kind = detect_kind(path, codec);
    std::string error;
    const auto content = read_text_file(path, error);
    if (!error.empty()) {
        result.error_code = "read_failed";
        result.error_message = error;
        return result;
    }
    return remap_text(content, result.kind, anchors);
}

}  // namespace audioswitch::subtitles

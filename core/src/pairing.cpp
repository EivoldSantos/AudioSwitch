#include "pairing.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <map>
#include <regex>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <filesystem>
#endif

namespace audioswitch::pairing {
namespace {

const char *kExt[] = {".mkv", ".mp4", ".avi", ".mov", ".ts", ".webm"};

std::string lower(std::string text) {
    for (char &c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

#ifdef _WIN32
std::wstring wide(const std::string &utf8) {
    if (utf8.empty()) return L"";
    int count = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, nullptr, 0);
    if (count <= 1) return L"";
    std::wstring out(static_cast<size_t>(count - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, out.data(), count);
    return out;
}

std::string utf8(const std::wstring &text) {
    if (text.empty()) return {};
    int bytes = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (bytes <= 1) return {};
    std::string out(static_cast<size_t>(bytes - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, out.data(), bytes, nullptr, nullptr);
    return out;
}
#endif

std::vector<std::string> list_videos(const std::string &dir, std::string &error) {
    std::vector<std::string> names;
#ifdef _WIN32
    const std::wstring pattern = wide(dir) + L"\\*";
    WIN32_FIND_DATAW data;
    HANDLE handle = FindFirstFileW(pattern.c_str(), &data);
    if (handle == INVALID_HANDLE_VALUE) {
        error = "Cannot read directory";
        return names;
    }
    do {
        if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        const auto name = utf8(data.cFileName);
        if (is_video_name(name)) names.push_back(name);
    } while (FindNextFileW(handle, &data));
    FindClose(handle);
#else
    namespace fs = std::filesystem;
    std::error_code status;
    for (const auto &entry : fs::directory_iterator(dir, status)) {
        if (!entry.is_regular_file()) continue;
        const auto name = entry.path().filename().string();
        if (is_video_name(name)) names.push_back(name);
    }
    if (status) error = status.message();
#endif
    std::sort(names.begin(), names.end());
    return names;
}

}  // namespace

bool is_video_name(const std::string &name) {
    const auto text = lower(name);
    for (const char *ext : kExt) {
        const size_t n = std::strlen(ext);
        if (text.size() >= n && text.compare(text.size() - n, n, ext) == 0) return true;
    }
    return false;
}

ScanResult scan_names(const std::vector<std::string> &ref_files, const std::vector<std::string> &foreign_files) {
    ScanResult result;
    static const std::regex code(R"(S\d{2}E\d{2})", std::regex::icase);
    auto parse = [&](const std::vector<std::string> &files, std::vector<std::string> &ignored, const char *side,
                     std::map<std::string, std::string> &out) -> bool {
        for (const auto &file : files) {
            std::smatch match;
            if (!std::regex_search(file, match, code)) {
                ignored.push_back(file);
                continue;
            }
            std::string id = match.str();
            for (char &c : id) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            if (out.count(id)) {
                result.error_code = std::string("duplicate_") + side;
                result.error = std::string("Duplicate episode ids in ") + side + " directory.";
                return false;
            }
            out[id] = file;
        }
        return true;
    };
    std::map<std::string, std::string> ref_map;
    std::map<std::string, std::string> foreign_map;
    if (!parse(ref_files, result.ignored_ref, "reference", ref_map)) return result;
    if (!parse(foreign_files, result.ignored_foreign, "foreign", foreign_map)) return result;
    result.ref_with_id = static_cast<int>(ref_map.size());
    result.foreign_with_id = static_cast<int>(foreign_map.size());
    for (const auto &item : ref_map) {
        const auto found = foreign_map.find(item.first);
        if (found == foreign_map.end()) {
            result.unmatched_ref.push_back(item.first);
            continue;
        }
        EpisodePair pair;
        pair.id = item.first;
        pair.ref = item.second;
        pair.foreign = found->second;
        pair.output = item.second;
        result.pairs.push_back(std::move(pair));
    }
    for (const auto &item : foreign_map) {
        if (!ref_map.count(item.first)) result.unmatched_foreign.push_back(item.first);
    }
    std::sort(result.pairs.begin(), result.pairs.end(),
              [](const EpisodePair &a, const EpisodePair &b) { return a.id < b.id; });
    std::sort(result.unmatched_ref.begin(), result.unmatched_ref.end());
    std::sort(result.unmatched_foreign.begin(), result.unmatched_foreign.end());
    result.ok = true;
    return result;
}

ScanResult scan_directories(const std::string &ref_dir, const std::string &foreign_dir) {
    ScanResult result;
    std::string error;
    const auto ref_files = list_videos(ref_dir, error);
    if (!error.empty()) {
        result.error_code = "missing_ref_dir";
        result.error = "Reference directory not found";
        return result;
    }
    error.clear();
    const auto foreign_files = list_videos(foreign_dir, error);
    if (!error.empty()) {
        result.error_code = "missing_foreign_dir";
        result.error = "Foreign directory not found";
        return result;
    }
    return scan_names(ref_files, foreign_files);
}

}  // namespace audioswitch::pairing

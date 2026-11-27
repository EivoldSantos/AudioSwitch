#include "io_utf8.hpp"

#include <cstring>
#include <cwctype>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace audioswitch::io {

std::wstring wide(const std::string &utf8) {
#ifdef _WIN32
    if (utf8.empty()) return {};
    int count = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, nullptr, 0);
    std::wstring out(count > 1 ? static_cast<size_t>(count - 1) : 0, L'\0');
    if (count > 1) MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, out.data(), count);
    return out;
#else
    (void)utf8;
    return {};
#endif
}

std::string utf8(const std::wstring &wide_text) {
#ifdef _WIN32
    if (wide_text.empty()) return {};
    int bytes = WideCharToMultiByte(CP_UTF8, 0, wide_text.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (bytes <= 1) return {};
    std::string out(static_cast<size_t>(bytes - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide_text.c_str(), -1, out.data(), bytes, nullptr, nullptr);
    return out;
#else
    (void)wide_text;
    return {};
#endif
}

std::string join(const std::string &dir, const std::string &name) {
    if (dir.empty()) return name;
    const char last = dir.back();
    if (last == '\\' || last == '/') return dir + name;
#ifdef _WIN32
    return dir + "\\" + name;
#else
    return dir + "/" + name;
#endif
}

std::string temp_dir() {
#ifdef _WIN32
    wchar_t buf[MAX_PATH];
    const DWORD n = GetTempPathW(MAX_PATH, buf);
    if (!n) return {};
    std::wstring wide_text(buf, n);
    while (!wide_text.empty() && (wide_text.back() == L'\\' || wide_text.back() == L'/')) {
        wide_text.pop_back();
    }
    return utf8(wide_text);
#else
    return "/tmp";
#endif
}

std::string long_path(const std::string &utf8) {
#ifdef _WIN32
    if (utf8.size() >= 2 && utf8[0] == '\\' && utf8[1] == '\\') return utf8;
    if (utf8.size() >= 4 && utf8.compare(0, 4, "\\\\?\\") == 0) return utf8;
    std::string normalized = utf8;
    for (char &ch : normalized) {
        if (ch == '/') ch = '\\';
    }
    if (normalized.size() >= 248) return std::string("\\\\?\\") + normalized;
    return normalized;
#else
    return utf8;
#endif
}

FILE *open_utf8(const std::string &path, const char *mode) {
#ifdef _WIN32
    const auto wpath = wide(long_path(path));
    std::wstring wmode;
    for (const char *p = mode; p && *p; ++p) wmode.push_back(static_cast<wchar_t>(*p));
    return _wfopen(wpath.c_str(), wmode.c_str());
#else
    return std::fopen(path.c_str(), mode);
#endif
}

bool write_file(const std::string &path, const void *data, size_t size, std::string &error) {
    FILE *file = open_utf8(path, "wb");
    if (!file) {
        error = "Cannot write " + path;
        return false;
    }
    const size_t wrote = size ? std::fwrite(data, 1, size, file) : 0;
    const bool ok = wrote == size && std::fflush(file) == 0;
    std::fclose(file);
    if (!ok) error = "Cannot write " + path;
    return ok;
}

bool append_file(const std::string &path, const void *data, size_t size, std::string &error) {
    FILE *file = open_utf8(path, "ab");
    if (!file) {
        error = "Cannot append " + path;
        return false;
    }
    const size_t wrote = size ? std::fwrite(data, 1, size, file) : 0;
    const bool ok = wrote == size && std::fflush(file) == 0;
    std::fclose(file);
    if (!ok) error = "Cannot append " + path;
    return ok;
}

uint64_t file_size(const std::string &path) {
#ifdef _WIN32
    const auto wpath = wide(long_path(path));
    WIN32_FILE_ATTRIBUTE_DATA info;
    if (!GetFileAttributesExW(wpath.c_str(), GetFileExInfoStandard, &info)) return 0;
    return (static_cast<uint64_t>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
#else
    FILE *file = open_utf8(path, "rb");
    if (!file) return 0;
    std::fseek(file, 0, SEEK_END);
    const long size = std::ftell(file);
    std::fclose(file);
    return size > 0 ? static_cast<uint64_t>(size) : 0;
#endif
}

bool read_file(const std::string &path, std::string &out, std::string &error) {
    FILE *file = open_utf8(path, "rb");
    if (!file) {
        error = "Cannot read " + path;
        return false;
    }
    std::fseek(file, 0, SEEK_END);
    const long size = std::ftell(file);
    std::fseek(file, 0, SEEK_SET);
    if (size < 0) {
        std::fclose(file);
        error = "Cannot read " + path;
        return false;
    }
    out.assign(static_cast<size_t>(size), '\0');
    const size_t got = size ? std::fread(out.data(), 1, static_cast<size_t>(size), file) : 0;
    std::fclose(file);
    if (got != static_cast<size_t>(size)) {
        error = "Cannot read " + path;
        return false;
    }
    return true;
}

bool remove_path(const std::string &path) {
#ifdef _WIN32
    const auto wpath = wide(long_path(path));
    return DeleteFileW(wpath.c_str()) != 0 || GetLastError() == ERROR_FILE_NOT_FOUND;
#else
    return std::remove(path.c_str()) == 0;
#endif
}

#ifdef _WIN32
bool remove_tree_wide(const std::wstring &dir) {
    std::wstring glob = dir + L"\\*";
    WIN32_FIND_DATAW data;
    HANDLE find = FindFirstFileW(glob.c_str(), &data);
    if (find == INVALID_HANDLE_VALUE) return RemoveDirectoryW(dir.c_str()) != 0;
    do {
        if (wcscmp(data.cFileName, L".") == 0 || wcscmp(data.cFileName, L"..") == 0) continue;
        std::wstring child = dir + L"\\" + data.cFileName;
        if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if ((data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0) remove_tree_wide(child);
        } else {
            DeleteFileW(child.c_str());
        }
    } while (FindNextFileW(find, &data));
    FindClose(find);
    return RemoveDirectoryW(dir.c_str()) != 0;
}
#endif

bool remove_tree(const std::string &path) {
#ifdef _WIN32
    const auto wpath = wide(long_path(path));
    if (wpath.empty()) return false;
    const DWORD attr = GetFileAttributesW(wpath.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES) return true;
    if (attr & FILE_ATTRIBUTE_REPARSE_POINT) return RemoveDirectoryW(wpath.c_str()) != 0;
    return remove_tree_wide(wpath);
#else
    (void)path;
    return true;
#endif
}

bool exists(const std::string &path) {
#ifdef _WIN32
    const auto wpath = wide(long_path(path));
    return GetFileAttributesW(wpath.c_str()) != INVALID_FILE_ATTRIBUTES;
#else
    FILE *file = open_utf8(path, "rb");
    if (!file) return false;
    std::fclose(file);
    return true;
#endif
}

bool ensure_dirs(const std::string &path, std::string &error) {
#ifdef _WIN32
    std::wstring wide_path = wide(long_path(path));
    if (wide_path.empty()) {
        error = "Invalid path";
        return false;
    }
    for (size_t i = 0; i < wide_path.size(); ++i) {
        if ((wide_path[i] == L'\\' || wide_path[i] == L'/') && i > 0) {
            if (i == 2 && iswalpha(wide_path[0]) && wide_path[1] == L':') continue;
            if (i == 0) continue;
            const wchar_t saved = wide_path[i];
            wide_path[i] = 0;
            if (!CreateDirectoryW(wide_path.c_str(), nullptr)) {
                const DWORD code = GetLastError();
                if (code != ERROR_ALREADY_EXISTS) {
                    error = "Cannot create directory (error " + std::to_string(code) + ")";
                    wide_path[i] = saved;
                    return false;
                }
            }
            wide_path[i] = saved;
        }
    }
    if (!CreateDirectoryW(wide_path.c_str(), nullptr)) {
        const DWORD code = GetLastError();
        if (code != ERROR_ALREADY_EXISTS) {
            error = "Cannot create directory (error " + std::to_string(code) + ")";
            return false;
        }
    }
    return true;
#else
    (void)path;
    (void)error;
    return true;
#endif
}

}  // namespace audioswitch::io

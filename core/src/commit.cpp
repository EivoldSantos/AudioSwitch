#include "commit.hpp"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <filesystem>
#include <system_error>
#endif

namespace audioswitch::mux {

std::string staging_path(const std::string &destination) {
    const auto dot = destination.find_last_of('.');
    const auto slash = destination.find_last_of("\\/");
    if (dot != std::string::npos && (slash == std::string::npos || dot > slash)) {
        return destination.substr(0, dot) + ".as-tmp" + destination.substr(dot);
    }
    return destination + ".as-tmp";
}

#ifdef _WIN32
static std::wstring wide(const std::string &utf8) {
    if (utf8.empty()) return L"";
    int count = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, nullptr, 0);
    if (count <= 1) return L"";
    std::wstring out(static_cast<size_t>(count - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, out.data(), count);
    return out;
}

static std::string last_error_text() {
    const DWORD code = GetLastError();
    wchar_t *buffer = nullptr;
    const DWORD n = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                                   nullptr, code, 0, reinterpret_cast<LPWSTR>(&buffer), 0, nullptr);
    std::string text = "Windows error " + std::to_string(code);
    if (n && buffer) {
        std::wstring wide_text(buffer, n);
        LocalFree(buffer);
        while (!wide_text.empty() && (wide_text.back() == L'\r' || wide_text.back() == L'\n' || wide_text.back() == L' ')) {
            wide_text.pop_back();
        }
        int bytes = WideCharToMultiByte(CP_UTF8, 0, wide_text.c_str(), -1, nullptr, 0, nullptr, nullptr);
        if (bytes > 1) {
            text.assign(static_cast<size_t>(bytes - 1), '\0');
            WideCharToMultiByte(CP_UTF8, 0, wide_text.c_str(), -1, text.data(), bytes, nullptr, nullptr);
        }
    }
    return text;
}

static DWORD attributes(const std::string &path) {
    return GetFileAttributesW(wide(path).c_str());
}
#endif

bool remove_file(const std::string &path) {
    if (path.empty()) return true;
#ifdef _WIN32
    if (DeleteFileW(wide(path).c_str())) return true;
    return GetLastError() == ERROR_FILE_NOT_FOUND;
#else
    namespace fs = std::filesystem;
    std::error_code status;
    fs::remove(path, status);
    return !status || !fs::exists(path);
#endif
}

bool file_exists(const std::string &path) {
    if (path.empty()) return false;
#ifdef _WIN32
    const DWORD attr = attributes(path);
    return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
#else
    namespace fs = std::filesystem;
    std::error_code status;
    return fs::is_regular_file(path, status);
#endif
}

PublishResult publish(const PublishRequest &request) {
    PublishResult result;
    result.destination = request.destination;
    if (request.staging.empty() || request.destination.empty()) {
        result.error_code = "invalid_path";
        result.error = "Staging and destination paths are required";
        return result;
    }

#ifdef _WIN32
    const DWORD staging_attr = attributes(request.staging);
    if (staging_attr == INVALID_FILE_ATTRIBUTES || (staging_attr & FILE_ATTRIBUTE_DIRECTORY)) {
        result.error_code = "staging_missing";
        result.error = "Staging file was not found";
        return result;
    }
    const DWORD dest_attr = attributes(request.destination);
    const bool exists = dest_attr != INVALID_FILE_ATTRIBUTES;
    if (exists && !request.overwrite) {
        result.error_code = "output_exists";
        result.error = "Output already exists";
        return result;
    }
    DWORD flags = MOVEFILE_COPY_ALLOWED | MOVEFILE_WRITE_THROUGH;
    if (request.overwrite) flags |= MOVEFILE_REPLACE_EXISTING;
    if (!MoveFileExW(wide(request.staging).c_str(), wide(request.destination).c_str(), flags)) {
        const DWORD code = GetLastError();
        if (code == ERROR_SHARING_VIOLATION || code == ERROR_LOCK_VIOLATION || code == ERROR_ACCESS_DENIED) {
            result.error_code = "output_blocked";
        } else if (code == ERROR_ALREADY_EXISTS) {
            result.error_code = "output_exists";
        } else {
            result.error_code = "publish_failed";
        }
        result.error = last_error_text();
        return result;
    }
#else
    namespace fs = std::filesystem;
    std::error_code status;
    if (!fs::is_regular_file(request.staging, status)) {
        result.error_code = "staging_missing";
        result.error = "Staging file was not found";
        return result;
    }
    const bool exists = fs::exists(request.destination, status);
    if (exists && !request.overwrite) {
        result.error_code = "output_exists";
        result.error = "Output already exists";
        return result;
    }
    if (exists && request.overwrite) {
        fs::remove(request.destination, status);
        if (status) {
            result.error_code = "publish_failed";
            result.error = status.message();
            return result;
        }
    }
    fs::rename(request.staging, request.destination, status);
    if (status) {
        result.error_code = "publish_failed";
        result.error = status.message();
        return result;
    }
#endif
    result.ok = true;
    return result;
}

}  // namespace audioswitch::mux

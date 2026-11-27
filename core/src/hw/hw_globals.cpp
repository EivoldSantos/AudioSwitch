#include "hw_types.hpp"

#include "io_utf8.hpp"

#include <cstdlib>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace audioswitch::hw {

std::string app_version() { return "0.1.0"; }

std::string ffmpeg_revision() { return "17de9f85972c89b5dd81378bea7b80b67b3af7f0"; }

std::string cache_path() {
#ifdef _WIN32
    wchar_t appdata[MAX_PATH]{};
    DWORD n = GetEnvironmentVariableW(L"APPDATA", appdata, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return "hw-caps.json";
    const std::string root = audioswitch::io::utf8(std::wstring(appdata, n));
    const std::string dir = audioswitch::io::join(root, "org.audioswitch.desktop");
    std::string error;
    audioswitch::io::ensure_dirs(dir, error);
    return audioswitch::io::join(dir, "hw-caps.json");
#else
    return "hw-caps.json";
#endif
}

}  // namespace audioswitch::hw

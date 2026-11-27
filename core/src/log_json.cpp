#include "log_json.hpp"

#include "io_utf8.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <deque>
#include <map>
#include <mutex>
#include <thread>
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

namespace audioswitch::diag {
namespace {

constexpr uint64_t kRotateBytes = 8ull * 1024 * 1024;
constexpr size_t kMaxQueue = 4096;

struct Item {
    std::string path;
    std::string line;
};

std::mutex g_lock;
std::mutex g_queue_lock;
std::mutex g_io_lock;
std::condition_variable g_wake;
std::deque<Item> g_queue;
std::thread g_worker;
bool g_running = false;
bool g_opened = false;
std::string g_root;
Level g_min = Level::Info;
int g_retention_days = 30;
int g_next_job = 1;
int g_next_batch = 1;
std::map<std::string, std::string> g_jobs;

std::string pad4(int value) {
    char buf[8];
    std::snprintf(buf, sizeof(buf), "%04d", value);
    return buf;
}

std::string iso_now() {
#ifdef _WIN32
    SYSTEMTIME st;
    GetSystemTime(&st);
    char buf[40];
    std::snprintf(buf, sizeof(buf), "%04u-%02u-%02uT%02u:%02u:%02u.%03uZ", st.wYear, st.wMonth, st.wDay, st.wHour,
                  st.wMinute, st.wSecond, st.wMilliseconds);
#else
    const auto now = std::chrono::system_clock::now();
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000;
    const std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::tm utc{};
    gmtime_r(&t, &utc);
    char buf[40];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ", utc.tm_year + 1900, utc.tm_mon + 1,
                  utc.tm_mday, utc.tm_hour, utc.tm_min, utc.tm_sec, static_cast<int>(ms));
#endif
    return buf;
}

bool sensitive_key(const std::string &key) {
    std::string lower = key;
    for (char &ch : lower) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return lower.find("password") != std::string::npos || lower.find("secret") != std::string::npos ||
           lower.find("token") != std::string::npos || lower.find("authorization") != std::string::npos ||
           lower.find("cookie") != std::string::npos || lower.find("credential") != std::string::npos;
}

json redact(json value) {
    if (value.is_object()) {
        json out = json::object();
        for (auto it = value.begin(); it != value.end(); ++it) {
            out[it.key()] = sensitive_key(it.key()) ? json("[redacted]") : redact(*it);
        }
        return out;
    }
    if (value.is_array()) {
        for (auto &item : value) item = redact(item);
    }
    return value;
}

std::string state_path() { return io::join(g_root, "state.json"); }
std::string app_path() { return io::join(g_root, "aplicacao.jsonl"); }

void save_state() {
    json body = {{"schemaVersion", 1}, {"nextJob", g_next_job}, {"nextBatch", g_next_batch}, {"jobs", json::object()}};
    for (const auto &item : g_jobs) body["jobs"][item.first] = item.second;
    const auto text = body.dump(2);
    std::string error;
    io::write_file(state_path(), text.data(), text.size(), error);
}

void load_state() {
    std::string text;
    std::string error;
    if (!io::read_file(state_path(), text, error) || text.empty()) return;
    try {
        json body = json::parse(text);
        g_next_job = std::max(1, body.value("nextJob", 1));
        g_next_batch = std::max(1, body.value("nextBatch", 1));
        if (body.contains("jobs") && body["jobs"].is_object()) {
            for (auto it = body["jobs"].begin(); it != body["jobs"].end(); ++it) {
                if (it.value().is_string()) g_jobs[it.key()] = it.value().get<std::string>();
            }
        }
    } catch (...) {
    }
}

void rotate_if_needed(const std::string &path) {
    if (path != app_path()) return;
    if (io::file_size(path) < kRotateBytes) return;
    const auto stamp = iso_now();
    std::string safe;
    for (char ch : stamp) safe.push_back((ch == ':' || ch == '.') ? '-' : ch);
    const std::string dest = io::join(g_root, "aplicacao-" + safe + ".jsonl");
#ifdef _WIN32
    MoveFileExW(io::wide(io::long_path(path)).c_str(), io::wide(io::long_path(dest)).c_str(),
                MOVEFILE_REPLACE_EXISTING);
#else
    std::rename(path.c_str(), dest.c_str());
#endif
}

void write_line(const Item &item) {
    std::lock_guard<std::mutex> io(g_io_lock);
    rotate_if_needed(item.path);
    std::string line = item.line;
    line.push_back('\n');
    std::string error;
    io::append_file(item.path, line.data(), line.size(), error);
}

void enqueue(std::string path, std::string line) {
    std::unique_lock<std::mutex> lock(g_queue_lock);
    if (!g_running) {
        lock.unlock();
        write_line({std::move(path), std::move(line)});
        return;
    }
    if (g_queue.size() >= kMaxQueue) g_queue.pop_front();
    g_queue.push_back({std::move(path), std::move(line)});
    g_wake.notify_one();
}

void worker() {
    for (;;) {
        Item item;
        {
            std::unique_lock<std::mutex> lock(g_queue_lock);
            g_wake.wait(lock, [] { return !g_queue.empty() || !g_running; });
            if (g_queue.empty() && !g_running) return;
            item = std::move(g_queue.front());
            g_queue.pop_front();
        }
        write_line(item);
    }
}

void prune_old() {
    if (g_retention_days <= 0 || g_root.empty()) return;
#ifdef _WIN32
    const auto now = std::chrono::system_clock::now();
    const auto limit = now - std::chrono::hours(24 * g_retention_days);
    auto visit = [&](const std::string &dir, auto &&self) -> void {
        const auto wdir = io::wide(io::long_path(dir));
        WIN32_FIND_DATAW data;
        HANDLE find = FindFirstFileW((wdir + L"\\*").c_str(), &data);
        if (find == INVALID_HANDLE_VALUE) return;
        do {
            if (wcscmp(data.cFileName, L".") == 0 || wcscmp(data.cFileName, L"..") == 0) continue;
            const std::string name = io::utf8(data.cFileName);
            const std::string child = io::join(dir, name);
            if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                self(child, self);
                continue;
            }
            FILETIME ft = data.ftLastWriteTime;
            ULARGE_INTEGER ticks;
            ticks.LowPart = ft.dwLowDateTime;
            ticks.HighPart = ft.dwHighDateTime;
            const uint64_t unix_100ns = ticks.QuadPart > 116444736000000000ull ? ticks.QuadPart - 116444736000000000ull : 0;
            const auto written = std::chrono::system_clock::time_point(std::chrono::duration_cast<std::chrono::system_clock::duration>(
                std::chrono::duration<uint64_t, std::ratio<1, 10000000>>(unix_100ns)));
            if (written < limit && name != "state.json") io::remove_path(child);
        } while (FindNextFileW(find, &data));
        FindClose(find);
    };
    visit(g_root, visit);
#endif
}

std::string resolve_path(const std::string &job_id, const std::string &batch_id) {
    if (job_id.empty()) return app_path();
    auto found = g_jobs.find(job_id);
    if (found != g_jobs.end()) return io::join(g_root, found->second);
    std::string relative;
    if (!batch_id.empty()) {
        relative = io::join(batch_id, "job_" + pad4(g_next_job) + ".jsonl");
    } else {
        relative = io::join("individuais", "job_" + pad4(g_next_job) + ".jsonl");
    }
    ++g_next_job;
    g_jobs[job_id] = relative;
    save_state();
    std::string dir_error;
    const auto slash = relative.find_last_of("\\/");
    if (slash != std::string::npos) io::ensure_dirs(io::join(g_root, relative.substr(0, slash)), dir_error);
    return io::join(g_root, relative);
}

}  // namespace

Level parse_level(const std::string &text) {
    std::string lower = text;
    for (char &ch : lower) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    if (lower == "DEBUG") return Level::Debug;
    if (lower == "WARNING" || lower == "WARN") return Level::Warning;
    if (lower == "ERROR") return Level::Error;
    if (lower == "CRITICAL" || lower == "FATAL") return Level::Critical;
    return Level::Info;
}

const char *level_name(Level level) {
    switch (level) {
        case Level::Debug:
            return "DEBUG";
        case Level::Warning:
            return "WARNING";
        case Level::Error:
            return "ERROR";
        case Level::Critical:
            return "CRITICAL";
        default:
            return "INFO";
    }
}

bool open(const OpenRequest &request, std::string &error) {
    std::lock_guard<std::mutex> lock(g_lock);
    if (request.root.empty()) {
        error = "Log root is empty";
        return false;
    }
    if (!io::ensure_dirs(request.root, error)) return false;
    if (!io::ensure_dirs(io::join(request.root, "individuais"), error)) return false;
    g_root = request.root;
    g_min = parse_level(request.min_level);
    g_retention_days = request.retention_days > 0 ? request.retention_days : 30;
    g_jobs.clear();
    g_next_job = 1;
    g_next_batch = 1;
    load_state();
    prune_old();
    g_opened = true;
    if (!g_running) {
        g_running = true;
        g_worker = std::thread(worker);
    }
    static bool atexit_registered = false;
    if (!atexit_registered) {
        atexit_registered = true;
        std::atexit([] { close(); });
    }
    return true;
}

void configure(const std::string &min_level, int retention_days) {
    std::lock_guard<std::mutex> lock(g_lock);
    if (!min_level.empty()) g_min = parse_level(min_level);
    if (retention_days > 0) g_retention_days = retention_days;
}

void close() {
    static std::mutex close_lock;
    std::lock_guard<std::mutex> closer(close_lock);
    {
        std::lock_guard<std::mutex> lock(g_queue_lock);
        g_running = false;
        g_wake.notify_all();
    }
    if (g_worker.joinable()) g_worker.join();
    std::lock_guard<std::mutex> lock(g_lock);
    g_opened = false;
}

void flush() {
    for (;;) {
        Item item;
        {
            std::lock_guard<std::mutex> lock(g_queue_lock);
            if (g_queue.empty()) break;
            item = std::move(g_queue.front());
            g_queue.pop_front();
        }
        write_line(item);
    }
}

std::string bind_batch() {
    std::lock_guard<std::mutex> lock(g_lock);
    if (!g_opened) return {};
    const std::string id = "lote_" + pad4(g_next_batch);
    ++g_next_batch;
    std::string error;
    io::ensure_dirs(io::join(g_root, id), error);
    save_state();
    return id;
}

std::string bind_job(const std::string &job_id, const std::string &batch_id) {
    std::lock_guard<std::mutex> lock(g_lock);
    if (!g_opened || job_id.empty()) return {};
    return resolve_path(job_id, batch_id);
}

void emit(Level level, const char *operation, const char *stage, const std::string &message, const json &extra,
          const std::string &job_id, const std::string &batch_id) {
    std::string path;
    std::string app_mirror;
    std::string batch_mirror;
    {
        std::lock_guard<std::mutex> lock(g_lock);
        if (!g_opened || level < g_min) return;
        path = resolve_path(job_id, batch_id);
        if (level >= Level::Warning && !job_id.empty()) app_mirror = app_path();
        if (!batch_id.empty() && level >= Level::Info) {
            batch_mirror = io::join(io::join(g_root, batch_id), "resumo.jsonl");
        }
    }
    json body = {{"schemaVersion", 1},
                 {"ts", iso_now()},
                 {"level", level_name(level)},
                 {"operation", operation ? operation : ""},
                 {"stage", stage ? stage : ""},
                 {"message", message}};
    if (!job_id.empty()) body["jobId"] = job_id;
    if (!batch_id.empty()) body["batchId"] = batch_id;
    json payload = redact(extra);
    if (payload.is_object()) {
        for (auto it = payload.begin(); it != payload.end(); ++it) {
            if (!body.contains(it.key())) body[it.key()] = *it;
        }
    }
    const auto line = body.dump();
    enqueue(std::move(path), line);
    if (!app_mirror.empty()) {
        json copy = body;
        copy["mirrored"] = true;
        enqueue(std::move(app_mirror), copy.dump());
    }
    if (!batch_mirror.empty()) enqueue(std::move(batch_mirror), line);
}

void ffmpeg(const char *api, int code, const std::string &message, const std::string &path, const std::string &job_id) {
    json extra = {{"ffmpeg", {{"api", api ? api : ""}, {"code", code}, {"error", message}, {"path", path}}}};
    emit(code < 0 ? Level::Error : Level::Debug, "ffmpeg", api ? api : "", message, extra, job_id, {});
}

}  // namespace audioswitch::diag

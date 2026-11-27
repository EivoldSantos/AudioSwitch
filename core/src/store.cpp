#include "store.hpp"

#include "io_utf8.hpp"

#include <cstdint>
#include <cstdio>
#include <map>
#include <mutex>
#include <set>

#include "sqlite3.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace audioswitch::store {
namespace {

std::mutex g_lock;
sqlite3 *g_db = nullptr;
std::string g_path;
std::mutex g_cmd_lock;
std::map<std::string, std::string> g_commands;
std::set<std::string> g_deleted;

struct Stmt {
    sqlite3_stmt *stmt = nullptr;
    ~Stmt() {
        if (stmt) sqlite3_finalize(stmt);
    }
    sqlite3_stmt *get() const { return stmt; }
};

bool is_deleted(const std::string &id) {
    std::lock_guard<std::mutex> lock(g_cmd_lock);
    return g_deleted.count(id) != 0;
}

bool exec(const char *sql, std::string &error) {
    char *message = nullptr;
    const int status = sqlite3_exec(g_db, sql, nullptr, nullptr, &message);
    if (status != SQLITE_OK) {
        error = message ? message : "sqlite error";
        sqlite3_free(message);
        return false;
    }
    return true;
}

std::string column_text(sqlite3_stmt *stmt, int col) {
    const auto *value = reinterpret_cast<const char *>(sqlite3_column_text(stmt, col));
    return value ? std::string(value) : std::string();
}

void fill_row(sqlite3_stmt *stmt, JobRow &row) {
    row.id = column_text(stmt, 0);
    row.status = column_text(stmt, 1);
    row.stage = column_text(stmt, 2);
    row.attempt = sqlite3_column_int(stmt, 3);
    row.config = column_text(stmt, 4);
    row.checkpoint = column_text(stmt, 5);
    row.output = column_text(stmt, 6);
    row.error = column_text(stmt, 7);
    row.created_at = sqlite3_column_int64(stmt, 8);
    row.updated_at = sqlite3_column_int64(stmt, 9);
}

const char *kSelect =
    "SELECT id,status,stage,attempt,config,checkpoint,output,error,created_at,updated_at FROM jobs";

bool file_nonempty(const std::string &path) {
    if (path.empty() || !io::exists(path)) return false;
#ifdef _WIN32
    const auto wpath = io::wide(io::long_path(path));
    WIN32_FILE_ATTRIBUTE_DATA info;
    if (!GetFileAttributesExW(wpath.c_str(), GetFileExInfoStandard, &info)) return false;
    const uint64_t size = (static_cast<uint64_t>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
    return size > 0;
#else
    FILE *file = io::open_utf8(path, "rb");
    if (!file) return false;
    const int next = std::fgetc(file);
    std::fclose(file);
    return next != EOF;
#endif
}

bool has_published_marker(const std::string &checkpoint, const std::string &output) {
    if (checkpoint.empty()) return false;
    try {
        json body = json::parse(checkpoint);
        if (!body.is_object() || body.value("published", false) != true) return false;
        const auto path = body.value("publishedPath", output);
        return file_nonempty(path.empty() ? output : path);
    } catch (...) {
        return false;
    }
}

std::string work_dir_of(const JobRow &row) {
    json config = json::object();
    if (!row.config.empty()) {
        try {
            config = json::parse(row.config);
        } catch (...) {
        }
    }
    std::string work = config.value("workDir", std::string());
    if (!work.empty()) {
        const char last = work.back();
        if (last != '\\' && last != '/') work += "\\";
        return work + row.id;
    }
    const std::string output = row.output.empty() ? config.value("output", std::string()) : row.output;
    const auto slash = output.find_last_of("\\/");
    const std::string dir = slash == std::string::npos ? std::string(".") : output.substr(0, slash);
    return dir + "\\.audioswitch-work\\" + row.id;
}

void close_unlocked() {
    if (g_db) {
        sqlite3_close(g_db);
        g_db = nullptr;
    }
    g_path.clear();
}

}  // namespace

OpenResult open(const std::string &path) {
    std::lock_guard<std::mutex> lock(g_lock);
    OpenResult result;
    result.path = path;
    if (g_db && g_path == path) {
        result.ok = true;
        return result;
    }
    if (g_db) close_unlocked();
    sqlite3 *db = nullptr;
    if (sqlite3_open(path.c_str(), &db) != SQLITE_OK) {
        result.error = db ? sqlite3_errmsg(db) : "Cannot open sqlite";
        if (db) sqlite3_close(db);
        return result;
    }
    sqlite3_busy_timeout(db, 5000);
    g_db = db;
    std::string error;
    if (!exec("PRAGMA journal_mode=WAL;", error)) {
        close_unlocked();
        result.error = error;
        return result;
    }
    if (!exec("CREATE TABLE IF NOT EXISTS jobs ("
              "id TEXT PRIMARY KEY, status TEXT NOT NULL, stage TEXT, attempt INTEGER DEFAULT 1, "
              "config TEXT NOT NULL, checkpoint TEXT, output TEXT, error TEXT, "
              "created_at INTEGER, updated_at INTEGER);",
              error)) {
        close_unlocked();
        result.error = error;
        return result;
    }
    g_path = path;
    result.recovered = recover_interrupted();
    result.ok = true;
    return result;
}

void close() {
    std::lock_guard<std::mutex> lock(g_lock);
    close_unlocked();
}

bool upsert(const JobRow &row, std::string &error) {
    if (is_deleted(row.id)) return true;
    std::lock_guard<std::mutex> lock(g_lock);
    if (!g_db) {
        error = "Store is closed";
        return false;
    }
    Stmt stmt;
    const char *sql =
        "INSERT INTO jobs(id,status,stage,attempt,config,checkpoint,output,error,created_at,updated_at) "
        "VALUES(?,?,?,?,?,?,?,?,strftime('%s','now'),strftime('%s','now')) "
        "ON CONFLICT(id) DO UPDATE SET status=excluded.status, stage=excluded.stage, attempt=excluded.attempt, "
        "config=excluded.config, checkpoint=excluded.checkpoint, output=excluded.output, error=excluded.error, "
        "updated_at=strftime('%s','now');";
    if (sqlite3_prepare_v2(g_db, sql, -1, &stmt.stmt, nullptr) != SQLITE_OK) {
        error = sqlite3_errmsg(g_db);
        return false;
    }
    sqlite3_bind_text(stmt.get(), 1, row.id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt.get(), 2, row.status.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt.get(), 3, row.stage.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt.get(), 4, row.attempt);
    sqlite3_bind_text(stmt.get(), 5, row.config.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt.get(), 6, row.checkpoint.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt.get(), 7, row.output.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt.get(), 8, row.error.c_str(), -1, SQLITE_TRANSIENT);
    const int status = sqlite3_step(stmt.get());
    if (status != SQLITE_DONE) {
        error = sqlite3_errmsg(g_db);
        return false;
    }
    return true;
}

bool load(const std::string &id, JobRow &row) {
    std::lock_guard<std::mutex> lock(g_lock);
    if (!g_db) return false;
    Stmt stmt;
    const std::string sql = std::string(kSelect) + " WHERE id=?;";
    if (sqlite3_prepare_v2(g_db, sql.c_str(), -1, &stmt.stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(stmt.get(), 1, id.c_str(), -1, SQLITE_TRANSIENT);
    if (sqlite3_step(stmt.get()) != SQLITE_ROW) return false;
    fill_row(stmt.get(), row);
    return true;
}

bool remove(const std::string &id, std::string &error) {
    {
        std::lock_guard<std::mutex> lock(g_cmd_lock);
        g_deleted.insert(id);
        g_commands[id] = "cancel";
    }
    std::lock_guard<std::mutex> lock(g_lock);
    if (!g_db) {
        error = "Store is closed";
        return false;
    }
    Stmt stmt;
    if (sqlite3_prepare_v2(g_db, "DELETE FROM jobs WHERE id=?;", -1, &stmt.stmt, nullptr) != SQLITE_OK) {
        error = sqlite3_errmsg(g_db);
        return false;
    }
    sqlite3_bind_text(stmt.get(), 1, id.c_str(), -1, SQLITE_TRANSIENT);
    const int status = sqlite3_step(stmt.get());
    if (status != SQLITE_DONE) {
        error = sqlite3_errmsg(g_db);
        return false;
    }
    return true;
}

bool purge(std::string &error) {
    std::vector<std::string> ids;
    {
        std::lock_guard<std::mutex> lock(g_lock);
        if (!g_db) {
            error = "Store is closed";
            return false;
        }
        Stmt stmt;
        if (sqlite3_prepare_v2(g_db, "SELECT id FROM jobs;", -1, &stmt.stmt, nullptr) == SQLITE_OK) {
            while (sqlite3_step(stmt.get()) == SQLITE_ROW) ids.push_back(column_text(stmt.get(), 0));
        }
        if (!exec("DELETE FROM jobs;", error)) return false;
    }
    {
        std::lock_guard<std::mutex> lock(g_cmd_lock);
        for (const auto &id : ids) {
            g_deleted.insert(id);
            g_commands[id] = "cancel";
        }
    }
    return true;
}

std::vector<JobRow> list() {
    std::lock_guard<std::mutex> lock(g_lock);
    std::vector<JobRow> rows;
    if (!g_db) return rows;
    Stmt stmt;
    const std::string sql = std::string(kSelect) + " ORDER BY created_at;";
    if (sqlite3_prepare_v2(g_db, sql.c_str(), -1, &stmt.stmt, nullptr) != SQLITE_OK) return rows;
    while (sqlite3_step(stmt.get()) == SQLITE_ROW) {
        JobRow row;
        fill_row(stmt.get(), row);
        rows.push_back(std::move(row));
    }
    return rows;
}

std::vector<std::string> recover_interrupted() {
    std::vector<std::string> ids;
    if (!g_db) return ids;
    Stmt stmt;
    sqlite3_prepare_v2(g_db,
                       "SELECT id, output, status, checkpoint, config FROM jobs WHERE status IN "
                       "('analyzing','rendering','publishing','queued_render','cancelling');",
                       -1, &stmt.stmt, nullptr);
    struct Item {
        std::string id;
        std::string output;
        std::string status;
        std::string checkpoint;
        std::string config;
    };
    std::vector<Item> items;
    while (stmt.get() && sqlite3_step(stmt.get()) == SQLITE_ROW) {
        Item item;
        item.id = column_text(stmt.get(), 0);
        item.output = column_text(stmt.get(), 1);
        item.status = column_text(stmt.get(), 2);
        item.checkpoint = column_text(stmt.get(), 3);
        item.config = column_text(stmt.get(), 4);
        items.push_back(std::move(item));
    }
    for (const auto &item : items) {
        ids.push_back(item.id);
        const char *next = has_published_marker(item.checkpoint, item.output) ? "completed" : "interrupted";
        Stmt update;
        sqlite3_prepare_v2(g_db, "UPDATE jobs SET status=?, updated_at=strftime('%s','now') WHERE id=?;", -1,
                           &update.stmt, nullptr);
        if (!update.get()) continue;
        sqlite3_bind_text(update.get(), 1, next, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(update.get(), 2, item.id.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_step(update.get());
        JobRow row;
        row.id = item.id;
        row.output = item.output;
        row.config = item.config;
        io::remove_tree(work_dir_of(row));
    }
    Stmt terminals;
    sqlite3_prepare_v2(g_db,
                       "SELECT id, output, config FROM jobs WHERE status IN "
                       "('completed','failed','cancelled','skipped');",
                       -1, &terminals.stmt, nullptr);
    while (terminals.get() && sqlite3_step(terminals.get()) == SQLITE_ROW) {
        JobRow row;
        row.id = column_text(terminals.get(), 0);
        row.output = column_text(terminals.get(), 1);
        row.config = column_text(terminals.get(), 2);
        io::remove_tree(work_dir_of(row));
    }
    return ids;
}

bool claim_queued(const std::string &id, std::string &error) {
    std::lock_guard<std::mutex> lock(g_lock);
    if (!g_db) {
        error = "Store is closed";
        return false;
    }
    Stmt stmt;
    if (sqlite3_prepare_v2(g_db,
                           "UPDATE jobs SET status='analyzing', stage='prepare', "
                           "updated_at=strftime('%s','now') WHERE id=? AND status='queued';",
                           -1, &stmt.stmt, nullptr) != SQLITE_OK) {
        error = sqlite3_errmsg(g_db);
        return false;
    }
    sqlite3_bind_text(stmt.get(), 1, id.c_str(), -1, SQLITE_TRANSIENT);
    if (sqlite3_step(stmt.get()) != SQLITE_DONE) {
        error = sqlite3_errmsg(g_db);
        return false;
    }
    return sqlite3_changes(g_db) == 1;
}

void request_command(const std::string &id, const std::string &command) {
    std::lock_guard<std::mutex> lock(g_cmd_lock);
    g_commands[id] = command;
}

std::string take_command(const std::string &id) {
    std::lock_guard<std::mutex> lock(g_cmd_lock);
    const auto found = g_commands.find(id);
    if (found == g_commands.end()) return {};
    auto value = found->second;
    g_commands.erase(found);
    return value;
}

std::string peek_command(const std::string &id) {
    std::lock_guard<std::mutex> lock(g_cmd_lock);
    const auto found = g_commands.find(id);
    return found == g_commands.end() ? std::string() : found->second;
}

void clear_command(const std::string &id) {
    std::lock_guard<std::mutex> lock(g_cmd_lock);
    g_commands.erase(id);
}

void allow_write(const std::string &id) {
    std::lock_guard<std::mutex> lock(g_cmd_lock);
    g_deleted.erase(id);
    g_commands.erase(id);
}

json row_json(const JobRow &row) {
    json checkpoint = json::object();
    if (!row.checkpoint.empty()) {
        try {
            checkpoint = json::parse(row.checkpoint);
        } catch (...) {
        }
    }
    json config = json::object();
    if (!row.config.empty()) {
        try {
            config = json::parse(row.config);
        } catch (...) {
        }
    }
    return {{"id", row.id},
            {"status", row.status},
            {"stage", row.stage},
            {"attempt", row.attempt},
            {"output", row.output},
            {"error", row.error},
            {"createdAt", row.created_at},
            {"updatedAt", row.updated_at},
            {"checkpoint", std::move(checkpoint)},
            {"config", std::move(config)}};
}

}  // namespace audioswitch::store

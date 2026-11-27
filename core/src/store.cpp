#include "store.hpp"

#include <fstream>
#include <map>
#include <mutex>
#include <set>

#include "sqlite3.h"

namespace audioswitch::store {
namespace {

std::mutex g_lock;
sqlite3 *g_db = nullptr;
std::string g_path;
std::mutex g_cmd_lock;
std::map<std::string, std::string> g_commands;
std::set<std::string> g_deleted;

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

}  // namespace

OpenResult open(const std::string &path) {
    std::lock_guard<std::mutex> lock(g_lock);
    OpenResult result;
    result.path = path;
    if (g_db && g_path == path) {
        result.ok = true;
        return result;
    }
    if (g_db) {
        sqlite3_close(g_db);
        g_db = nullptr;
    }
    if (sqlite3_open(path.c_str(), &g_db) != SQLITE_OK) {
        result.error = g_db ? sqlite3_errmsg(g_db) : "Cannot open sqlite";
        if (g_db) {
            sqlite3_close(g_db);
            g_db = nullptr;
        }
        return result;
    }
    g_path = path;
    std::string error;
    if (!exec("CREATE TABLE IF NOT EXISTS jobs ("
              "id TEXT PRIMARY KEY, status TEXT NOT NULL, stage TEXT, attempt INTEGER DEFAULT 1, "
              "config TEXT NOT NULL, checkpoint TEXT, output TEXT, error TEXT, "
              "created_at INTEGER, updated_at INTEGER);",
              error)) {
        result.error = error;
        return result;
    }
    result.recovered = recover_interrupted();
    result.ok = true;
    return result;
}

void close() {
    std::lock_guard<std::mutex> lock(g_lock);
    if (g_db) {
        sqlite3_close(g_db);
        g_db = nullptr;
        g_path.clear();
    }
}

bool upsert(const JobRow &row, std::string &error) {
    if (is_deleted(row.id)) return true;
    std::lock_guard<std::mutex> lock(g_lock);
    if (!g_db) {
        error = "Store is closed";
        return false;
    }
    sqlite3_stmt *stmt = nullptr;
    const char *sql =
        "INSERT INTO jobs(id,status,stage,attempt,config,checkpoint,output,error,created_at,updated_at) "
        "VALUES(?,?,?,?,?,?,?,?,strftime('%s','now'),strftime('%s','now')) "
        "ON CONFLICT(id) DO UPDATE SET status=excluded.status, stage=excluded.stage, attempt=excluded.attempt, "
        "config=excluded.config, checkpoint=excluded.checkpoint, output=excluded.output, error=excluded.error, "
        "updated_at=strftime('%s','now');";
    if (sqlite3_prepare_v2(g_db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        error = sqlite3_errmsg(g_db);
        return false;
    }
    sqlite3_bind_text(stmt, 1, row.id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, row.status.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, row.stage.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 4, row.attempt);
    sqlite3_bind_text(stmt, 5, row.config.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 6, row.checkpoint.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 7, row.output.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 8, row.error.c_str(), -1, SQLITE_TRANSIENT);
    const int status = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (status != SQLITE_DONE) {
        error = sqlite3_errmsg(g_db);
        return false;
    }
    return true;
}

bool load(const std::string &id, JobRow &row) {
    std::lock_guard<std::mutex> lock(g_lock);
    if (!g_db) return false;
    sqlite3_stmt *stmt = nullptr;
    if (sqlite3_prepare_v2(g_db, "SELECT id,status,stage,attempt,config,checkpoint,output,error FROM jobs WHERE id=?;",
                           -1, &stmt, nullptr) != SQLITE_OK) {
        return false;
    }
    sqlite3_bind_text(stmt, 1, id.c_str(), -1, SQLITE_TRANSIENT);
    if (sqlite3_step(stmt) != SQLITE_ROW) {
        sqlite3_finalize(stmt);
        return false;
    }
    auto text = [](sqlite3_stmt *s, int col) {
        const auto *value = reinterpret_cast<const char *>(sqlite3_column_text(s, col));
        return value ? std::string(value) : std::string();
    };
    row.id = text(stmt, 0);
    row.status = text(stmt, 1);
    row.stage = text(stmt, 2);
    row.attempt = sqlite3_column_int(stmt, 3);
    row.config = text(stmt, 4);
    row.checkpoint = text(stmt, 5);
    row.output = text(stmt, 6);
    row.error = text(stmt, 7);
    sqlite3_finalize(stmt);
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
    sqlite3_stmt *stmt = nullptr;
    if (sqlite3_prepare_v2(g_db, "DELETE FROM jobs WHERE id=?;", -1, &stmt, nullptr) != SQLITE_OK) {
        error = sqlite3_errmsg(g_db);
        return false;
    }
    sqlite3_bind_text(stmt, 1, id.c_str(), -1, SQLITE_TRANSIENT);
    const int status = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (status != SQLITE_DONE) {
        error = sqlite3_errmsg(g_db);
        return false;
    }
    return true;
}

std::vector<JobRow> list() {
    std::lock_guard<std::mutex> lock(g_lock);
    std::vector<JobRow> rows;
    if (!g_db) return rows;
    sqlite3_stmt *stmt = nullptr;
    if (sqlite3_prepare_v2(g_db, "SELECT id,status,stage,attempt,config,checkpoint,output,error FROM jobs ORDER BY created_at;",
                           -1, &stmt, nullptr) != SQLITE_OK) {
        return rows;
    }
    auto text = [](sqlite3_stmt *s, int col) {
        const auto *value = reinterpret_cast<const char *>(sqlite3_column_text(s, col));
        return value ? std::string(value) : std::string();
    };
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        JobRow row;
        row.id = text(stmt, 0);
        row.status = text(stmt, 1);
        row.stage = text(stmt, 2);
        row.attempt = sqlite3_column_int(stmt, 3);
        row.config = text(stmt, 4);
        row.checkpoint = text(stmt, 5);
        row.output = text(stmt, 6);
        row.error = text(stmt, 7);
        rows.push_back(std::move(row));
    }
    sqlite3_finalize(stmt);
    return rows;
}

std::vector<std::string> recover_interrupted() {
    std::vector<std::string> ids;
    if (!g_db) return ids;
    sqlite3_stmt *stmt = nullptr;
    sqlite3_prepare_v2(g_db,
                       "SELECT id, output, status FROM jobs WHERE status IN "
                       "('analyzing','rendering','publishing','queued_render','cancelling');",
                       -1, &stmt, nullptr);
    auto text = [](sqlite3_stmt *s, int col) {
        const auto *value = reinterpret_cast<const char *>(sqlite3_column_text(s, col));
        return value ? std::string(value) : std::string();
    };
    struct Item {
        std::string id;
        std::string output;
        std::string status;
    };
    std::vector<Item> items;
    while (stmt && sqlite3_step(stmt) == SQLITE_ROW) {
        Item item;
        item.id = text(stmt, 0);
        item.output = text(stmt, 1);
        item.status = text(stmt, 2);
        items.push_back(std::move(item));
    }
    if (stmt) sqlite3_finalize(stmt);
    for (const auto &item : items) {
        ids.push_back(item.id);
        const char *next = "interrupted";
        std::ifstream probe(item.output, std::ios::binary);
        if (probe && probe.peek() != std::ifstream::traits_type::eof()) next = "completed";
        sqlite3_stmt *update = nullptr;
        sqlite3_prepare_v2(g_db, "UPDATE jobs SET status=?, updated_at=strftime('%s','now') WHERE id=?;", -1, &update,
                           nullptr);
        if (!update) continue;
        sqlite3_bind_text(update, 1, next, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(update, 2, item.id.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_step(update);
        sqlite3_finalize(update);
    }
    return ids;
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
            {"checkpoint", std::move(checkpoint)},
            {"config", std::move(config)}};
}

}  // namespace audioswitch::store

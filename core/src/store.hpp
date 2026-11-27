#pragma once

#include "config.hpp"
#include "json_util.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace audioswitch::store {

struct JobRow {
    std::string id;
    std::string status;
    std::string stage;
    int attempt = 1;
    std::string config;
    std::string checkpoint;
    std::string output;
    std::string error;
    int64_t created_at = 0;
    int64_t updated_at = 0;
};

struct OpenResult {
    bool ok = false;
    std::string error;
    std::string path;
    std::vector<std::string> recovered;
};

OpenResult open(const std::string &path);
void close();
bool upsert(const JobRow &row, std::string &error);
bool load(const std::string &id, JobRow &row);
bool remove(const std::string &id, std::string &error);
bool purge(std::string &error);
std::vector<JobRow> list();
std::vector<std::string> recover_interrupted();
bool claim_queued(const std::string &id, std::string &error);
void request_command(const std::string &id, const std::string &command);
std::string take_command(const std::string &id);
std::string peek_command(const std::string &id);
void clear_command(const std::string &id);
void allow_write(const std::string &id);
json row_json(const JobRow &row);

}  // namespace audioswitch::store

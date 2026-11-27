#pragma once

#include "json_util.hpp"

#include <string>

namespace audioswitch::diag {

enum class Level { Debug = 0, Info = 1, Warning = 2, Error = 3, Critical = 4 };

struct OpenRequest {
    std::string root;
    std::string min_level = "INFO";
    int retention_days = 30;
};

bool open(const OpenRequest &request, std::string &error);
void configure(const std::string &min_level, int retention_days);
void close();
void flush();
Level parse_level(const std::string &text);
const char *level_name(Level level);
std::string bind_job(const std::string &job_id, const std::string &batch_id);
std::string bind_batch();
void emit(Level level, const char *operation, const char *stage, const std::string &message,
          const json &extra = json::object(), const std::string &job_id = {}, const std::string &batch_id = {});
void ffmpeg(const char *api, int code, const std::string &message, const std::string &path = {},
            const std::string &job_id = {});

}  // namespace audioswitch::diag

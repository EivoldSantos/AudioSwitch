#include "audioswitch.h"

#include "json_util.hpp"
#include "log_json.hpp"

namespace {
using audioswitch::failure;
using audioswitch::guarded;
using audioswitch::json;
namespace diag = audioswitch::diag;
}  // namespace

extern "C" char *as_log_open(const char *request_json) {
    return guarded([&] {
        json request = json::parse(request_json ? request_json : "{}");
        diag::OpenRequest body;
        body.root = request.at("root").get<std::string>();
        body.min_level = request.value("minLevel", std::string("INFO"));
        body.retention_days = request.value("retentionDays", 30);
        std::string error;
        if (!diag::open(body, error)) return failure("log_open_failed", error);
        diag::emit(diag::Level::Info, "log", "open", "Structured logging started",
                   {{"root", body.root}, {"minLevel", body.min_level}, {"retentionDays", body.retention_days}});
        return json{{"schemaVersion", 1}, {"ok", true}, {"root", body.root}};
    });
}

extern "C" char *as_log_event(const char *request_json) {
    return guarded([&] {
        json request = json::parse(request_json ? request_json : "{}");
        const auto level = diag::parse_level(request.value("level", std::string("INFO")));
        const auto operation = request.value("operation", std::string("app"));
        const auto stage = request.value("stage", std::string());
        const auto message = request.value("message", std::string());
        json extra = request.contains("extra") && request["extra"].is_object() ? request["extra"] : json::object();
        const auto job_id = request.value("jobId", std::string());
        const auto batch_id = request.value("batchId", std::string());
        diag::emit(level, operation.c_str(), stage.c_str(), message, extra, job_id, batch_id);
        return json{{"schemaVersion", 1}, {"ok", true}};
    });
}

extern "C" char *as_log_flush(const char *request_json) {
    return guarded([&] {
        (void)request_json;
        diag::flush();
        return json{{"schemaVersion", 1}, {"ok", true}};
    });
}

extern "C" char *as_log_configure(const char *request_json) {
    return guarded([&] {
        json request = json::parse(request_json ? request_json : "{}");
        diag::configure(request.value("minLevel", std::string()), request.value("retentionDays", 0));
        return json{{"schemaVersion", 1}, {"ok", true}};
    });
}

extern "C" char *as_log_close(const char *request_json) {
    return guarded([&] {
        (void)request_json;
        diag::close();
        return json{{"schemaVersion", 1}, {"ok", true}};
    });
}

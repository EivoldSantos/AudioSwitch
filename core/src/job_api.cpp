#include "audioswitch.h"

#include "config.hpp"
#include "job.hpp"
#include "json_util.hpp"
#include "store.hpp"

namespace {
using audioswitch::failure;
using audioswitch::guarded;
using audioswitch::json;
using audioswitch::job_config_from_json;
namespace job = audioswitch::job;
namespace store = audioswitch::store;

json parse_config(const char *text) {
    if (!text) return failure("invalid_request", "Request is empty");
    return json::parse(text);
}

}  // namespace

extern "C" char *as_job_run(const char *request_json) {
    return guarded([&] {
        json request = parse_config(request_json);
        if (request.contains("ok") && request["ok"] == false) return request;
        return job::run_job(job_config_from_json(request));
    });
}

extern "C" char *as_batch_scan(const char *request_json) {
    return guarded([&] {
        json request = parse_config(request_json);
        if (request.contains("ok") && request["ok"] == false) return request;
        return job::scan_batch(job_config_from_json(request));
    });
}

extern "C" char *as_batch_run(const char *request_json) {
    return guarded([&] {
        json request = parse_config(request_json);
        if (request.contains("ok") && request["ok"] == false) return request;
        return job::run_batch(job_config_from_json(request));
    });
}

extern "C" char *as_store_open(const char *request_json) {
    return guarded([&] {
        json request = parse_config(request_json);
        const auto path = request.at("path").get<std::string>();
        auto opened = store::open(path);
        if (!opened.ok) return failure("store_failed", opened.error);
        return json{{"schemaVersion", 1},
                    {"ok", true},
                    {"path", opened.path},
                    {"recovered", opened.recovered}};
    });
}

extern "C" char *as_job_status(const char *request_json) {
    return guarded([&] {
        json request = parse_config(request_json);
        if (request.contains("path")) store::open(request["path"].get<std::string>());
        store::JobRow row;
        if (!store::load(request.at("id").get<std::string>(), row)) {
            return failure("not_found", "Job was not found");
        }
        return json{{"schemaVersion", 1},
                    {"ok", true},
                    {"id", row.id},
                    {"status", row.status},
                    {"stage", row.stage},
                    {"attempt", row.attempt},
                    {"output", row.output},
                    {"error", row.error}};
    });
}

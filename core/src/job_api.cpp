#include "audioswitch.h"

#include "config.hpp"
#include "job.hpp"
#include "job_state.hpp"
#include "json_util.hpp"
#include "log_json.hpp"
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
        json body = store::row_json(row);
        body["schemaVersion"] = 1;
        body["ok"] = true;
        return body;
    });
}

extern "C" char *as_job_resume(const char *request_json) {
    return guarded([&] {
        json request = parse_config(request_json);
        if (request.contains("ok") && request["ok"] == false) return request;
        if (request.contains("path")) store::open(request["path"].get<std::string>());
        return job::resume_job(request.at("id").get<std::string>(), request.value("defer", false));
    });
}

extern "C" char *as_job_list(const char *request_json) {
    return guarded([&] {
        json request = parse_config(request_json);
        if (request.value("progressOnly", false)) return job::progress_snapshot();
        if (request.contains("path")) {
            auto opened = store::open(request["path"].get<std::string>());
            if (!opened.ok) return failure("store_failed", opened.error);
        }
        json jobs = json::array();
        for (const auto &row : store::list()) jobs.push_back(store::row_json(row));
        return json{{"schemaVersion", 1}, {"ok", true}, {"jobs", std::move(jobs)}};
    });
}

extern "C" char *as_job_control(const char *request_json) {
    return guarded([&] {
        json request = parse_config(request_json);
        if (request.contains("path")) store::open(request["path"].get<std::string>());
        const auto id = request.at("id").get<std::string>();
        const auto action = request.at("action").get<std::string>();
        if (action != "pause" && action != "cancel") {
            return failure("invalid_request", "Action must be pause or cancel");
        }
        store::request_command(id, action);
        store::JobRow row;
        std::string status;
        if (store::load(id, row)) {
            status = row.status;
            if (row.status == "cancelling") {
                status = row.status;
            } else if (action == "cancel") {
                if (row.status == "queued" || row.status == "paused" || row.status == "interrupted") {
                    row.status = "cancelled";
                    store::take_command(id);
                } else if (row.status == "analyzing" || row.status == "rendering" || row.status == "publishing") {
                    row.status = "cancelling";
                }
            } else if (action == "pause" && row.status == "queued") {
                row.status = "paused";
            }
            if (row.status != status) {
                std::string error;
                store::upsert(row, error);
                status = row.status;
            }
        }
        audioswitch::diag::emit(audioswitch::diag::Level::Info, "job", action.c_str(), "Job control requested",
                                {{"action", action}, {"status", status}}, id, {});
        return json{{"schemaVersion", 1}, {"ok", true}, {"id", id}, {"action", action}, {"status", status}};
    });
}

extern "C" char *as_job_enqueue(const char *request_json) {
    return guarded([&] {
        json request = parse_config(request_json);
        if (request.contains("ok") && request["ok"] == false) return request;
        if (request.contains("path") && !request.contains("dbPath")) request["dbPath"] = request["path"];
        return job::enqueue_job(job_config_from_json(request));
    });
}

extern "C" char *as_job_delete(const char *request_json) {
    return guarded([&] {
        json request = parse_config(request_json);
        if (request.contains("path")) store::open(request["path"].get<std::string>());
        const auto id = request.at("id").get<std::string>();
        store::JobRow row;
        const bool existed = store::load(id, row);
        std::string error;
        if (!store::remove(id, error)) return failure("store_failed", error);
        json body = {{"schemaVersion", 1}, {"ok", true}, {"id", id}, {"deleted", true}};
        if (existed) {
            json listed = store::row_json(row);
            body["output"] = listed["output"];
            body["config"] = listed["config"];
        }
        return body;
    });
}

extern "C" char *as_store_purge(const char *request_json) {
    return guarded([&] {
        json request = parse_config(request_json);
        if (request.contains("path")) {
            auto opened = store::open(request["path"].get<std::string>());
            if (!opened.ok) return failure("store_failed", opened.error);
        }
        std::string error;
        if (!store::purge(error)) return failure("store_failed", error);
        return json{{"schemaVersion", 1}, {"ok", true}, {"purged", true}};
    });
}

extern "C" char *as_job_claim(const char *request_json) {
    return guarded([&] {
        json request = parse_config(request_json);
        if (request.contains("path")) store::open(request["path"].get<std::string>());
        const auto id = request.at("id").get<std::string>();
        std::string error;
        if (!store::claim_queued(id, error)) {
            return failure("not_claimed", error.empty() ? "Job is not queued" : error);
        }
        return json{{"schemaVersion", 1}, {"ok", true}, {"id", id}, {"status", "analyzing"}};
    });
}

extern "C" char *as_job_transitions(const char *request_json) {
    return guarded([&] {
        (void)request_json;
        json rows = json::array();
        for (const auto &item : audioswitch::job_state::transitions()) {
            rows.push_back({{"from", item.first}, {"to", item.second}});
        }
        return json{{"schemaVersion", 1}, {"ok", true}, {"transitions", std::move(rows)}};
    });
}

extern "C" char *as_job_save(const char *request_json) {
    return guarded([&] {
        json request = parse_config(request_json);
        if (request.contains("path")) store::open(request["path"].get<std::string>());
        store::JobRow row;
        if (!store::load(request.at("id").get<std::string>(), row)) {
            return failure("not_found", "Job was not found");
        }
        if (request.contains("status") && request["status"].is_string()) row.status = request["status"].get<std::string>();
        if (request.contains("stage") && request["stage"].is_string()) row.stage = request["stage"].get<std::string>();
        if (request.contains("checkpoint")) row.checkpoint = request["checkpoint"].dump();
        std::string error;
        if (!store::upsert(row, error)) return failure("store_failed", error);
        json body = store::row_json(row);
        body["schemaVersion"] = 1;
        body["ok"] = true;
        return body;
    });
}

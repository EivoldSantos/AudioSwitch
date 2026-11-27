#pragma once

#include "config.hpp"
#include "json_util.hpp"

namespace audioswitch::job {

json progress_snapshot();
json run_job(JobConfig config);
json resume_job(const std::string &id, bool defer = false);
json enqueue_job(JobConfig config);
json run_batch(JobConfig config);
json scan_batch(const JobConfig &config);

}  // namespace audioswitch::job

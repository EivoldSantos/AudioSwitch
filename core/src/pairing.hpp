#pragma once

#include <string>
#include <vector>

namespace audioswitch::pairing {

struct EpisodePair {
    std::string id;
    std::string ref;
    std::string foreign;
    std::string output;
};

struct ScanResult {
    bool ok = false;
    std::string error_code;
    std::string error;
    std::vector<EpisodePair> pairs;
    std::vector<std::string> unmatched_ref;
    std::vector<std::string> unmatched_foreign;
    std::vector<std::string> ignored_ref;
    std::vector<std::string> ignored_foreign;
    int ref_with_id = 0;
    int foreign_with_id = 0;
};

bool is_video_name(const std::string &name);
ScanResult scan_names(const std::vector<std::string> &ref_files, const std::vector<std::string> &foreign_files);
ScanResult scan_directories(const std::string &ref_dir, const std::string &foreign_dir);

}  // namespace audioswitch::pairing

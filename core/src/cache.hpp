#pragma once

#include "config.hpp"
#include "json_util.hpp"

#include <string>

namespace audioswitch::cache {

const int kAlgorithm = 2;

struct Entry {
    bool hit = false;
    json anchors = json::array();
    std::string path;
    std::string key;
};

std::string file_sha256(const std::string &path);
std::string cache_key(const JobConfig &config);
std::string cache_path(const JobConfig &config, const std::string &key);
bool save_anchors(const JobConfig &config, const json &anchors, std::string &error);
bool save_anchors(const JobConfig &config, const std::string &key, const json &anchors, std::string &error);
Entry load_anchors(const JobConfig &config);
Entry load_anchors(const JobConfig &config, const std::string &key);

}  // namespace audioswitch::cache

#pragma once

#include "hw_policy.hpp"
#include "hw_types.hpp"

#include <string>

namespace audioswitch::hw {

json hw_info_json(bool redetect);
json hw_usage_json();
json reenable(const json &combination);
json benchmark(const json &options, std::string &error);
void load_cache();
void save_cache();
CapsSnapshot current_caps();
void query_decode_caps(AdapterCaps &adapter);
void record_measurement(const std::string &adapter_key, const StreamSpec &spec, const std::string &backend, double fps);
void quarantine(const std::string &adapter_key, const StreamSpec &spec, const std::string &reason);
bool has_open_session_marker();
void set_open_session_marker(const std::string &adapter_key, const std::string &codec);
void clear_open_session_marker();
bool acquire_session(const std::string &adapter_key, int limit, bool wait, int wait_ms);
void release_session(const std::string &adapter_key);
json crash_notice();
void set_playable_codecs(const std::vector<std::string> &codecs);
std::string pick_preview_encoder(const AdapterCaps &adapter);

}  // namespace audioswitch::hw

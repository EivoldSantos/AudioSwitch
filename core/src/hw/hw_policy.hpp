#pragma once

#include "hw_types.hpp"

#include <string>
#include <vector>

namespace audioswitch::hw {

struct RuntimeState {
    bool on_battery = false;
    int cpu_logical = 8;
    int gpu_sessions_in_use = 0;
    int gpu_session_limit = 2;
};

struct CapsSnapshot {
    std::vector<AdapterCaps> adapters;
};

Decision decide(const StreamSpec &spec, const HwOptions &options, const CapsSnapshot &caps,
                const RuntimeState &runtime);

int default_sessions(const AdapterInfo &info, const HwOptions &options);
int extra_hw_frames_for(int width, int height, int bit_depth, int dedicated_mib, const std::string &budget);
int decode_lookahead_for(const std::string &budget);
std::string pick_adapter(const StreamSpec &spec, const HwOptions &options, const CapsSnapshot &caps,
                         const RuntimeState &runtime, std::string &reason);
bool combination_allowed(const AdapterCaps &adapter, const StreamSpec &spec, std::string &reason);
std::string codec_family(const std::string &codec);

void set_test_snapshot(const CapsSnapshot &caps);
const CapsSnapshot *test_snapshot();
void clear_test_snapshot();

}  // namespace audioswitch::hw

#pragma once

#include "preview_select.hpp"

#include <functional>
#include <string>
#include <vector>

namespace audioswitch::hw {

bool video_can_remux(int codec_id, int profile, int format, int bits_per_raw_sample);
bool proxy_preview_video(const std::string &source, const std::vector<preview::Clip> &clips,
                         const std::string &output, std::string &error,
                         const std::function<void(double)> &progress = {});
std::string preview_encoder_name();

}  // namespace audioswitch::hw

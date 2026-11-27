#pragma once

#include "hw_types.hpp"

#include <cstddef>
#include <cstdint>
#include <string>

namespace audioswitch::hw {

struct PlanarView {
    int width = 0;
    int height = 0;
    uint8_t *y = nullptr;
    uint8_t *u = nullptr;
    uint8_t *v = nullptr;
    int y_stride = 0;
    int u_stride = 0;
    int v_stride = 0;
    int bytes_per_sample = 1;
};

struct PackedView {
    int width = 0;
    int height = 0;
    const uint8_t *y = nullptr;
    const uint8_t *uv = nullptr;
    int y_stride = 0;
    int uv_stride = 0;
};

// Exact conversions used after av_hwframe_transfer_data. SIMD variants must
// match the scalar output bit-for-bit.
bool nv12_to_yuv420(const PackedView &src, PlanarView &dst, bool simd, std::string &error);
bool p010_to_yuv420p10(const PackedView &src, PlanarView &dst, bool simd, std::string &error);
bool y210_to_yuv422p10(const PackedView &src, PlanarView &dst, std::string &error);
bool y410_to_yuv444p10(const PackedView &src, PlanarView &dst, std::string &error);

SwFormat sw_format_from_name(const std::string &name);
const char *sw_format_name(SwFormat format);
Surface surface_from_name(const std::string &name);

}  // namespace audioswitch::hw

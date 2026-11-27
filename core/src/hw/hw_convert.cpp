#include "hw_convert.hpp"

#include <cstring>

#ifdef _MSC_VER
#include <intrin.h>
#endif

namespace audioswitch::hw {
namespace {

bool size_ok(const PackedView &src, const PlanarView &dst, int chroma_w, int chroma_h, int bps, std::string &error) {
    if (src.width <= 0 || src.height <= 0 || src.width != dst.width || src.height != dst.height) {
        error = "surface_size_mismatch";
        return false;
    }
    if (!src.y || !dst.y || !dst.u || !dst.v) {
        error = "surface_null";
        return false;
    }
    if (src.y_stride < src.width * bps || dst.y_stride < dst.width * bps) {
        error = "surface_stride";
        return false;
    }
    if (dst.u_stride < chroma_w * bps || dst.v_stride < chroma_w * bps) {
        error = "surface_stride";
        return false;
    }
    (void)chroma_h;
    return true;
}

void copy_plane(uint8_t *dst, int dst_stride, const uint8_t *src, int src_stride, int width_bytes, int height) {
    for (int y = 0; y < height; ++y) {
        std::memcpy(dst + static_cast<ptrdiff_t>(y) * dst_stride, src + static_cast<ptrdiff_t>(y) * src_stride,
                    static_cast<size_t>(width_bytes));
    }
}

#ifdef _MSC_VER
void nv12_uv_sse2(const PackedView &src, PlanarView &dst) {
    const int cw = src.width / 2;
    const int ch = src.height / 2;
    for (int y = 0; y < ch; ++y) {
        const uint8_t *uv = src.uv + static_cast<ptrdiff_t>(y) * src.uv_stride;
        uint8_t *u = dst.u + static_cast<ptrdiff_t>(y) * dst.u_stride;
        uint8_t *v = dst.v + static_cast<ptrdiff_t>(y) * dst.v_stride;
        int x = 0;
        for (; x + 16 <= cw; x += 16) {
            __m128i a = _mm_loadu_si128(reinterpret_cast<const __m128i *>(uv + x * 2));
            __m128i b = _mm_loadu_si128(reinterpret_cast<const __m128i *>(uv + x * 2 + 16));
            __m128i u_pack = _mm_packus_epi16(_mm_and_si128(a, _mm_set1_epi16(0x00FF)),
                                              _mm_and_si128(b, _mm_set1_epi16(0x00FF)));
            __m128i v_pack = _mm_packus_epi16(_mm_srli_epi16(a, 8), _mm_srli_epi16(b, 8));
            _mm_storeu_si128(reinterpret_cast<__m128i *>(u + x), u_pack);
            _mm_storeu_si128(reinterpret_cast<__m128i *>(v + x), v_pack);
        }
        for (; x < cw; ++x) {
            u[x] = uv[x * 2];
            v[x] = uv[x * 2 + 1];
        }
    }
}
#endif

}  // namespace

bool nv12_to_yuv420(const PackedView &src, PlanarView &dst, bool simd, std::string &error) {
    if (!src.uv) {
        error = "surface_null";
        return false;
    }
    if (!size_ok(src, dst, src.width / 2, src.height / 2, 1, error)) return false;
    copy_plane(dst.y, dst.y_stride, src.y, src.y_stride, src.width, src.height);
#ifdef _MSC_VER
    if (simd) {
        nv12_uv_sse2(src, dst);
        return true;
    }
#else
    (void)simd;
#endif
    const int cw = src.width / 2;
    const int ch = src.height / 2;
    for (int y = 0; y < ch; ++y) {
        const uint8_t *uv = src.uv + static_cast<ptrdiff_t>(y) * src.uv_stride;
        uint8_t *u = dst.u + static_cast<ptrdiff_t>(y) * dst.u_stride;
        uint8_t *v = dst.v + static_cast<ptrdiff_t>(y) * dst.v_stride;
        for (int x = 0; x < cw; ++x) {
            u[x] = uv[x * 2];
            v[x] = uv[x * 2 + 1];
        }
    }
    return true;
}

bool p010_to_yuv420p10(const PackedView &src, PlanarView &dst, bool simd, std::string &error) {
    (void)simd;
    if (!src.uv) {
        error = "surface_null";
        return false;
    }
    if (!size_ok(src, dst, src.width / 2, src.height / 2, 2, error)) return false;
    auto load = [](const uint8_t *p) -> uint16_t { return static_cast<uint16_t>(p[0] | (p[1] << 8)); };
    auto store = [](uint8_t *p, uint16_t v) {
        p[0] = static_cast<uint8_t>(v & 0xFF);
        p[1] = static_cast<uint8_t>(v >> 8);
    };
    for (int y = 0; y < src.height; ++y) {
        const uint8_t *row = src.y + static_cast<ptrdiff_t>(y) * src.y_stride;
        uint8_t *out = dst.y + static_cast<ptrdiff_t>(y) * dst.y_stride;
        for (int x = 0; x < src.width; ++x) {
            const uint16_t sample = load(row + x * 2);
            if (sample & 0x3F) {
                error = "p010_low_bits";
                return false;
            }
            store(out + x * 2, static_cast<uint16_t>(sample >> 6));
        }
    }
    const int cw = src.width / 2;
    const int ch = src.height / 2;
    for (int y = 0; y < ch; ++y) {
        const uint8_t *uv = src.uv + static_cast<ptrdiff_t>(y) * src.uv_stride;
        uint8_t *u = dst.u + static_cast<ptrdiff_t>(y) * dst.u_stride;
        uint8_t *v = dst.v + static_cast<ptrdiff_t>(y) * dst.v_stride;
        for (int x = 0; x < cw; ++x) {
            const uint16_t us = load(uv + x * 4);
            const uint16_t vs = load(uv + x * 4 + 2);
            if ((us & 0x3F) || (vs & 0x3F)) {
                error = "p010_low_bits";
                return false;
            }
            store(u + x * 2, static_cast<uint16_t>(us >> 6));
            store(v + x * 2, static_cast<uint16_t>(vs >> 6));
        }
    }
    return true;
}

bool y210_to_yuv422p10(const PackedView &src, PlanarView &dst, std::string &error) {
    if (!size_ok(src, dst, src.width / 2, src.height, 2, error)) return false;
    auto load = [](const uint8_t *p) -> uint16_t { return static_cast<uint16_t>(p[0] | (p[1] << 8)); };
    auto store = [](uint8_t *p, uint16_t v) {
        p[0] = static_cast<uint8_t>(v & 0xFF);
        p[1] = static_cast<uint8_t>(v >> 8);
    };
    for (int y = 0; y < src.height; ++y) {
        const uint8_t *row = src.y + static_cast<ptrdiff_t>(y) * src.y_stride;
        uint8_t *dy = dst.y + static_cast<ptrdiff_t>(y) * dst.y_stride;
        uint8_t *du = dst.u + static_cast<ptrdiff_t>(y) * dst.u_stride;
        uint8_t *dv = dst.v + static_cast<ptrdiff_t>(y) * dst.v_stride;
        for (int x = 0; x < src.width; x += 2) {
            // Y210: Y0 U Y1 V as 16-bit little-endian samples, 10 bits in the high bits.
            const uint16_t y0 = load(row + x * 4);
            const uint16_t u = load(row + x * 4 + 2);
            const uint16_t y1 = load(row + x * 4 + 4);
            const uint16_t v = load(row + x * 4 + 6);
            store(dy + x * 2, static_cast<uint16_t>(y0 >> 6));
            store(dy + x * 2 + 2, static_cast<uint16_t>(y1 >> 6));
            store(du + x, static_cast<uint16_t>(u >> 6));
            store(dv + x, static_cast<uint16_t>(v >> 6));
        }
    }
    return true;
}

bool y410_to_yuv444p10(const PackedView &src, PlanarView &dst, std::string &error) {
    if (!size_ok(src, dst, src.width, src.height, 2, error)) return false;
    auto store = [](uint8_t *p, uint16_t v) {
        p[0] = static_cast<uint8_t>(v & 0xFF);
        p[1] = static_cast<uint8_t>(v >> 8);
    };
    for (int y = 0; y < src.height; ++y) {
        const uint8_t *row = src.y + static_cast<ptrdiff_t>(y) * src.y_stride;
        uint8_t *dy = dst.y + static_cast<ptrdiff_t>(y) * dst.y_stride;
        uint8_t *du = dst.u + static_cast<ptrdiff_t>(y) * dst.u_stride;
        uint8_t *dv = dst.v + static_cast<ptrdiff_t>(y) * dst.v_stride;
        for (int x = 0; x < src.width; ++x) {
            const uint32_t pix = static_cast<uint32_t>(row[x * 4] | (row[x * 4 + 1] << 8) | (row[x * 4 + 2] << 16) |
                                                       (row[x * 4 + 3] << 24));
            const uint16_t u = static_cast<uint16_t>(pix & 0x3FF);
            const uint16_t luma = static_cast<uint16_t>((pix >> 10) & 0x3FF);
            const uint16_t v = static_cast<uint16_t>((pix >> 20) & 0x3FF);
            store(dy + x * 2, luma);
            store(du + x * 2, u);
            store(dv + x * 2, v);
        }
    }
    return true;
}

SwFormat sw_format_from_name(const std::string &name) {
    if (name == "yuv420p") return SwFormat::Yuv420p;
    if (name == "yuvj420p") return SwFormat::Yuvj420p;
    if (name == "yuv420p10le") return SwFormat::Yuv420p10le;
    if (name == "yuv422p10le") return SwFormat::Yuv422p10le;
    if (name == "yuv444p10le") return SwFormat::Yuv444p10le;
    return SwFormat::Other;
}

const char *sw_format_name(SwFormat format) {
    switch (format) {
        case SwFormat::Yuv420p:
            return "yuv420p";
        case SwFormat::Yuvj420p:
            return "yuvj420p";
        case SwFormat::Yuv420p10le:
            return "yuv420p10le";
        case SwFormat::Yuv422p10le:
            return "yuv422p10le";
        case SwFormat::Yuv444p10le:
            return "yuv444p10le";
        default:
            return "other";
    }
}

Surface surface_from_name(const std::string &name) {
    if (name == "nv12") return Surface::Nv12;
    if (name == "p010") return Surface::P010;
    if (name == "y210") return Surface::Y210;
    if (name == "y410") return Surface::Y410;
    return Surface::Unknown;
}

}  // namespace audioswitch::hw

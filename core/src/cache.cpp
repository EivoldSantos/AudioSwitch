#include "cache.hpp"

#include "io_utf8.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace audioswitch::cache {
namespace {

uint32_t rotr(uint32_t x, uint32_t n) { return (x >> n) | (x << (32 - n)); }

void sha256_transform(uint32_t state[8], const uint8_t block[64]) {
    static const uint32_t k[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
        0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
        0x983e5152,
        0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
        0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1,
        0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116,
        0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee,
        0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    uint32_t w[64];
    for (int i = 0; i < 16; ++i) {
        w[i] = (uint32_t)block[i * 4] << 24 | (uint32_t)block[i * 4 + 1] << 16 | (uint32_t)block[i * 4 + 2] << 8 |
               block[i * 4 + 3];
    }
    for (int i = 16; i < 64; ++i) {
        const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
        const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = state[0], b = state[1], c = state[2], d = state[3], e = state[4], f = state[5], g = state[6],
             h = state[7];
    for (int i = 0; i < 64; ++i) {
        const uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
        const uint32_t ch = (e & f) ^ ((~e) & g);
        const uint32_t t1 = h + S1 + ch + k[i] + w[i];
        const uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
        const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        const uint32_t t2 = S0 + maj;
        h = g;
        g = f;
        f = e;
        e = d + t1;
        d = c;
        c = b;
        b = a;
        a = t1 + t2;
    }
    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
    state[4] += e;
    state[5] += f;
    state[6] += g;
    state[7] += h;
}

struct Hasher {
    uint32_t state[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    uint8_t block[64]{};
    size_t fill = 0;
    uint64_t total = 0;

    void update(const void *data, size_t size) {
        const auto *bytes = static_cast<const uint8_t *>(data);
        total += size;
        while (size) {
            const size_t take = std::min(size, 64 - fill);
            std::memcpy(block + fill, bytes, take);
            fill += take;
            bytes += take;
            size -= take;
            if (fill == 64) {
                sha256_transform(state, block);
                fill = 0;
            }
        }
    }

    void update_u64(uint64_t value) {
        uint8_t raw[8];
        for (int i = 0; i < 8; ++i) raw[i] = static_cast<uint8_t>(value >> ((7 - i) * 8));
        update(raw, 8);
    }

    std::string finish() {
        const uint64_t bits = total * 8;
        uint8_t pad[64]{};
        pad[0] = 0x80;
        const size_t pad_len = fill < 56 ? 56 - fill : 120 - fill;
        update(pad, pad_len);
        uint8_t length[8];
        for (int i = 0; i < 8; ++i) length[i] = static_cast<uint8_t>(bits >> ((7 - i) * 8));
        update(length, 8);
        static const char hex[] = "0123456789abcdef";
        std::string out(64, '0');
        for (int i = 0; i < 8; ++i) {
            for (int b = 0; b < 4; ++b) {
                const uint8_t v = static_cast<uint8_t>(state[i] >> (24 - b * 8));
                out[static_cast<size_t>(i) * 8 + b * 2] = hex[v >> 4];
                out[static_cast<size_t>(i) * 8 + b * 2 + 1] = hex[v & 0xf];
            }
        }
        return out;
    }
};

std::string sha256_bytes(const uint8_t *data, size_t size) {
    Hasher hasher;
    hasher.update(data, size);
    return hasher.finish();
}

std::string parent_dir(const std::string &path) {
    const auto slash = path.find_last_of("\\/");
    if (slash == std::string::npos) return ".";
    return path.substr(0, slash);
}

std::string stem(const std::string &path) {
    const auto slash = path.find_last_of("\\/");
    const auto name = slash == std::string::npos ? path : path.substr(slash + 1);
    const auto dot = name.find_last_of('.');
    return dot == std::string::npos ? name : name.substr(0, dot);
}

bool file_info(const std::string &path, uint64_t &size, uint64_t &mtime) {
    size = 0;
    mtime = 0;
#ifdef _WIN32
    const auto wpath = io::wide(io::long_path(path));
    WIN32_FILE_ATTRIBUTE_DATA info;
    if (!GetFileAttributesExW(wpath.c_str(), GetFileExInfoStandard, &info)) return false;
    size = (static_cast<uint64_t>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
    ULARGE_INTEGER time;
    time.LowPart = info.ftLastWriteTime.dwLowDateTime;
    time.HighPart = info.ftLastWriteTime.dwHighDateTime;
    mtime = time.QuadPart;
    return true;
#else
    FILE *file = io::open_utf8(path, "rb");
    if (!file) return false;
    std::fseek(file, 0, SEEK_END);
    const long found = std::ftell(file);
    std::fclose(file);
    if (found < 0) return false;
    size = static_cast<uint64_t>(found);
    return true;
#endif
}

bool hash_range(FILE *file, Hasher &hasher, uint64_t offset, uint64_t length) {
#ifdef _WIN32
    if (_fseeki64(file, static_cast<int64_t>(offset), SEEK_SET) != 0) return false;
#else
    if (std::fseek(file, static_cast<long>(offset), SEEK_SET) != 0) return false;
#endif
    std::vector<uint8_t> buffer(65536);
    uint64_t remaining = length;
    while (remaining) {
        const size_t want = static_cast<size_t>(std::min<uint64_t>(remaining, buffer.size()));
        const size_t got = std::fread(buffer.data(), 1, want, file);
        if (!got) return false;
        hasher.update(buffer.data(), got);
        remaining -= got;
    }
    return true;
}

const uint64_t kSample = 1024 * 1024;
const uint64_t kFullHashLimit = 8ull * 1024 * 1024;

}  // namespace

std::string file_sha256(const std::string &path) {
    uint64_t size = 0;
    uint64_t mtime = 0;
    if (!file_info(path, size, mtime)) return {};
    FILE *file = io::open_utf8(path, "rb");
    if (!file) return {};
    Hasher hasher;
    hasher.update_u64(size);
    bool ok = true;
    if (size <= kFullHashLimit) {
        ok = hash_range(file, hasher, 0, size);
    } else {
        hasher.update_u64(mtime);
        const uint64_t chunk = std::min(kSample, size);
        ok = hash_range(file, hasher, 0, chunk);
        if (ok && size > chunk) ok = hash_range(file, hasher, size - chunk, chunk);
        if (ok) {
            for (int i = 1; i <= 4; ++i) {
                const uint64_t center = (size * static_cast<uint64_t>(i)) / 5;
                const uint64_t start = center > chunk / 2 ? center - chunk / 2 : 0;
                if (!hash_range(file, hasher, start, chunk)) {
                    ok = false;
                    break;
                }
            }
        }
    }
    std::fclose(file);
    return ok ? hasher.finish() : std::string();
}

std::string cache_key(const JobConfig &config) {
    json params = {{"algorithm", kAlgorithm},
                   {"ref", file_sha256(config.ref)},
                   {"foreign", file_sha256(config.foreign)},
                   {"sceneThreshold", config.scene_threshold},
                   {"matchThreshold", config.match_threshold},
                   {"similarityThreshold", config.similarity_threshold},
                   {"dbThreshold", config.db_threshold},
                   {"minSegmentDuration", config.min_segment_duration},
                   {"refLang", config.ref_lang},
                   {"foreignLang", config.foreign_lang},
                   {"precise", config.precise},
                   {"keepAspect", config.keep_aspect},
                   {"forceSyncOnly", config.force_sync_only},
                   {"uniformInterval", config.uniform_interval}};
    const auto text = params.dump();
    return sha256_bytes(reinterpret_cast<const uint8_t *>(text.data()), text.size());
}

std::string cache_path(const JobConfig &config, const std::string &key) {
    const std::string dir = parent_dir(config.output) + "/.avsync_cache";
    return dir + "/" + stem(config.output) + "_" + key.substr(0, 16) + ".json";
}

bool save_anchors(const JobConfig &config, const json &anchors, std::string &error) {
    return save_anchors(config, cache_key(config), anchors, error);
}

bool save_anchors(const JobConfig &config, const std::string &key, const json &anchors, std::string &error) {
    if (!config.use_cache) return true;
    if (key.empty()) {
        error = "Cache key is empty";
        return false;
    }
    const auto path = cache_path(config, key);
    std::string dir_error;
    if (!io::ensure_dirs(parent_dir(path), dir_error)) {
        error = dir_error.empty() ? "Cannot write cache" : dir_error;
        return false;
    }
    json body = {{"schemaVersion", 1}, {"algorithm", kAlgorithm}, {"key", key}, {"anchors", anchors}};
    const auto text = body.dump(2);
    return io::write_file(path, text.data(), text.size(), error);
}

Entry load_anchors(const JobConfig &config) {
    Entry entry;
    if (!config.use_cache) return entry;
    return load_anchors(config, cache_key(config));
}

Entry load_anchors(const JobConfig &config, const std::string &key) {
    Entry entry;
    entry.key = key;
    if (!config.use_cache || key.empty()) return entry;
    entry.path = cache_path(config, key);
    std::string text;
    std::string error;
    if (!io::read_file(entry.path, text, error)) return entry;
    try {
        json body = json::parse(text);
        if (body.value("algorithm", 0) != kAlgorithm) return entry;
        if (body.value("key", std::string()) != entry.key) return entry;
        entry.anchors = body.value("anchors", json::array());
        entry.hit = entry.anchors.is_array() && !entry.anchors.empty();
    } catch (...) {
        return entry;
    }
    return entry;
}

}  // namespace audioswitch::cache

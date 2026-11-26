#include "cache.hpp"

#include <cstdint>
#include <cstring>
#include <fstream>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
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
        0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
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

std::string sha256_bytes(const uint8_t *data, size_t size) {
    uint32_t state[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    uint8_t block[64];
    size_t offset = 0;
    while (offset + 64 <= size) {
        sha256_transform(state, data + offset);
        offset += 64;
    }
    size_t remain = size - offset;
    std::memset(block, 0, 64);
    if (remain) std::memcpy(block, data + offset, remain);
    block[remain] = 0x80;
    if (remain >= 56) {
        sha256_transform(state, block);
        std::memset(block, 0, 64);
    }
    const uint64_t bits = static_cast<uint64_t>(size) * 8;
    for (int i = 0; i < 8; ++i) block[63 - i] = static_cast<uint8_t>(bits >> (i * 8));
    sha256_transform(state, block);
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

bool make_dir(const std::string &path) {
#ifdef _WIN32
    std::wstring wide;
    int count = MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, nullptr, 0);
    if (count > 1) {
        wide.assign(static_cast<size_t>(count - 1), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, wide.data(), count);
    }
    return CreateDirectoryW(wide.c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS;
#else
    return true;
#endif
}

}  // namespace

std::string file_sha256(const std::string &path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return {};
    std::ostringstream buffer;
    buffer << in.rdbuf();
    const auto text = buffer.str();
    return sha256_bytes(reinterpret_cast<const uint8_t *>(text.data()), text.size());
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
    const auto key = cache_key(config);
    const auto path = cache_path(config, key);
    make_dir(parent_dir(path));
    json body = {{"schemaVersion", 1},
                 {"algorithm", kAlgorithm},
                 {"key", key},
                 {"anchors", anchors}};
    std::ofstream out(path, std::ios::binary);
    if (!out) {
        error = "Cannot write cache";
        return false;
    }
    out << body.dump(2);
    return true;
}

Entry load_anchors(const JobConfig &config) {
    Entry entry;
    if (!config.use_cache) return entry;
    entry.key = cache_key(config);
    entry.path = cache_path(config, entry.key);
    std::ifstream in(entry.path, std::ios::binary);
    if (!in) return entry;
    try {
        json body = json::parse(in);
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

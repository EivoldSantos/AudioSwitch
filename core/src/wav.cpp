#include "wav.hpp"

#include "io_utf8.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <limits>
#include <vector>

namespace audioswitch::audio {
namespace {

uint16_t u16(const unsigned char *p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
uint32_t u32(const unsigned char *p) {
    return static_cast<uint32_t>(p[0] | (p[1] << 8) | (p[2] << 16) | (p[3] << 24));
}
void put_u16(std::vector<unsigned char> &out, uint16_t value) {
    out.push_back(static_cast<unsigned char>(value));
    out.push_back(static_cast<unsigned char>(value >> 8));
}
void put_u32(std::vector<unsigned char> &out, uint32_t value) {
    out.push_back(static_cast<unsigned char>(value));
    out.push_back(static_cast<unsigned char>(value >> 8));
    out.push_back(static_cast<unsigned char>(value >> 16));
    out.push_back(static_cast<unsigned char>(value >> 24));
}

bool read_all(const std::string &path, std::vector<unsigned char> &bytes, std::string &error) {
    FILE *in = io::open_utf8(path, "rb");
    if (!in) {
        error = "WAV file not found";
        return false;
    }
    std::fseek(in, 0, SEEK_END);
    const long size = std::ftell(in);
    std::fseek(in, 0, SEEK_SET);
    if (size < 0) {
        std::fclose(in);
        error = "WAV file not found";
        return false;
    }
    bytes.resize(static_cast<size_t>(size));
    const size_t got = size ? std::fread(bytes.data(), 1, static_cast<size_t>(size), in) : 0;
    std::fclose(in);
    if (got != static_cast<size_t>(size)) {
        error = "WAV file not found";
        return false;
    }
    return true;
}

}  // namespace

double clamp_atempo(double speed) { return std::max(kMinAtempo, std::min(kMaxAtempo, speed)); }

double next_atempo(double current_speed, double processed_duration, double ref_duration) {
    if (processed_duration <= 0 || ref_duration <= 0) return current_speed;
    const double ideal = processed_duration / ref_duration;
    const double dampening = 1.0 - std::min(0.7, std::fabs(ideal - 1.0) * 1.5);
    const double dampened = (ideal - 1.0) * dampening + 1.0;
    return clamp_atempo(current_speed * dampened);
}

bool write_wav(const std::string &path, const Pcm &pcm, std::string &error) {
    if (pcm.rate <= 0 || pcm.channels <= 0) {
        error = "Invalid WAV format";
        return false;
    }
    const uint64_t data_bytes = static_cast<uint64_t>(pcm.samples.size()) * 2ull;
    if (data_bytes > 0xffffffffull - 36ull) {
        error = "wav_too_large";
        return false;
    }
    const uint16_t channels = static_cast<uint16_t>(pcm.channels);
    const uint32_t rate = static_cast<uint32_t>(pcm.rate);
    const uint16_t align = static_cast<uint16_t>(channels * 2);
    const uint32_t data_size = static_cast<uint32_t>(data_bytes);
    unsigned char header[44];
    std::vector<unsigned char> bytes;
    bytes.reserve(44);
    bytes.insert(bytes.end(), {'R', 'I', 'F', 'F'});
    put_u32(bytes, 36 + data_size);
    bytes.insert(bytes.end(), {'W', 'A', 'V', 'E', 'f', 'm', 't', ' '});
    put_u32(bytes, 16);
    put_u16(bytes, 1);
    put_u16(bytes, channels);
    put_u32(bytes, rate);
    put_u32(bytes, rate * align);
    put_u16(bytes, align);
    put_u16(bytes, 16);
    bytes.insert(bytes.end(), {'d', 'a', 't', 'a'});
    put_u32(bytes, data_size);
    std::memcpy(header, bytes.data(), 44);
    FILE *out = io::open_utf8(path, "wb");
    if (!out) {
        error = "Cannot write WAV";
        return false;
    }
    if (std::fwrite(header, 1, 44, out) != 44) {
        std::fclose(out);
        error = "Cannot write WAV";
        return false;
    }
    const size_t sample_bytes = pcm.samples.size() * sizeof(int16_t);
    if (sample_bytes && std::fwrite(pcm.samples.data(), 1, sample_bytes, out) != sample_bytes) {
        std::fclose(out);
        error = "Cannot write WAV";
        return false;
    }
    if (std::fflush(out) != 0) {
        std::fclose(out);
        error = "Cannot write WAV";
        return false;
    }
    std::fclose(out);
    return true;
}

bool read_wav(const std::string &path, Pcm &pcm, std::string &error) {
    std::vector<unsigned char> bytes;
    if (!read_all(path, bytes, error)) return false;
    if (bytes.size() < 12 || std::memcmp(bytes.data() + 8, "WAVE", 4) != 0 ||
        (std::memcmp(bytes.data(), "RIFF", 4) != 0 && std::memcmp(bytes.data(), "RIFX", 4) != 0 &&
         std::memcmp(bytes.data(), "RF64", 4) != 0)) {
        error = "Not a WAV file";
        return false;
    }
    if (std::memcmp(bytes.data(), "RIFX", 4) == 0) {
        error = "RIFX WAV is not supported";
        return false;
    }
    size_t pos = 12;
    const unsigned char *fmt = nullptr;
    size_t fmt_size = 0;
    const unsigned char *data = nullptr;
    size_t data_size = 0;
    while (pos + 8 <= bytes.size()) {
        const char *name = reinterpret_cast<const char *>(bytes.data() + pos);
        const uint32_t size = u32(bytes.data() + pos + 4);
        pos += 8;
        if (pos + size > bytes.size()) {
            error = "Truncated WAV data";
            return false;
        }
        if (std::memcmp(name, "fmt ", 4) == 0) {
            fmt = bytes.data() + pos;
            fmt_size = size;
        } else if (std::memcmp(name, "data", 4) == 0) {
            data = bytes.data() + pos;
            data_size = size;
            break;
        }
        pos += size + (size & 1);
    }
    if (!fmt || fmt_size < 16 || !data) {
        error = "WAV has no data chunk";
        return false;
    }
    const uint16_t format = u16(fmt);
    pcm.channels = u16(fmt + 2);
    pcm.rate = static_cast<int>(u32(fmt + 4));
    const uint16_t align = u16(fmt + 12);
    const uint16_t bits = u16(fmt + 14);
    if (!pcm.rate || !align || !pcm.channels) {
        error = "Invalid WAV format chunk";
        return false;
    }
    if (!(format == 1 && bits == 16) && !(format == 0xFFFE && bits == 16)) {
        error = "Only PCM s16le WAV is supported";
        return false;
    }
    const size_t frames = data_size / align;
    pcm.samples.resize(frames * static_cast<size_t>(pcm.channels));
    for (size_t i = 0; i < pcm.samples.size(); ++i) {
        const size_t off = i * 2;
        if (off + 1 >= data_size) break;
        pcm.samples[i] = static_cast<int16_t>(data[off] | (data[off + 1] << 8));
    }
    return true;
}

Bounds audio_bounds(const Pcm &pcm, double threshold_db, const std::function<void(double)> &progress) {
    Bounds out;
    out.rate = pcm.rate;
    out.channels = pcm.channels;
    if (!pcm.rate || !pcm.channels || pcm.samples.empty()) {
        out.ok = true;
        return out;
    }
    const double threshold = std::pow(10.0, threshold_db / 20.0);
    const double scale = 32768.0;  // max(abs(int16.min), abs(int16.max))
    const int64_t frames = pcm.frames();
    int64_t first = -1;
    int64_t last = -1;
    for (int64_t i = 0; i < frames; ++i) {
        if (progress && (i % 16384 == 0)) progress(static_cast<double>(i) / frames);
        double peak = 0;
        for (int c = 0; c < pcm.channels; ++c) {
            peak = std::max(peak, std::fabs(static_cast<double>(pcm.samples[i * pcm.channels + c]) / scale));
        }
        if (peak >= threshold) {
            if (first < 0) first = i;
            last = i;
        }
    }
    if (progress) progress(1.0);
    out.ok = true;
    if (first < 0) return out;
    out.found = true;
    out.start_sample = first;
    out.end_sample = last + 1;
    out.start = static_cast<double>(first) / pcm.rate;
    out.end = static_cast<double>(last + 1) / pcm.rate;
    return out;
}

Bounds audio_bounds_file(const std::string &path, double threshold_db) {
    Pcm pcm;
    Bounds out;
    if (!read_wav(path, pcm, out.error)) return out;
    return audio_bounds(pcm, threshold_db);
}

}  // namespace audioswitch::audio

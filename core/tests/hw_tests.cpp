#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "hw/hw_convert.hpp"
#include "hw/hw_policy.hpp"

static int failures = 0;

#define CHECK(condition)                                                              \
    do {                                                                              \
        if (!(condition)) {                                                           \
            std::printf("FALHOU %s:%d: %s\n", __FILE__, __LINE__, #condition);        \
            ++failures;                                                               \
        }                                                                             \
    } while (0)

using audioswitch::hw::AdapterCaps;
using audioswitch::hw::AdapterInfo;
using audioswitch::hw::Backend;
using audioswitch::hw::CapsSnapshot;
using audioswitch::hw::DecodeCap;
using audioswitch::hw::HwOptions;
using audioswitch::hw::PackedView;
using audioswitch::hw::PlanarView;
using audioswitch::hw::RuntimeState;
using audioswitch::hw::StreamSpec;
using audioswitch::hw::decode_lookahead_for;
using audioswitch::hw::decide;
using audioswitch::hw::default_sessions;
using audioswitch::hw::extra_hw_frames_for;
using audioswitch::hw::plan_scene_shares;
using audioswitch::hw::nv12_to_yuv420;
using audioswitch::hw::p010_to_yuv420p10;
using audioswitch::hw::y210_to_yuv422p10;
using audioswitch::hw::y410_to_yuv444p10;

static void test_nv12() {
    const int w = 8, h = 4;
    std::vector<uint8_t> y(static_cast<size_t>(w) * h);
    std::vector<uint8_t> uv(static_cast<size_t>(w) * h / 2);
    for (int i = 0; i < w * h; ++i) y[static_cast<size_t>(i)] = static_cast<uint8_t>(i);
    for (int i = 0; i < w * h / 2; i += 2) {
        uv[static_cast<size_t>(i)] = 40;
        uv[static_cast<size_t>(i) + 1] = 90;
    }
    PackedView src{w, h, y.data(), uv.data(), w, w};
    std::vector<uint8_t> dy(static_cast<size_t>(w) * h), du(static_cast<size_t>(w) * h / 4),
        dv(static_cast<size_t>(w) * h / 4);
    PlanarView dst{w, h, dy.data(), du.data(), dv.data(), w, w / 2, w / 2, 1};
    std::string error;
    CHECK(nv12_to_yuv420(src, dst, false, error));
    CHECK(dy[0] == 0 && dy[7] == 7);
    CHECK(du[0] == 40 && dv[0] == 90);
    std::vector<uint8_t> dy2 = dy, du2 = du, dv2 = dv;
    PlanarView simd{w, h, dy2.data(), du2.data(), dv2.data(), w, w / 2, w / 2, 1};
    CHECK(nv12_to_yuv420(src, simd, true, error));
    CHECK(dy2 == dy && du2 == du && dv2 == dv);
}

static void test_p010() {
    const int w = 4, h = 2;
    std::vector<uint8_t> y(static_cast<size_t>(w) * h * 2, 0);
    std::vector<uint8_t> uv(static_cast<size_t>(w) * h, 0);
    auto store = [](uint8_t *p, uint16_t v) {
        p[0] = static_cast<uint8_t>(v & 0xFF);
        p[1] = static_cast<uint8_t>(v >> 8);
    };
    store(y.data(), static_cast<uint16_t>(512 << 6));
    store(uv.data(), static_cast<uint16_t>(400 << 6));
    store(uv.data() + 2, static_cast<uint16_t>(401 << 6));
    PackedView src{w, h, y.data(), uv.data(), w * 2, w * 2};
    std::vector<uint8_t> dy(static_cast<size_t>(w) * h * 2), du(static_cast<size_t>(w) * h / 2),
        dv(static_cast<size_t>(w) * h / 2);
    PlanarView dst{w, h, dy.data(), du.data(), dv.data(), w * 2, w, w, 2};
    std::string error;
    CHECK(p010_to_yuv420p10(src, dst, false, error));
    const uint16_t y0 = static_cast<uint16_t>(dy[0] | (dy[1] << 8));
    CHECK(y0 == 512);
    store(y.data(), static_cast<uint16_t>((512 << 6) | 1));
    CHECK(!p010_to_yuv420p10(src, dst, false, error));
    CHECK(error == "p010_low_bits");
}

static void test_y410() {
    const int w = 2, h = 1;
    std::vector<uint8_t> packed(8, 0);
    const uint32_t pix = (300u) | (400u << 10) | (500u << 20);
    packed[0] = static_cast<uint8_t>(pix & 0xFF);
    packed[1] = static_cast<uint8_t>((pix >> 8) & 0xFF);
    packed[2] = static_cast<uint8_t>((pix >> 16) & 0xFF);
    packed[3] = static_cast<uint8_t>((pix >> 24) & 0xFF);
    PackedView src{w, h, packed.data(), nullptr, 8, 0};
    std::vector<uint8_t> dy(4), du(4), dv(4);
    PlanarView dst{w, h, dy.data(), du.data(), dv.data(), 4, 4, 4, 2};
    std::string error;
    CHECK(y410_to_yuv444p10(src, dst, error));
    const uint16_t y0 = static_cast<uint16_t>(dy[0] | (dy[1] << 8));
    const uint16_t u0 = static_cast<uint16_t>(du[0] | (du[1] << 8));
    const uint16_t v0 = static_cast<uint16_t>(dv[0] | (dv[1] << 8));
    CHECK(y0 == 400 && u0 == 300 && v0 == 500);
}

static AdapterCaps fake_nvidia() {
    AdapterCaps a;
    a.info.key = "10de:1c8d:00000000:00";
    a.info.name = "NVIDIA GeForce GTX 1050";
    a.info.vendor = "nvidia";
    a.info.role = "high_performance";
    a.info.usable = true;
    a.info.integrated = false;
    DecodeCap cap;
    cap.codec = "h264";
    cap.profile = "high";
    cap.bit_depth = 8;
    cap.chroma = "420";
    cap.max_width = 4096;
    cap.max_height = 4096;
    cap.parity = "passed";
    a.decode.push_back(cap);
    DecodeCap hevc = cap;
    hevc.codec = "hevc";
    hevc.profile = "main10";
    hevc.bit_depth = 10;
    a.decode.push_back(hevc);
    return a;
}

static AdapterCaps fake_intel() {
    AdapterCaps a = fake_nvidia();
    a.info.key = "8086:3e9b:00000000:00";
    a.info.name = "Intel UHD Graphics 630";
    a.info.vendor = "intel";
    a.info.role = "minimum_power";
    a.info.integrated = true;
    return a;
}

static void test_policy() {
    CapsSnapshot caps;
    caps.adapters.push_back(fake_nvidia());
    caps.adapters.push_back(fake_intel());
    StreamSpec hevc;
    hevc.codec = "hevc";
    hevc.bit_depth = 10;
    hevc.chroma = "420";
    hevc.width = 1920;
    hevc.height = 1080;
    HwOptions auto_mode;
    auto_mode.mode = "auto";
    RuntimeState plugged;
    plugged.on_battery = false;
    plugged.cpu_logical = 8;
    auto gpu = decide(hevc, auto_mode, caps, plugged);
    CHECK(gpu.backend == Backend::D3D11va);
    CHECK(gpu.adapter_key == "10de:1c8d:00000000:00");

    StreamSpec h264 = hevc;
    h264.codec = "h264";
    h264.bit_depth = 8;
    auto hybrid = decide(h264, auto_mode, caps, plugged);
    CHECK(hybrid.backend == Backend::D3D11va);
    CHECK(hybrid.adapter_key == "10de:1c8d:00000000:00");

    CapsSnapshot igpu_only;
    igpu_only.adapters.push_back(fake_intel());
    auto cpu = decide(h264, auto_mode, igpu_only, plugged);
    CHECK(cpu.backend == Backend::Cpu);
    CHECK(std::string(cpu.reason) == "heuristic");

    HwOptions pinned;
    pinned.mode = "auto";
    pinned.adapter_key = "10de:1c8d:00000000:00";
    auto pinned_gpu = decide(h264, pinned, caps, plugged);
    CHECK(pinned_gpu.backend == Backend::D3D11va);
    CHECK(std::string(pinned_gpu.reason) == "pinned_adapter");

    HwOptions force_cpu;
    force_cpu.mode = "cpu";
    CHECK(decide(hevc, force_cpu, caps, plugged).backend == Backend::Cpu);

    HwOptions force_gpu;
    force_gpu.mode = "gpu";
    CHECK(decide(h264, force_gpu, caps, plugged).backend == Backend::D3D11va);

    RuntimeState battery = plugged;
    battery.on_battery = true;
    auto_mode.battery_saver = true;
    auto igpu = decide(hevc, auto_mode, caps, battery);
    CHECK(igpu.adapter_key == "8086:3e9b:00000000:00");

    StreamSpec seek = hevc;
    seek.seek_interval = 45;
    CHECK(decide(seek, auto_mode, caps, plugged).backend == Backend::Cpu);

    StreamSpec mpeg4;
    mpeg4.codec = "mpeg4";
    mpeg4.bit_depth = 8;
    mpeg4.chroma = "420";
    mpeg4.width = 720;
    mpeg4.height = 480;
    HwOptions pin_intel;
    pin_intel.mode = "gpu";
    pin_intel.adapter_key = "8086:3e9b:00000000:00";
    auto mpeg4_cpu = decide(mpeg4, pin_intel, caps, plugged);
    CHECK(mpeg4_cpu.backend == Backend::Cpu);

    AdapterCaps quarantined = fake_nvidia();
    quarantined.quarantine.push_back({"hevc", "main10", "420", 10, "hd", "parity_failed", "now"});
    CapsSnapshot bad;
    bad.adapters.push_back(quarantined);
    CHECK(decide(hevc, force_gpu, bad, plugged).backend == Backend::Cpu);
}

static void test_memory_budget() {
    CHECK(extra_hw_frames_for(1920, 1080, 8, 3072, "light") == 4);
    CHECK(extra_hw_frames_for(1920, 1080, 8, 3072, "") == 4);
    const int balanced = extra_hw_frames_for(1920, 1080, 8, 3072, "balanced");
    CHECK(balanced >= 8 && balanced <= 48);
    const int maximum = extra_hw_frames_for(1920, 1080, 8, 3072, "max");
    CHECK(maximum >= 8 && maximum <= 100);
    CHECK(maximum + 20 <= 127);
    CHECK(maximum > balanced);
    CHECK(decode_lookahead_for("light") == 0);
    CHECK(decode_lookahead_for("balanced") == 12);
    CHECK(decode_lookahead_for("max") == 32);
    AdapterInfo nvidia = fake_nvidia().info;
    HwOptions light;
    light.memory_budget = "light";
    HwOptions max_budget;
    max_budget.memory_budget = "max";
    CHECK(default_sessions(nvidia, max_budget) == default_sessions(nvidia, light) * 2);
}

static const audioswitch::hw::SceneWorkShare *find_role(const std::vector<audioswitch::hw::SceneWorkShare> &rows,
                                                        const char *role) {
    for (const auto &row : rows) {
        if (row.role == role) return &row;
    }
    return nullptr;
}

static void test_scene_shares() {
    const std::string gtx = "10de:1c8d:00000000:00";
    const std::string intel = "8086:3e9b:00000000:00";
    auto light = plan_scene_shares("light", "gpu", gtx, true, intel, true);
    const auto *p = find_role(light, "preferred");
    CHECK(p && !p->skipped && p->weight == 1.0);
    const auto *aux = find_role(light, "auxiliary");
    CHECK(aux && aux->skipped);
    const auto *cpu = find_role(light, "cpu");
    CHECK(cpu && cpu->skipped);

    auto balanced = plan_scene_shares("balanced", "gpu", gtx, true, intel, true);
    p = find_role(balanced, "preferred");
    aux = find_role(balanced, "auxiliary");
    cpu = find_role(balanced, "cpu");
    CHECK(p && !p->skipped && p->weight > aux->weight);
    CHECK(aux && !aux->skipped);
    CHECK(cpu && cpu->skipped);

    auto maximum = plan_scene_shares("max", "gpu", gtx, true, intel, true);
    p = find_role(maximum, "preferred");
    aux = find_role(maximum, "auxiliary");
    cpu = find_role(maximum, "cpu");
    CHECK(p && aux && cpu);
    CHECK(!p->skipped && !aux->skipped && !cpu->skipped);
    CHECK(p->weight > aux->weight && aux->weight > cpu->weight);

    auto no_mpeg4 = plan_scene_shares("max", "gpu", gtx, true, intel, false);
    aux = find_role(no_mpeg4, "auxiliary");
    cpu = find_role(no_mpeg4, "cpu");
    p = find_role(no_mpeg4, "preferred");
    CHECK(aux && aux->skipped);
    CHECK(p && !p->skipped && p->weight > 0.7);
    CHECK(cpu && !cpu->skipped);

    auto cpu_only = plan_scene_shares("max", "cpu", gtx, true, intel, true);
    p = find_role(cpu_only, "cpu");
    CHECK(p && !p->skipped && p->weight == 1.0 && p->hwaccel == "cpu");
}

int main() {
    test_nv12();
    test_p010();
    test_y410();
    test_policy();
    test_memory_budget();
    test_scene_shares();
    if (failures) {
        std::printf("%d verificacao(oes) falharam\n", failures);
        return 1;
    }
    std::printf("hw: todas as verificacoes passaram\n");
    return 0;
}

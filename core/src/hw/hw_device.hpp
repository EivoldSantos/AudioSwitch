#pragma once

#include "hw_types.hpp"

#include <memory>
#include <string>
#include <vector>

struct ID3D11Device;
struct ID3D11VideoDevice;
struct AVBufferRef;

namespace audioswitch::hw {

std::vector<AdapterInfo> enumerate_adapters(std::string &error);
bool on_battery();
int cpu_logical_count();

struct DeviceHandle {
    ID3D11Device *device = nullptr;
    ID3D11VideoDevice *video = nullptr;
    AdapterInfo info;
    ~DeviceHandle();
    DeviceHandle() = default;
    DeviceHandle(const DeviceHandle &) = delete;
    DeviceHandle &operator=(const DeviceHandle &) = delete;
    DeviceHandle(DeviceHandle &&other) noexcept;
    DeviceHandle &operator=(DeviceHandle &&other) noexcept;
};

bool open_device(const AdapterInfo &info, DeviceHandle &out, std::string &error);
AVBufferRef *wrap_hw_device(ID3D11Device *device, std::string &error);

std::string vendor_name(uint32_t vendor_id);
std::string make_adapter_key(const AdapterInfo &info);

}  // namespace audioswitch::hw

#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "core/device_info.hpp"
#include "core/result.hpp"

namespace pigeon {

inline constexpr std::uint16_t kDiscoveryPort = 47820U;
inline constexpr std::string_view kDiscoveryMulticastGroup = "239.255.42.99";
inline constexpr std::size_t kMaxDeviceNameBytes = 64U;

enum class DiscoveryPacketType : std::uint8_t {
    Announce = 0,
    Query = 1,
    Goodbye = 2
};

struct DiscoveryPacket {
    DiscoveryPacketType type{DiscoveryPacketType::Announce};
    Fingerprint fingerprint{};
    std::uint16_t tcp_port{0};
    DevicePlatform platform{DevicePlatform::Unknown};
    std::string device_name;

    [[nodiscard]] bool operator==(const DiscoveryPacket&) const = default;
};

[[nodiscard]] std::string SanitizeDeviceName(std::string_view raw_utf8);
[[nodiscard]] std::vector<std::uint8_t> EncodeDiscoveryPacket(const DiscoveryPacket& pkt);
[[nodiscard]] Result<DiscoveryPacket> DecodeDiscoveryPacket(std::span<const std::uint8_t> data);

} // namespace pigeon

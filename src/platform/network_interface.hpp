#pragma once

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "platform/endpoint.hpp"

namespace pigeon {

struct NetworkInterfaceInfo {
    std::string name;
    std::string description;
    bool is_up{false};
    bool is_loopback{false};
    bool is_point_to_point{false};
    std::optional<IpAddress> ipv4;
    std::optional<IpAddress> ipv4_broadcast;
    std::optional<IpAddress> ipv6;

    [[nodiscard]] bool operator==(const NetworkInterfaceInfo&) const = default;
};

[[nodiscard]] inline std::optional<IpAddress> ComputeIpv4Broadcast(const IpAddress& ip,
                                                                   std::uint8_t prefix_len) noexcept {
    if (!ip.IsV4() || prefix_len == 0U || prefix_len >= 32U) {
        return std::nullopt;
    }
    const auto& v4 = ip.AsV4();
    const std::uint32_t ip_host = (static_cast<std::uint32_t>(v4[0]) << 24U) |
                                  (static_cast<std::uint32_t>(v4[1]) << 16U) |
                                  (static_cast<std::uint32_t>(v4[2]) << 8U) |
                                  static_cast<std::uint32_t>(v4[3]);
    const std::uint32_t mask = (~std::uint32_t{0U}) << (32U - prefix_len);
    const std::uint32_t bcast = ip_host | (~mask);
    return IpAddress(IpAddress::V4Bytes{
        static_cast<std::uint8_t>((bcast >> 24U) & 0xFFU),
        static_cast<std::uint8_t>((bcast >> 16U) & 0xFFU),
        static_cast<std::uint8_t>((bcast >> 8U) & 0xFFU),
        static_cast<std::uint8_t>(bcast & 0xFFU),
    });
}

[[nodiscard]] std::vector<NetworkInterfaceInfo> EnumerateNetworkInterfaces();

} // namespace pigeon

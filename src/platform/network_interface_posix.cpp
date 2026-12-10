#include "platform/network_interface.hpp"

#include <arpa/inet.h>
#include <cstring>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <unordered_map>

namespace pigeon {

std::vector<NetworkInterfaceInfo> EnumerateNetworkInterfaces() {
    std::vector<NetworkInterfaceInfo> out;
    ifaddrs* raw = nullptr;
    if (::getifaddrs(&raw) != 0 || raw == nullptr) {
        return out;
    }

    std::unordered_map<std::string, std::size_t> by_name;
    for (const ifaddrs* cur = raw; cur != nullptr; cur = cur->ifa_next) {
        if (cur->ifa_name == nullptr || cur->ifa_addr == nullptr) {
            continue;
        }
        const std::string name(cur->ifa_name);
        auto [it, inserted] = by_name.emplace(name, out.size());
        if (inserted) {
            NetworkInterfaceInfo info;
            info.name = name;
            info.description = name;
            info.is_up = (cur->ifa_flags & IFF_UP) != 0;
            info.is_loopback = (cur->ifa_flags & IFF_LOOPBACK) != 0;
            info.is_point_to_point = (cur->ifa_flags & IFF_POINTOPOINT) != 0;
            out.push_back(std::move(info));
        }
        auto& info = out[it->second];
        if (cur->ifa_addr->sa_family == AF_INET && !info.ipv4.has_value()) {
            const auto* sa4 = reinterpret_cast<const sockaddr_in*>(cur->ifa_addr);
            IpAddress::V4Bytes v4{};
            std::memcpy(v4.data(), &sa4->sin_addr, 4U);
            info.ipv4 = IpAddress(v4);
            if ((cur->ifa_flags & IFF_BROADCAST) != 0 && cur->ifa_broadaddr != nullptr &&
                cur->ifa_broadaddr->sa_family == AF_INET) {
                const auto* bsa4 = reinterpret_cast<const sockaddr_in*>(cur->ifa_broadaddr);
                IpAddress::V4Bytes b4{};
                std::memcpy(b4.data(), &bsa4->sin_addr, 4U);
                info.ipv4_broadcast = IpAddress(b4);
            } else if (cur->ifa_netmask != nullptr && cur->ifa_netmask->sa_family == AF_INET) {
                const auto* msa4 = reinterpret_cast<const sockaddr_in*>(cur->ifa_netmask);
                IpAddress::V4Bytes m4{};
                std::memcpy(m4.data(), &msa4->sin_addr, 4U);
                const std::uint32_t mask_host = (static_cast<std::uint32_t>(m4[0]) << 24U) |
                                                (static_cast<std::uint32_t>(m4[1]) << 16U) |
                                                (static_cast<std::uint32_t>(m4[2]) << 8U) |
                                                static_cast<std::uint32_t>(m4[3]);
                if (mask_host != 0U && mask_host != 0xFFFFFFFFU) {
                    IpAddress::V4Bytes b4{};
                    for (std::size_t i = 0; i < 4U; ++i) {
                        b4[i] = static_cast<std::uint8_t>(v4[i] | static_cast<std::uint8_t>(~m4[i]));
                    }
                    info.ipv4_broadcast = IpAddress(b4);
                }
            }
        } else if (cur->ifa_addr->sa_family == AF_INET6 && !info.ipv6.has_value()) {
            const auto* sa6 = reinterpret_cast<const sockaddr_in6*>(cur->ifa_addr);
            IpAddress::V6Bytes v6{};
            std::memcpy(v6.data(), &sa6->sin6_addr, 16U);
            info.ipv6 = IpAddress(v6);
        }
    }
    ::freeifaddrs(raw);
    return out;
}

} // namespace pigeon

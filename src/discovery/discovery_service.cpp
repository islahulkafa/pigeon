#include "discovery/discovery_service.hpp"

#include "platform/network_interface.hpp"

#include <algorithm>
#include <array>

namespace pigeon {

Result<void> DiscoveryService::Start(Fingerprint self_fp, std::uint16_t tcp_port,
                                     DevicePlatform platform, std::string device_name,
                                     std::uint16_t discovery_port, bool loopback_only) {
    Stop();

    auto group_ip = IpAddress::Parse(kDiscoveryMulticastGroup);
    if (!group_ip) {
        return std::unexpected(group_ip.error());
    }

    auto rx = NativeSocket::CreateUdp(false);
    if (!rx) {
        return std::unexpected(rx.error());
    }
    if (auto r = rx->SetReuseAddr(true); !r) {
        return std::unexpected(r.error());
    }
    (void)rx->SetBroadcast(true);
    if (auto r = rx->SetNonBlocking(true); !r) {
        return std::unexpected(r.error());
    }
    if (auto r = rx->Bind(Endpoint{IpAddress::AnyV4(), discovery_port}); !r) {
        return std::unexpected(r.error());
    }

    std::scoped_lock lock(mu_);
    self_fp_ = self_fp;
    tcp_port_ = tcp_port;
    platform_ = platform;
    device_name_ = SanitizeDeviceName(device_name);
    loopback_only_ = loopback_only;
    multicast_endpoint_ = Endpoint{*group_ip, discovery_port};
    rx_socket_ = std::move(*rx);
    rx_handle_.store(rx_socket_.NativeHandle(), std::memory_order_release);
    joined_multicast_ifaces_.clear();
    tx_interfaces_.clear();

    if (loopback_only_) {
        (void)rx_socket_.SetMulticastLoopV4(true);
        (void)rx_socket_.JoinMulticastV4(*group_ip, IpAddress::LoopbackV4());
        joined_multicast_ifaces_.push_back(IpAddress::LoopbackV4());
        auto tx = NativeSocket::CreateUdp(false);
        if (tx.has_value()) {
            (void)tx->SetNonBlocking(true);
            (void)tx->SetMulticastLoopV4(true);
            (void)tx->SetMulticastInterfaceV4(IpAddress::LoopbackV4());
            tx_interfaces_.push_back(TxInterface{
                .local_ip = IpAddress::LoopbackV4(),
                .broadcast_ip = std::nullopt,
                .socket = std::move(*tx),
            });
        }
    } else {
        (void)rx_socket_.SetMulticastLoopV4(false);
        RefreshInterfacesLocked();
    }

    started_ = true;
    return {};
}

void DiscoveryService::Stop() noexcept {
    std::scoped_lock lock(mu_);
    if (started_) {
        SendPacketToGroupLocked(DiscoveryPacket{
            .type = DiscoveryPacketType::Goodbye,
            .fingerprint = self_fp_,
            .tcp_port = tcp_port_,
            .platform = platform_,
            .device_name = device_name_,
        });
        started_ = false;
    }
    tx_interfaces_.clear();
    joined_multicast_ifaces_.clear();
    rx_handle_.store(kInvalidSocket, std::memory_order_release);
    rx_socket_.Close();
}

void DiscoveryService::SetDiscoverable(bool enabled) noexcept {
    std::scoped_lock lock(mu_);
    discoverable_ = enabled;
}

bool DiscoveryService::IsDiscoverable() const noexcept {
    std::scoped_lock lock(mu_);
    return discoverable_;
}

void DiscoveryService::SetDeviceName(std::string name) {
    std::scoped_lock lock(mu_);
    device_name_ = SanitizeDeviceName(name);
}

void DiscoveryService::RefreshInterfaces() {
    std::scoped_lock lock(mu_);
    if (!started_ || loopback_only_) {
        return;
    }
    RefreshInterfacesLocked();
}

void DiscoveryService::RefreshInterfacesLocked() {
    struct ActiveIface {
        IpAddress ip;
        std::optional<IpAddress> bcast;
        bool operator==(const ActiveIface&) const = default;
    };

    std::vector<ActiveIface> desired;
    const auto ifaces = EnumerateNetworkInterfaces();
    for (const auto& iface : ifaces) {
        if (!iface.is_up || iface.is_loopback || iface.is_point_to_point ||
            !iface.ipv4.has_value()) {
            continue;
        }
        const bool dup = std::any_of(desired.begin(), desired.end(),
                                     [&](const ActiveIface& a) { return a.ip == *iface.ipv4; });
        if (!dup) {
            desired.push_back(ActiveIface{.ip = *iface.ipv4, .bcast = iface.ipv4_broadcast});
        }
    }

    bool same = (desired.size() == tx_interfaces_.size()) && !tx_interfaces_.empty();
    if (same) {
        for (std::size_t i = 0; i < desired.size(); ++i) {
            if (tx_interfaces_[i].local_ip != desired[i].ip ||
                tx_interfaces_[i].broadcast_ip != desired[i].bcast) {
                same = false;
                break;
            }
        }
    }
    if (same) {
        return;
    }

    tx_interfaces_.clear();
    bool joined_any = !joined_multicast_ifaces_.empty();
    for (const auto& item : desired) {
        const bool already_joined =
            std::find(joined_multicast_ifaces_.begin(), joined_multicast_ifaces_.end(), item.ip) !=
            joined_multicast_ifaces_.end();
        if (!already_joined) {
            if (rx_socket_.JoinMulticastV4(multicast_endpoint_.ip, item.ip).has_value()) {
                joined_multicast_ifaces_.push_back(item.ip);
                joined_any = true;
            }
        }

        auto tx = NativeSocket::CreateUdp(false);
        if (!tx.has_value()) {
            continue;
        }
        (void)tx->SetNonBlocking(true);
        (void)tx->SetBroadcast(true);
        (void)tx->SetMulticastLoopV4(false);
        const bool bound = tx->Bind(Endpoint{item.ip, 0}).has_value();
        const bool mcast_ok = tx->SetMulticastInterfaceV4(item.ip).has_value();
        if (bound || mcast_ok) {
            tx_interfaces_.push_back(TxInterface{
                .local_ip = item.ip,
                .broadcast_ip = item.bcast,
                .socket = std::move(*tx),
            });
        }
    }

    if (!joined_any) {
        if (rx_socket_.JoinMulticastV4(multicast_endpoint_.ip, IpAddress::AnyV4()).has_value()) {
            joined_multicast_ifaces_.push_back(IpAddress::AnyV4());
        }
    }
    if (tx_interfaces_.empty()) {
        auto tx = NativeSocket::CreateUdp(false);
        if (tx.has_value()) {
            (void)tx->SetNonBlocking(true);
            (void)tx->SetBroadcast(true);
            tx_interfaces_.push_back(TxInterface{
                .local_ip = IpAddress::AnyV4(),
                .broadcast_ip = std::nullopt,
                .socket = std::move(*tx),
            });
        }
    }
}

void DiscoveryService::SendPacketToGroupLocked(const DiscoveryPacket& pkt) {
    if (!started_) {
        return;
    }
    const auto bytes = EncodeDiscoveryPacket(pkt);
    const auto span = std::span<const std::byte>(reinterpret_cast<const std::byte*>(bytes.data()),
                                                 bytes.size());
    for (auto& entry : tx_interfaces_) {
        (void)entry.socket.SendTo(span, multicast_endpoint_);
        if (!loopback_only_ && entry.broadcast_ip.has_value()) {
            (void)entry.socket.SendTo(span, Endpoint{*entry.broadcast_ip, multicast_endpoint_.port});
        }
    }
}

void DiscoveryService::SendAnnounce() {
    std::scoped_lock lock(mu_);
    if (!discoverable_) {
        return;
    }
    SendPacketToGroupLocked(DiscoveryPacket{
        .type = DiscoveryPacketType::Announce,
        .fingerprint = self_fp_,
        .tcp_port = tcp_port_,
        .platform = platform_,
        .device_name = device_name_,
    });
}

void DiscoveryService::SendQuery() {
    std::scoped_lock lock(mu_);
    SendPacketToGroupLocked(DiscoveryPacket{
        .type = DiscoveryPacketType::Query,
        .fingerprint = self_fp_,
        .tcp_port = tcp_port_,
        .platform = platform_,
        .device_name = device_name_,
    });
}

void DiscoveryService::SendGoodbye() {
    std::scoped_lock lock(mu_);
    SendPacketToGroupLocked(DiscoveryPacket{
        .type = DiscoveryPacketType::Goodbye,
        .fingerprint = self_fp_,
        .tcp_port = tcp_port_,
        .platform = platform_,
        .device_name = device_name_,
    });
}

void DiscoveryService::SendQueryTo(const Endpoint& target) {
    std::scoped_lock lock(mu_);
    if (!started_ || !rx_socket_.IsValid()) {
        return;
    }
    const auto bytes = EncodeDiscoveryPacket(DiscoveryPacket{
        .type = DiscoveryPacketType::Query,
        .fingerprint = self_fp_,
        .tcp_port = tcp_port_,
        .platform = platform_,
        .device_name = device_name_,
    });
    const auto span = std::span<const std::byte>(reinterpret_cast<const std::byte*>(bytes.data()),
                                                 bytes.size());
    (void)rx_socket_.SendTo(span, target);
}

std::vector<ReceivedDiscovery> DiscoveryService::PollIncoming() {
    std::scoped_lock lock(mu_);
    std::vector<ReceivedDiscovery> out;
    if (!started_) {
        return out;
    }

    std::array<std::byte, 512> buf{};
    for (int i = 0; i < 64; ++i) {
        auto recv = rx_socket_.RecvFrom(buf);
        if (!recv || !recv->has_value()) {
            break;
        }
        const auto [n, sender_ep] = **recv;
        const auto u8_span = std::span<const std::uint8_t>(
            reinterpret_cast<const std::uint8_t*>(buf.data()), n);
        auto decoded = DecodeDiscoveryPacket(u8_span);
        if (!decoded) {
            continue;
        }
        if (decoded->fingerprint == self_fp_) {
            continue;
        }
        if (decoded->type == DiscoveryPacketType::Query && discoverable_) {
            const auto reply = EncodeDiscoveryPacket(DiscoveryPacket{
                .type = DiscoveryPacketType::Announce,
                .fingerprint = self_fp_,
                .tcp_port = tcp_port_,
                .platform = platform_,
                .device_name = device_name_,
            });
            const auto rspan = std::span<const std::byte>(
                reinterpret_cast<const std::byte*>(reply.data()), reply.size());
            const Endpoint discovery_ep{sender_ep.ip, multicast_endpoint_.port};
            (void)rx_socket_.SendTo(rspan, discovery_ep);
            if (sender_ep.port != 0U && sender_ep.port != multicast_endpoint_.port) {
                (void)rx_socket_.SendTo(rspan, sender_ep);
            }
        }
        out.push_back(ReceivedDiscovery{.packet = std::move(*decoded), .source_ip = sender_ep.ip});
    }
    return out;
}

} // namespace pigeon

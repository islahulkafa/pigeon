#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "core/device_info.hpp"
#include "core/result.hpp"
#include "discovery/discovery_codec.hpp"
#include "platform/endpoint.hpp"
#include "platform/socket.hpp"

namespace pigeon {

struct ReceivedDiscovery {
    DiscoveryPacket packet;
    IpAddress source_ip;
};

class DiscoveryService {
public:
    DiscoveryService() = default;
    ~DiscoveryService() noexcept { Stop(); }

    DiscoveryService(const DiscoveryService&) = delete;
    DiscoveryService& operator=(const DiscoveryService&) = delete;

    [[nodiscard]] Result<void> Start(Fingerprint self_fp, std::uint16_t tcp_port,
                                     DevicePlatform platform, std::string device_name,
                                     std::uint16_t discovery_port = kDiscoveryPort,
                                     bool loopback_only = false);
    void Stop() noexcept;

    void SetDiscoverable(bool enabled) noexcept;
    [[nodiscard]] bool IsDiscoverable() const noexcept;
    void SetDeviceName(std::string name);
    void RefreshInterfaces();

    void SendAnnounce();
    void SendQuery();
    void SendGoodbye();
    void SendQueryTo(const Endpoint& target);

    [[nodiscard]] std::vector<ReceivedDiscovery> PollIncoming();
    [[nodiscard]] NativeSocketHandle SocketHandle() const noexcept {
        return rx_handle_.load(std::memory_order_acquire);
    }

private:
    struct TxInterface {
        IpAddress local_ip{};
        std::optional<IpAddress> broadcast_ip;
        NativeSocket socket;
    };

    void RefreshInterfacesLocked();
    void SendPacketToGroupLocked(const DiscoveryPacket& pkt);

    mutable std::mutex mu_;
    NativeSocket rx_socket_;
    std::atomic<NativeSocketHandle> rx_handle_{kInvalidSocket};
    std::vector<TxInterface> tx_interfaces_;
    std::vector<IpAddress> joined_multicast_ifaces_;
    Endpoint multicast_endpoint_{};
    Fingerprint self_fp_{};
    std::uint16_t tcp_port_{0};
    DevicePlatform platform_{DevicePlatform::Unknown};
    std::string device_name_;
    bool discoverable_{true};
    bool started_{false};
    bool loopback_only_{false};
};

} // namespace pigeon

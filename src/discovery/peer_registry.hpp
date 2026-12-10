#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "core/device_info.hpp"
#include "discovery/discovery_codec.hpp"
#include "platform/endpoint.hpp"

namespace pigeon {

struct PeerInfo {
    Fingerprint fingerprint{};
    std::string device_name;
    DevicePlatform platform{DevicePlatform::Unknown};
    Endpoint tcp_endpoint{};
    bool manual{false};
    std::chrono::steady_clock::time_point last_seen{};
};

class PeerRegistry {
public:
    static constexpr auto kPeerExpiry = std::chrono::seconds(15);

    explicit PeerRegistry(Fingerprint self_fingerprint) noexcept
        : self_fingerprint_(self_fingerprint) {}

    bool OnDiscoveryPacket(const DiscoveryPacket& pkt, const IpAddress& source_ip,
                           std::chrono::steady_clock::time_point now);
    void AddManualPeer(const Endpoint& tcp_endpoint, std::string display_name,
                       std::chrono::steady_clock::time_point now,
                       std::optional<Fingerprint> pinned_fp = std::nullopt);
    void UpdatePeerIdentity(const Endpoint& tcp_endpoint, const Fingerprint& fp,
                            std::string display_name, DevicePlatform platform,
                            std::chrono::steady_clock::time_point now);
    bool PruneExpired(std::chrono::steady_clock::time_point now);

    [[nodiscard]] std::vector<PeerInfo> ListPeers() const;
    [[nodiscard]] std::optional<PeerInfo> FindByFingerprint(const Fingerprint& fp) const;

private:
    Fingerprint self_fingerprint_{};
    std::vector<PeerInfo> peers_;
};

} // namespace pigeon

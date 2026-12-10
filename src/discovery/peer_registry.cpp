#include "discovery/peer_registry.hpp"

#include <algorithm>

namespace pigeon {

bool PeerRegistry::OnDiscoveryPacket(const DiscoveryPacket& pkt, const IpAddress& source_ip,
                                     std::chrono::steady_clock::time_point now) {
    if (pkt.fingerprint == self_fingerprint_) {
        return false;
    }

    if (pkt.type == DiscoveryPacketType::Goodbye) {
        const auto erased = std::erase_if(
            peers_, [&](const PeerInfo& p) { return !p.manual && p.fingerprint == pkt.fingerprint; });
        return erased > 0U;
    }

    if (pkt.tcp_port == 0U) {
        return false;
    }

    for (auto& existing : peers_) {
        if (existing.fingerprint == pkt.fingerprint) {
            const bool changed = (existing.device_name != pkt.device_name) ||
                                 (existing.platform != pkt.platform) ||
                                 (existing.tcp_endpoint.ip != source_ip) ||
                                 (existing.tcp_endpoint.port != pkt.tcp_port);
            existing.device_name = pkt.device_name;
            existing.platform = pkt.platform;
            existing.tcp_endpoint = Endpoint{source_ip, pkt.tcp_port};
            existing.last_seen = now;
            return changed;
        }
    }

    // Upgrade a manual placeholder matching the same TCP endpoint if present
    for (auto& existing : peers_) {
        if (existing.manual && existing.tcp_endpoint == Endpoint{source_ip, pkt.tcp_port}) {
            existing.fingerprint = pkt.fingerprint;
            existing.device_name = pkt.device_name;
            existing.platform = pkt.platform;
            existing.last_seen = now;
            return true;
        }
    }

    peers_.push_back(PeerInfo{
        .fingerprint = pkt.fingerprint,
        .device_name = pkt.device_name,
        .platform = pkt.platform,
        .tcp_endpoint = Endpoint{source_ip, pkt.tcp_port},
        .manual = false,
        .last_seen = now,
    });
    return true;
}

void PeerRegistry::AddManualPeer(const Endpoint& tcp_endpoint, std::string display_name,
                                 std::chrono::steady_clock::time_point now,
                                 std::optional<Fingerprint> pinned_fp) {
    if (pinned_fp.has_value() && *pinned_fp == self_fingerprint_) {
        return;
    }
    for (auto& existing : peers_) {
        const bool fp_match = pinned_fp.has_value() && existing.fingerprint == *pinned_fp;
        if (existing.tcp_endpoint == tcp_endpoint || fp_match) {
            existing.tcp_endpoint = tcp_endpoint;
            existing.manual = true;
            if (pinned_fp.has_value()) {
                existing.fingerprint = *pinned_fp;
            }
            if (!display_name.empty()) {
                existing.device_name = SanitizeDeviceName(display_name);
            }
            existing.last_seen = now;
            return;
        }
    }
    peers_.push_back(PeerInfo{
        .fingerprint = pinned_fp.value_or(Fingerprint{}),
        .device_name =
            display_name.empty() ? tcp_endpoint.ToString() : SanitizeDeviceName(display_name),
        .platform = DevicePlatform::Unknown,
        .tcp_endpoint = tcp_endpoint,
        .manual = true,
        .last_seen = now,
    });
}

void PeerRegistry::UpdatePeerIdentity(const Endpoint& tcp_endpoint, const Fingerprint& fp,
                                      std::string display_name, DevicePlatform platform,
                                      std::chrono::steady_clock::time_point now) {
    if (fp == self_fingerprint_) {
        return;
    }
    for (auto& existing : peers_) {
        if (existing.fingerprint == fp || existing.tcp_endpoint == tcp_endpoint) {
            existing.fingerprint = fp;
            if (!display_name.empty()) {
                existing.device_name = SanitizeDeviceName(display_name);
            }
            if (platform != DevicePlatform::Unknown) {
                existing.platform = platform;
            }
            existing.tcp_endpoint = tcp_endpoint;
            existing.last_seen = now;
            return;
        }
    }
}

bool PeerRegistry::PruneExpired(std::chrono::steady_clock::time_point now) {
    const auto erased = std::erase_if(peers_, [&](const PeerInfo& p) {
        return !p.manual && (now - p.last_seen) >= kPeerExpiry;
    });
    return erased > 0U;
}

std::vector<PeerInfo> PeerRegistry::ListPeers() const {
    auto copy = peers_;
    std::ranges::sort(copy, [](const PeerInfo& a, const PeerInfo& b) {
        if (a.device_name != b.device_name) {
            return a.device_name < b.device_name;
        }
        return a.fingerprint < b.fingerprint;
    });
    return copy;
}

std::optional<PeerInfo> PeerRegistry::FindByFingerprint(const Fingerprint& fp) const {
    for (const auto& p : peers_) {
        if (p.fingerprint == fp) {
            return p;
        }
    }
    return std::nullopt;
}

} // namespace pigeon

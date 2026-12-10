#include <gtest/gtest.h>

#include "discovery/peer_registry.hpp"

namespace {

TEST(PeerRegistryTest, SelfFilterDedupeAndExpiry) {
    pigeon::Fingerprint self_fp{};
    self_fp.fill(0x01);
    pigeon::PeerRegistry reg(self_fp);

    const auto t0 = std::chrono::steady_clock::now();

    // Own announce ignored
    pigeon::DiscoveryPacket self_pkt{
        .type = pigeon::DiscoveryPacketType::Announce,
        .fingerprint = self_fp,
        .tcp_port = 40000,
        .platform = pigeon::DevicePlatform::Windows,
        .device_name = "MyPC",
    };
    EXPECT_FALSE(reg.OnDiscoveryPacket(self_pkt, pigeon::IpAddress::Parse("192.168.1.5").value(), t0));
    EXPECT_TRUE(reg.ListPeers().empty());

    // Same peer seen on two interfaces dedupes by fingerprint
    pigeon::Fingerprint peer_fp{};
    peer_fp.fill(0x99);
    pigeon::DiscoveryPacket peer_pkt{
        .type = pigeon::DiscoveryPacketType::Announce,
        .fingerprint = peer_fp,
        .tcp_port = 41000,
        .platform = pigeon::DevicePlatform::Android,
        .device_name = "Phone",
    };
    EXPECT_TRUE(
        reg.OnDiscoveryPacket(peer_pkt, pigeon::IpAddress::Parse("192.168.1.10").value(), t0));
    EXPECT_TRUE(
        reg.OnDiscoveryPacket(peer_pkt, pigeon::IpAddress::Parse("10.0.0.10").value(), t0));
    const auto peers = reg.ListPeers();
    ASSERT_EQ(peers.size(), 1U);
    EXPECT_EQ(peers[0].tcp_endpoint.ip.ToString(), "10.0.0.10");

    // Still alive at 14s, expired at 15s
    EXPECT_FALSE(reg.PruneExpired(t0 + std::chrono::seconds(14)));
    EXPECT_EQ(reg.ListPeers().size(), 1U);
    EXPECT_TRUE(reg.PruneExpired(t0 + std::chrono::seconds(15)));
    EXPECT_TRUE(reg.ListPeers().empty());
}

} // namespace

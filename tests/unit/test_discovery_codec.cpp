#include <gtest/gtest.h>

#include "discovery/discovery_codec.hpp"

#include <string>
#include <vector>

namespace {

TEST(DiscoveryCodecTest, RoundTripsAndSanitizesNames) {
    pigeon::DiscoveryPacket pkt{};
    pkt.type = pigeon::DiscoveryPacketType::Announce;
    pkt.fingerprint.fill(0x42);
    pkt.tcp_port = 51234;
    pkt.platform = pigeon::DevicePlatform::Android;
    pkt.device_name = "Pixel 9 Pro";

    const auto bytes = pigeon::EncodeDiscoveryPacket(pkt);
    const auto decoded = pigeon::DecodeDiscoveryPacket(bytes);
    ASSERT_TRUE(decoded.has_value()) << decoded.error().ToString();
    EXPECT_EQ(*decoded, pkt);

    // Invalid UTF-8 and > 64 bytes safely sanitized
    std::string nasty(80, 'a');
    nasty[2] = '\x07';
    nasty[3] = static_cast<char>(0xFF);
    const std::string clean = pigeon::SanitizeDeviceName(nasty);
    EXPECT_LE(clean.size(), pigeon::kMaxDeviceNameBytes);
    EXPECT_EQ(clean.find('\x07'), std::string::npos);
    EXPECT_EQ(clean.find(static_cast<char>(0xFF)), std::string::npos);
}

TEST(DiscoveryCodecTest, RejectsShortAndBadMagicPackets) {
    EXPECT_FALSE(pigeon::DecodeDiscoveryPacket({}).has_value());
    std::vector<std::uint8_t> short_pkt(20, 0);
    EXPECT_FALSE(pigeon::DecodeDiscoveryPacket(short_pkt).has_value());

    pigeon::DiscoveryPacket pkt{};
    pkt.tcp_port = 1234;
    pkt.device_name = "Test";
    auto bytes = pigeon::EncodeDiscoveryPacket(pkt);
    bytes[0] = 'X';
    EXPECT_FALSE(pigeon::DecodeDiscoveryPacket(bytes).has_value());
}

} // namespace

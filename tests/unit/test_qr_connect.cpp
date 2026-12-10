#include <gtest/gtest.h>

#include "trust/connect_uri.hpp"
#include "trust/qr_code.hpp"

namespace {

TEST(ConnectUriTest, RoundTripsIpv4AndIpv6WithFingerprintAndName) {
    pigeon::Fingerprint fp{};
    for (std::size_t i = 0; i < fp.size(); ++i) {
        fp[i] = static_cast<std::uint8_t>(i * 7U + 3U);
    }

    const auto v4 = pigeon::Endpoint{*pigeon::IpAddress::Parse("172.25.246.151"), 47821U};
    const std::string uri4 = pigeon::FormatConnectUri(v4, fp, "My Desktop & PC");
    const auto parsed4 = pigeon::ParseConnectUri(uri4);
    ASSERT_TRUE(parsed4.has_value()) << parsed4.error().ToString();
    EXPECT_EQ(parsed4->endpoint, v4);
    EXPECT_EQ(parsed4->fingerprint, fp);
    EXPECT_EQ(parsed4->device_name, "My Desktop & PC");

    const auto v6 = pigeon::Endpoint{*pigeon::IpAddress::Parse("fe80::1"), 50000U};
    const std::string uri6 = pigeon::FormatConnectUri(v6, fp, "Pixel 9");
    const auto parsed6 = pigeon::ParseConnectUri(uri6);
    ASSERT_TRUE(parsed6.has_value()) << parsed6.error().ToString();
    EXPECT_EQ(parsed6->endpoint, v6);
    EXPECT_EQ(parsed6->fingerprint, fp);
    EXPECT_EQ(parsed6->device_name, "Pixel 9");
}

TEST(ConnectUriTest, RejectsInvalidUris) {
    EXPECT_FALSE(pigeon::ParseConnectUri("http://192.168.1.1:47821").has_value());
    EXPECT_FALSE(pigeon::ParseConnectUri("pigeon://192.168.1.1").has_value());
    EXPECT_FALSE(pigeon::ParseConnectUri("pigeon://192.168.1.1:0").has_value());
    EXPECT_FALSE(pigeon::ParseConnectUri("pigeon://192.168.1.1:70000").has_value());
    EXPECT_FALSE(pigeon::ParseConnectUri("pigeon://not_an_ip:47821").has_value());
    EXPECT_FALSE(pigeon::ParseConnectUri("pigeon://192.168.1.1:47821?fp=abcd").has_value());
}

TEST(QrCodeTest, GeneratesValidMatrixAndFinderPatterns) {
    pigeon::Fingerprint fp{};
    fp.fill(0xA5U);
    const std::string uri = pigeon::FormatConnectUri(
        pigeon::Endpoint{*pigeon::IpAddress::Parse("192.168.1.42"), 47821U}, fp, "DESKTOP-PIGEON");

    const auto qr = pigeon::GenerateQrCode(uri);
    ASSERT_TRUE(qr.has_value()) << qr.error().ToString();
    EXPECT_GE(qr->size, 21);
    EXPECT_EQ(qr->modules.size(), static_cast<std::size_t>(qr->size * qr->size));

    // Top-left 7x7 finder pattern outer border & center 3x3 must be dark
    for (int i = 0; i < 7; ++i) {
        EXPECT_TRUE(qr->At(i, 0));
        EXPECT_TRUE(qr->At(i, 6));
        EXPECT_TRUE(qr->At(0, i));
        EXPECT_TRUE(qr->At(6, i));
    }
    EXPECT_TRUE(qr->At(3, 3));
    EXPECT_FALSE(qr->At(1, 1));
    EXPECT_TRUE(qr->At(qr->size - 4, 3));
    EXPECT_TRUE(qr->At(3, qr->size - 4));

    EXPECT_FALSE(pigeon::GenerateQrCode("").has_value());
    EXPECT_FALSE(pigeon::GenerateQrCode(std::string(300U, 'x')).has_value());
}

} // namespace

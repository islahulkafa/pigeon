#include <gtest/gtest.h>

#include "core/device_info.hpp"
#include "core/result.hpp"
#include "core/version.hpp"
#include "platform/endpoint.hpp"
#include "platform/network_interface.hpp"
#include "platform/poller.hpp"
#include "platform/socket.hpp"

namespace {

TEST(SmokeTest, VersionAndResult) {
    EXPECT_FALSE(pigeon::VersionString().empty());

    pigeon::Result<int> ok = 42;
    ASSERT_TRUE(ok.has_value());
    EXPECT_EQ(*ok, 42);

    pigeon::Result<int> err = pigeon::MakeError(pigeon::ErrorCode::InvalidArgument, "bad input");
    ASSERT_FALSE(err.has_value());
    EXPECT_EQ(err.error().code, pigeon::ErrorCode::InvalidArgument);
    EXPECT_NE(err.error().ToString().find("bad input"), std::string::npos);
}

TEST(SmokeTest, LoopbackSocketAndPoller) {
    auto server = pigeon::NativeSocket::CreateTcp(false);
    ASSERT_TRUE(server.has_value()) << server.error().ToString();
    ASSERT_TRUE(server->SetReuseAddr(true).has_value());
    ASSERT_TRUE(server->Bind(pigeon::Endpoint{pigeon::IpAddress::LoopbackV4(), 0}).has_value());
    ASSERT_TRUE(server->Listen().has_value());

    auto ep = server->LocalEndpoint();
    ASSERT_TRUE(ep.has_value());
    EXPECT_GT(ep->port, 0U);

    auto poller = pigeon::Poller::Create();
    ASSERT_TRUE(poller.has_value()) << poller.error().ToString();
    ASSERT_TRUE(poller->Add(server->NativeHandle(), pigeon::PollEvents::Read).has_value());
    poller->WakeUp();
    auto ready = poller->Poll(std::chrono::milliseconds(50));
    ASSERT_TRUE(ready.has_value());
}

TEST(SmokeTest, Ipv4BroadcastAndUdpBroadcastOption) {
    const auto usb_ip = pigeon::IpAddress::Parse("172.25.246.84");
    ASSERT_TRUE(usb_ip.has_value());
    const auto bcast24 = pigeon::ComputeIpv4Broadcast(*usb_ip, 24U);
    ASSERT_TRUE(bcast24.has_value());
    EXPECT_EQ(bcast24->ToString(), "172.25.246.255");

    const auto bcast20 = pigeon::ComputeIpv4Broadcast(*usb_ip, 20U);
    ASSERT_TRUE(bcast20.has_value());
    EXPECT_EQ(bcast20->ToString(), "172.25.255.255");

    EXPECT_FALSE(pigeon::ComputeIpv4Broadcast(*usb_ip, 32U).has_value());
    EXPECT_FALSE(pigeon::ComputeIpv4Broadcast(*usb_ip, 0U).has_value());

    auto udp = pigeon::NativeSocket::CreateUdp(false);
    ASSERT_TRUE(udp.has_value()) << udp.error().ToString();
    EXPECT_TRUE(udp->SetBroadcast(true).has_value());

    const auto ifaces = pigeon::EnumerateNetworkInterfaces();
    EXPECT_FALSE(ifaces.empty());
}

} // namespace

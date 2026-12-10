#include <gtest/gtest.h>

#include "protocol/secure_channel.hpp"

#include <array>
#include <chrono>
#include <future>
#include <string>
#include <thread>
#include <vector>

namespace {

std::pair<pigeon::NativeSocket, pigeon::NativeSocket> MakeLoopbackSocketPair() {
    auto listener = pigeon::NativeSocket::CreateTcp(false);
    EXPECT_TRUE(listener.has_value());
    EXPECT_TRUE(listener->SetReuseAddr(true).has_value());
    EXPECT_TRUE(listener->Bind(pigeon::Endpoint{pigeon::IpAddress::LoopbackV4(), 0}).has_value());
    EXPECT_TRUE(listener->Listen(4).has_value());
    auto ep = listener->LocalEndpoint();
    EXPECT_TRUE(ep.has_value());

    auto client = pigeon::NativeSocket::CreateTcp(false);
    EXPECT_TRUE(client.has_value());
    auto connect_fut = std::async(std::launch::async, [&]() { return client->Connect(*ep); });
    auto accepted = listener->Accept();
    EXPECT_TRUE(accepted.has_value());
    EXPECT_TRUE(accepted->has_value());
    auto conn_res = connect_fut.get();
    EXPECT_TRUE(conn_res.has_value());
    return {std::move(*client), std::move((*accepted)->first)};
}

TEST(SecureChannelLoopbackTest, HandshakeBidirectionalAndTamperRejection) {
    auto [c_sock, s_sock] = MakeLoopbackSocketPair();
    auto init_kp = pigeon::GenerateX25519Keypair();
    auto resp_kp = pigeon::GenerateX25519Keypair();
    ASSERT_TRUE(init_kp.has_value());
    ASSERT_TRUE(resp_kp.has_value());

    auto server_fut = std::async(std::launch::async, [&]() {
        return pigeon::SecureChannel::Handshake(std::move(s_sock), pigeon::NoiseRole::Responder,
                                                *resp_kp);
    });
    auto client_ch = pigeon::SecureChannel::Handshake(
        std::move(c_sock), pigeon::NoiseRole::Initiator, *init_kp);
    auto server_ch = server_fut.get();

    ASSERT_TRUE(client_ch.has_value()) << client_ch.error().ToString();
    ASSERT_TRUE(server_ch.has_value()) << server_ch.error().ToString();

    EXPECT_EQ(client_ch->HandshakeHash(), server_ch->HandshakeHash());
    EXPECT_EQ(client_ch->RemoteStaticKey(), resp_kp->public_key);
    EXPECT_EQ(server_ch->RemoteStaticKey(), init_kp->public_key);

    // Bidirectional encrypted frames
    const std::vector<std::uint8_t> ping = {1, 2, 3, 4, 5};
    const std::vector<std::uint8_t> pong = {9, 8, 7, 6};
    ASSERT_TRUE(client_ch->Send(ping).has_value());
    auto got_ping = server_ch->Receive();
    ASSERT_TRUE(got_ping.has_value());
    EXPECT_EQ(*got_ping, ping);

    ASSERT_TRUE(server_ch->Send(pong).has_value());
    auto got_pong = client_ch->Receive();
    ASSERT_TRUE(got_pong.has_value());
    EXPECT_EQ(*got_pong, pong);

    // Tampered raw wire frame closes the channel with HashMismatch
    std::array<std::byte, 22> garbage{};
    garbage[0] = std::byte{0};
    garbage[1] = std::byte{20};
    garbage[5] = std::byte{0xAA};
    ASSERT_TRUE(client_ch->Socket().Send(garbage).has_value());

    auto bad = server_ch->Receive();
    ASSERT_FALSE(bad.has_value());
    EXPECT_EQ(bad.error().code, pigeon::ErrorCode::HashMismatch);
    EXPECT_FALSE(server_ch->IsOpen());
}

TEST(SecureChannelLoopbackTest, TruncatedHandshakeTimesOut) {
    auto [c_sock, s_sock] = MakeLoopbackSocketPair();
    auto resp_kp = pigeon::GenerateX25519Keypair();
    ASSERT_TRUE(resp_kp.has_value());

    // Client sends 2-byte length claiming 32 bytes, then only 4 bytes and stalls
    const std::array<std::byte, 6> partial{std::byte{0}, std::byte{32}, std::byte{1},
                                           std::byte{2}, std::byte{3},  std::byte{4}};
    ASSERT_TRUE(c_sock.Send(partial).has_value());

    auto res = pigeon::SecureChannel::Handshake(std::move(s_sock), pigeon::NoiseRole::Responder,
                                                *resp_kp, std::chrono::milliseconds(150));
    ASSERT_FALSE(res.has_value());
    EXPECT_EQ(res.error().code, pigeon::ErrorCode::Timeout);
}

} // namespace

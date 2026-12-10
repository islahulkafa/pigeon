#include <gtest/gtest.h>

#include "crypto/noise_xx.hpp"

#include <array>
#include <cstdint>
#include <string_view>

namespace {

pigeon::X25519Keypair MakeDeterministicKeypair(std::uint8_t seed) {
    pigeon::X25519Keypair kp{};
    for (std::size_t i = 0; i < 32U; ++i) {
        kp.private_key[i] = static_cast<std::uint8_t>(seed + i * 7U);
    }
    kp.private_key[0] &= 248U;
    kp.private_key[31] &= 127U;
    kp.private_key[31] |= 64U;
    kp.public_key = pigeon::X25519PublicKey(kp.private_key);
    return kp;
}

TEST(NoiseXxTest, DeterministicHandshakeAndTransport) {
    const auto init_s = MakeDeterministicKeypair(0x11);
    const auto init_e = MakeDeterministicKeypair(0x22);
    const auto resp_s = MakeDeterministicKeypair(0x33);
    const auto resp_e = MakeDeterministicKeypair(0x44);

    pigeon::NoiseHandshake initiator(pigeon::NoiseRole::Initiator, init_s, {}, init_e);
    pigeon::NoiseHandshake responder(pigeon::NoiseRole::Responder, resp_s, {}, resp_e);

    auto m0 = initiator.WriteMessage();
    ASSERT_TRUE(m0.has_value());
    EXPECT_EQ(m0->size(), 32U);
    auto r0 = responder.ReadMessage(*m0);
    ASSERT_TRUE(r0.has_value());
    EXPECT_TRUE(r0->empty());

    auto m1 = responder.WriteMessage();
    ASSERT_TRUE(m1.has_value());
    EXPECT_EQ(m1->size(), 32U + 48U + 16U);
    auto r1 = initiator.ReadMessage(*m1);
    ASSERT_TRUE(r1.has_value());
    EXPECT_TRUE(r1->empty());

    auto m2 = initiator.WriteMessage();
    ASSERT_TRUE(m2.has_value());
    EXPECT_EQ(m2->size(), 48U + 16U);
    auto r2 = responder.ReadMessage(*m2);
    ASSERT_TRUE(r2.has_value());
    EXPECT_TRUE(r2->empty());

    ASSERT_TRUE(initiator.IsComplete());
    ASSERT_TRUE(responder.IsComplete());

    auto init_state = initiator.Finish();
    auto resp_state = responder.Finish();
    ASSERT_TRUE(init_state.has_value());
    ASSERT_TRUE(resp_state.has_value());

    EXPECT_EQ(init_state->handshake_hash, resp_state->handshake_hash);
    EXPECT_EQ(init_state->remote_static_key, resp_s.public_key);
    EXPECT_EQ(resp_state->remote_static_key, init_s.public_key);
    EXPECT_EQ(init_state->send_cipher.key, resp_state->recv_cipher.key);
    EXPECT_EQ(init_state->recv_cipher.key, resp_state->send_cipher.key);

    const std::string_view msg_text = "hello encrypted pigeon";
    const std::span<const std::uint8_t> pt(
        reinterpret_cast<const std::uint8_t*>(msg_text.data()), msg_text.size());
    auto ct = init_state->send_cipher.EncryptWithAd({}, pt);
    ASSERT_TRUE(ct.has_value());
    auto dec = resp_state->recv_cipher.DecryptWithAd({}, *ct);
    ASSERT_TRUE(dec.has_value());
    EXPECT_EQ(*dec, std::vector<std::uint8_t>(pt.begin(), pt.end()));
}

TEST(NoiseXxTest, TamperedHandshakeRejected) {
    const auto init_s = MakeDeterministicKeypair(0x51);
    const auto resp_s = MakeDeterministicKeypair(0x61);

    pigeon::NoiseHandshake initiator(pigeon::NoiseRole::Initiator, init_s);
    pigeon::NoiseHandshake responder(pigeon::NoiseRole::Responder, resp_s);

    auto m0 = initiator.WriteMessage();
    ASSERT_TRUE(m0.has_value());
    ASSERT_TRUE(responder.ReadMessage(*m0).has_value());

    auto m1 = responder.WriteMessage();
    ASSERT_TRUE(m1.has_value());
    (*m1)[40] ^= 0x01U;
    auto r1 = initiator.ReadMessage(*m1);
    ASSERT_FALSE(r1.has_value());
    EXPECT_EQ(r1.error().code, pigeon::ErrorCode::HashMismatch);
}

} // namespace

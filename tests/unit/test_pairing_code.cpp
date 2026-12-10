#include <gtest/gtest.h>

#include "crypto/noise_xx.hpp"
#include "trust/pairing_code.hpp"

namespace {

TEST(PairingCodeTest, IdenticalAcrossHandshakeAndUniquePerSession) {
    auto s1 = pigeon::GenerateX25519Keypair();
    auto s2 = pigeon::GenerateX25519Keypair();
    ASSERT_TRUE(s1.has_value() && s2.has_value());

    auto run_pair = [&]() {
        pigeon::NoiseHandshake init(pigeon::NoiseRole::Initiator, *s1);
        pigeon::NoiseHandshake resp(pigeon::NoiseRole::Responder, *s2);
        auto m0 = init.WriteMessage();
        EXPECT_TRUE(m0.has_value() && resp.ReadMessage(*m0).has_value());
        auto m1 = resp.WriteMessage();
        EXPECT_TRUE(m1.has_value() && init.ReadMessage(*m1).has_value());
        auto m2 = init.WriteMessage();
        EXPECT_TRUE(m2.has_value() && resp.ReadMessage(*m2).has_value());
        auto st1 = init.Finish();
        auto st2 = resp.Finish();
        EXPECT_TRUE(st1.has_value() && st2.has_value());
        const auto c1 = pigeon::FormatPairingCode(st1->handshake_hash);
        const auto c2 = pigeon::FormatPairingCode(st2->handshake_hash);
        EXPECT_EQ(c1.size(), 6U);
        EXPECT_EQ(c1, c2);
        return c1;
    };

    const auto code_a = run_pair();
    const auto code_b = run_pair();
    // Fresh ephemeral keys yield distinct handshake hashes (probability of collision 1e-6)
    EXPECT_NE(code_a, code_b);
}

} // namespace

#include <gtest/gtest.h>

#include "crypto/chacha20_poly1305.hpp"
#include "crypto/hmac_hkdf.hpp"
#include "crypto/noise_xx.hpp"
#include "crypto/random.hpp"
#include "crypto/sha256.hpp"
#include "crypto/x25519.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace {

std::vector<std::uint8_t> FromHex(std::string_view hex) {
    std::vector<std::uint8_t> out;
    out.reserve(hex.size() / 2U);
    auto nibble = [](char c) -> std::uint8_t {
        if (c >= '0' && c <= '9') {
            return static_cast<std::uint8_t>(c - '0');
        }
        if (c >= 'a' && c <= 'f') {
            return static_cast<std::uint8_t>(10 + (c - 'a'));
        }
        if (c >= 'A' && c <= 'F') {
            return static_cast<std::uint8_t>(10 + (c - 'A'));
        }
        return 0;
    };
    for (std::size_t i = 0; i + 1U < hex.size(); i += 2U) {
        out.push_back(static_cast<std::uint8_t>((nibble(hex[i]) << 4U) | nibble(hex[i + 1U])));
    }
    return out;
}

template <std::size_t N> std::array<std::uint8_t, N> ArrayFromHex(std::string_view hex) {
    const auto v = FromHex(hex);
    std::array<std::uint8_t, N> arr{};
    for (std::size_t i = 0; i < N && i < v.size(); ++i) {
        arr[i] = v[i];
    }
    return arr;
}

std::string ToHex(std::span<const std::uint8_t> data) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(data.size() * 2U);
    for (const std::uint8_t b : data) {
        out.push_back(kHex[b >> 4U]);
        out.push_back(kHex[b & 0x0FU]);
    }
    return out;
}

TEST(CryptoSha256Test, NistVectors) {
    // Empty string
    {
        const auto d = pigeon::ComputeSha256(std::span<const std::uint8_t>{});
        EXPECT_EQ(ToHex(d), "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    }
    // "abc"
    {
        const std::array<std::uint8_t, 3> abc{'a', 'b', 'c'};
        const auto d = pigeon::ComputeSha256(abc);
        EXPECT_EQ(ToHex(d), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    }
    // 1,000,000 'a' characters (streaming)
    {
        pigeon::Sha256 hasher;
        std::array<std::uint8_t, 1000> chunk{};
        chunk.fill('a');
        for (int i = 0; i < 1000; ++i) {
            hasher.Update(chunk);
        }
        const auto d = hasher.Finalize();
        EXPECT_EQ(ToHex(d), "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
    }
    // Single-shot vs chunked hardware/scalar parity across block boundaries
    {
        std::vector<std::uint8_t> buf(4096U + 37U);
        for (std::size_t i = 0; i < buf.size(); ++i) {
            buf[i] = static_cast<std::uint8_t>((i * 73U + 19U) & 0xFFU);
        }
        const auto oneshot = pigeon::ComputeSha256(buf);
        pigeon::Sha256 chunked;
        for (std::size_t off = 0; off < buf.size();) {
            const std::size_t step = std::min<std::size_t>(129U, buf.size() - off);
            chunked.Update(std::span<const std::uint8_t>(buf.data() + off, step));
            off += step;
        }
        EXPECT_EQ(chunked.Finalize(), oneshot);
    }
}

TEST(CryptoHmacTest, Rfc4231Cases1To3) {
    // Case 1
    {
        std::vector<std::uint8_t> key(20, 0x0B);
        const std::string_view msg = "Hi There";
        const auto mac = pigeon::HmacSha256(
            key, std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(msg.data()),
                                               msg.size()));
        EXPECT_EQ(ToHex(mac), "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7");
    }
    // Case 2
    {
        const std::string_view key = "Jefe";
        const std::string_view msg = "what do ya want for nothing?";
        const auto mac = pigeon::HmacSha256(
            std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(key.data()),
                                          key.size()),
            std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(msg.data()),
                                          msg.size()));
        EXPECT_EQ(ToHex(mac), "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");
    }
    // Case 3
    {
        std::vector<std::uint8_t> key(20, 0xAA);
        std::vector<std::uint8_t> msg(50, 0xDD);
        const auto mac = pigeon::HmacSha256(key, msg);
        EXPECT_EQ(ToHex(mac), "773ea91e36800e46854db8ebd09181a72959098b3ef8c122d9635514ced565fe");
    }
}

TEST(CryptoHkdfTest, Rfc5869Cases1And3) {
    // Case 1
    {
        const auto ikm = FromHex("0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b");
        const auto salt = FromHex("000102030405060708090a0b0c");
        const auto info = FromHex("f0f1f2f3f4f5f6f7f8f9");
        const auto prk = pigeon::HkdfExtract(salt, ikm);
        EXPECT_EQ(ToHex(prk), "077709362c2e32df0ddc3f0dc47bba6390b6c73bb50f9c3122ec844ad7c2b3e5");
        const auto okm = pigeon::HkdfExpand(prk, info, 42);
        ASSERT_TRUE(okm.has_value());
        EXPECT_EQ(ToHex(*okm),
                  "3cb25f25faacd57a90434f64d0362f2a2d2d0a90cf1a5a4c5db02d56ecc4c5bf34007208d5b88718"
                  "5865");
    }
    // Case 3 (empty salt and info)
    {
        const auto ikm = FromHex("0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b");
        const auto prk = pigeon::HkdfExtract({}, ikm);
        EXPECT_EQ(ToHex(prk), "19ef24a32c717b167f33a91d6f648bdf96596776afdb6377ac434c1c293ccb04");
        const auto okm = pigeon::HkdfExpand(prk, {}, 42);
        ASSERT_TRUE(okm.has_value());
        EXPECT_EQ(ToHex(*okm),
                  "8da4e775a563c18f715f802a063c5a31b8a11f5c5ee1879ec3454e5f3c738d2d9d201395faa4b61a"
                  "96c8");
    }
}

TEST(CryptoAeadTest, Rfc8439Section282AndTamper) {
    const auto key =
        ArrayFromHex<32>("808182838485868788898a8b8c8d8e8f909192939495969798999a9b9c9d9e9f");
    const auto nonce = ArrayFromHex<12>("070000004041424344454647");
    const auto aad = FromHex("50515253c0c1c2c3c4c5c6c7");
    const std::string_view pt_str =
        "Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the "
        "future, sunscreen would be it.";
    const std::span<const std::uint8_t> pt(reinterpret_cast<const std::uint8_t*>(pt_str.data()),
                                           pt_str.size());

    const auto ct = pigeon::AeadEncrypt(key, nonce, aad, pt);
    const auto expected_ct = FromHex(
        "d31a8d34648e60db7b86afbc53ef7ec2a4aded51296e08fea9e2b5a736ee62d6"
        "3dbea45e8ca9671282fafb69da92728b1a71de0a9e060b2905d6a5b67ecd3b36"
        "92ddbd7f2d778b8c9803aee328091b58fab324e4fad675945585808b4831d7bc"
        "3ff4def08e4b7a9de576d26586cec64b6116"
        "1ae10b594f09e26a7e902ecbd0600691");
    EXPECT_EQ(ct, expected_ct);

    const auto dec = pigeon::AeadDecrypt(key, nonce, aad, ct);
    ASSERT_TRUE(dec.has_value());
    EXPECT_EQ(*dec, std::vector<std::uint8_t>(pt.begin(), pt.end()));

    // Tamper ciphertext byte
    {
        auto bad = ct;
        bad[0] ^= 0x01U;
        const auto res = pigeon::AeadDecrypt(key, nonce, aad, bad);
        ASSERT_FALSE(res.has_value());
        EXPECT_EQ(res.error().code, pigeon::ErrorCode::HashMismatch);
    }
    // Tamper tag byte
    {
        auto bad = ct;
        bad.back() ^= 0x80U;
        const auto res = pigeon::AeadDecrypt(key, nonce, aad, bad);
        ASSERT_FALSE(res.has_value());
        EXPECT_EQ(res.error().code, pigeon::ErrorCode::HashMismatch);
    }
    // Tamper AAD byte
    {
        auto bad_aad = aad;
        bad_aad[0] ^= 0x01U;
        const auto res = pigeon::AeadDecrypt(key, nonce, bad_aad, ct);
        ASSERT_FALSE(res.has_value());
        EXPECT_EQ(res.error().code, pigeon::ErrorCode::HashMismatch);
    }
}

TEST(CryptoAeadTest, MultiLengthSimdAndZeroAllocParity) {
    const auto key =
        ArrayFromHex<32>("808182838485868788898a8b8c8d8e8f909192939495969798999a9b9c9d9e9f");
    const auto nonce = ArrayFromHex<12>("070000004041424344454647");
    const auto aad = FromHex("50515253c0c1c2c3c4c5c6c7");

    constexpr std::array<std::size_t, 13> kLengths{
        0U, 1U, 15U, 16U, 63U, 64U, 65U, 255U, 256U, 257U, 511U, 1024U, 61440U};
    for (const std::size_t len : kLengths) {
        std::vector<std::uint8_t> pt(len);
        for (std::size_t i = 0; i < len; ++i) {
            pt[i] = static_cast<std::uint8_t>((i * 47U + 11U) & 0xFFU);
        }
        std::vector<std::uint8_t> ct(len + pigeon::kAeadTagSize);
        pigeon::AeadEncryptInto(key, nonce, aad, pt, ct);

        const auto alloc_ct = pigeon::AeadEncrypt(key, nonce, aad, pt);
        EXPECT_EQ(ct, alloc_ct);

        std::vector<std::uint8_t> dec(len);
        auto dec_len = pigeon::AeadDecryptInto(key, nonce, aad, ct, dec);
        ASSERT_TRUE(dec_len.has_value()) << dec_len.error().ToString();
        EXPECT_EQ(*dec_len, len);
        EXPECT_EQ(dec, pt);
    }
}

TEST(CryptoX25519Test, Rfc7748VectorsAndLadder) {
    // Section 5.2 Test vector 1
    {
        const auto scalar =
            ArrayFromHex<32>("a546e36bf0527c9d3b16154b82465edd62144c0ac1fc5a18506a2244ba449ac4");
        const auto u_in =
            ArrayFromHex<32>("e6db6867583030db3594c1a424b15f7c726624ec26b3353b10a903a6d0ab1c4c");
        const auto expected =
            ArrayFromHex<32>("c3da55379de9c6908e94ea4df28d084f32eccf03491c71f754b4075577a28552");
        EXPECT_EQ(pigeon::X25519(scalar, u_in), expected);
    }
    // Section 5.2 Test vector 2
    {
        const auto scalar =
            ArrayFromHex<32>("4b66e9d4d1b4673c5ad22691957d6af5c11b6421e0ea01d42ca4169e7918ba0d");
        const auto u_in =
            ArrayFromHex<32>("e5210f12786811d3f4b7959d0538ae2c31dbe7106fc03c3efc4cd549c715a493");
        const auto expected =
            ArrayFromHex<32>("95cbde9476e8907d7aade45cb4b873f88b595a68799fa152e6f8f7647aac7957");
        EXPECT_EQ(pigeon::X25519(scalar, u_in), expected);
    }
    // Section 6.1 Diffie-Hellman
    {
        const auto alice_priv =
            ArrayFromHex<32>("77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a");
        const auto alice_pub_expected =
            ArrayFromHex<32>("8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a");
        const auto bob_priv =
            ArrayFromHex<32>("5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb");
        const auto bob_pub_expected =
            ArrayFromHex<32>("de9edb7d7b7dc1b4d35b61c2ece435373f8343c85b78674dadfc7e146f882b4f");
        const auto shared_expected =
            ArrayFromHex<32>("4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742");

        const auto alice_pub = pigeon::X25519PublicKey(alice_priv);
        const auto bob_pub = pigeon::X25519PublicKey(bob_priv);
        EXPECT_EQ(alice_pub, alice_pub_expected);
        EXPECT_EQ(bob_pub, bob_pub_expected);
        EXPECT_EQ(pigeon::X25519(alice_priv, bob_pub), shared_expected);
        EXPECT_EQ(pigeon::X25519(bob_priv, alice_pub), shared_expected);
    }
    // Iterated 1 and 1000 times
    {
        pigeon::X25519Key k{};
        pigeon::X25519Key u{};
        k[0] = 9;
        u[0] = 9;
        const auto after1 = pigeon::X25519(k, u);
        EXPECT_EQ(ToHex(after1),
                  "422c8e7a6227d7bca1350b3e2bb7279f7897b87bb6854b783c60e80311ae3079");
        u = k;
        k = after1;
        for (int i = 1; i < 1000; ++i) {
            const auto next = pigeon::X25519(k, u);
            u = k;
            k = next;
        }
        EXPECT_EQ(ToHex(k), "684cf59ba83309552800ef566f2f4d3c1c3887c49360e3875f2eb94d99532c51");
    }
}

TEST(CryptoRandomTest, FillRandomProducesEntropy) {
    std::array<std::uint8_t, 32> a{};
    std::array<std::uint8_t, 32> b{};
    ASSERT_TRUE(pigeon::FillRandom(a).has_value());
    ASSERT_TRUE(pigeon::FillRandom(b).has_value());
    EXPECT_NE(a, b);
    EXPECT_FALSE(pigeon::IsAllZeroKey(a));
}

TEST(CryptoAeadTest, MultiSizeRoundTripAndSimdBoundaries) {
    const auto key =
        ArrayFromHex<32>("808182838485868788898a8b8c8d8e8f909192939495969798999a9b9c9d9e9f");
    const pigeon::AeadNonce nonce{0x07, 0x00, 0x00, 0x00, 0x40, 0x41,
                                  0x42, 0x43, 0x44, 0x45, 0x46, 0x47};
    const std::array<std::uint8_t, 4> ad{0xAA, 0xBB, 0xCC, 0xDD};
    const std::array<std::size_t, 14> sizes{0U,   1U,   63U,   64U,   65U,    255U,   256U,
                                            257U, 511U, 512U,  513U,  1024U,  4096U,  61440U};
    for (const std::size_t sz : sizes) {
        std::vector<std::uint8_t> pt(sz);
        for (std::size_t i = 0; i < sz; ++i) {
            pt[i] = static_cast<std::uint8_t>((i * 131U + 17U) & 0xFFU);
        }
        const auto ct = pigeon::AeadEncrypt(key, nonce, ad, pt);
        ASSERT_EQ(ct.size(), sz + pigeon::kAeadTagSize);
        const auto dec = pigeon::AeadDecrypt(key, nonce, ad, ct);
        ASSERT_TRUE(dec.has_value()) << "Failed at size " << sz;
        EXPECT_EQ(*dec, pt);
    }

    pigeon::NoiseCipherState tx;
    pigeon::NoiseCipherState rx;
    tx.InitializeKey(key);
    rx.InitializeKey(key);
    std::vector<std::uint8_t> batch;
    const std::vector<std::uint8_t> p1(600, 0x42);
    auto len1 = tx.EncryptWithAdAppend({}, p1, batch, 2U);
    ASSERT_TRUE(len1.has_value());
    ASSERT_EQ(batch.size(), 2U + *len1);
    auto out1 = rx.DecryptWithAd({}, std::span<const std::uint8_t>(batch.data() + 2U, *len1));
    ASSERT_TRUE(out1.has_value());
    EXPECT_EQ(*out1, p1);
}

} // namespace

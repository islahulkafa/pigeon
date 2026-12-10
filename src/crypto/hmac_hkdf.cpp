#include "crypto/hmac_hkdf.hpp"

#include <algorithm>
#include <array>
#include <cstring>

namespace pigeon {

Sha256Digest HmacSha256(std::span<const std::uint8_t> key,
                        std::span<const std::uint8_t> data) noexcept {
    std::array<std::uint8_t, Sha256::kBlockSize> key_block{};
    if (key.size() > Sha256::kBlockSize) {
        const auto hashed = ComputeSha256(key);
        std::memcpy(key_block.data(), hashed.data(), hashed.size());
    } else if (!key.empty()) {
        std::memcpy(key_block.data(), key.data(), key.size());
    }

    std::array<std::uint8_t, Sha256::kBlockSize> ipad{};
    std::array<std::uint8_t, Sha256::kBlockSize> opad{};
    for (std::size_t i = 0; i < Sha256::kBlockSize; ++i) {
        ipad[i] = static_cast<std::uint8_t>(key_block[i] ^ 0x36U);
        opad[i] = static_cast<std::uint8_t>(key_block[i] ^ 0x5CU);
    }

    Sha256 inner;
    inner.Update(ipad);
    inner.Update(data);
    const auto inner_digest = inner.Finalize();

    Sha256 outer;
    outer.Update(opad);
    outer.Update(inner_digest);
    const auto result = outer.Finalize();

    SecureZero(key_block);
    SecureZero(ipad);
    SecureZero(opad);
    return result;
}

Sha256Digest HkdfExtract(std::span<const std::uint8_t> salt,
                         std::span<const std::uint8_t> ikm) noexcept {
    if (salt.empty()) {
        const std::array<std::uint8_t, 32> zeros{};
        return HmacSha256(zeros, ikm);
    }
    return HmacSha256(salt, ikm);
}

Result<std::vector<std::uint8_t>> HkdfExpand(std::span<const std::uint8_t, 32> prk,
                                             std::span<const std::uint8_t> info,
                                             std::size_t length) {
    if (length > 255U * Sha256::kDigestSize) {
        return MakeError(ErrorCode::InvalidArgument, "HKDF expand length exceeds 255 * 32");
    }
    std::vector<std::uint8_t> okm;
    okm.reserve(length);
    Sha256Digest prev{};
    bool has_prev = false;
    std::uint8_t counter = 1;

    while (okm.size() < length) {
        std::vector<std::uint8_t> input;
        input.reserve((has_prev ? prev.size() : 0U) + info.size() + 1U);
        if (has_prev) {
            input.insert(input.end(), prev.begin(), prev.end());
        }
        input.insert(input.end(), info.begin(), info.end());
        input.push_back(counter++);
        prev = HmacSha256(prk, input);
        has_prev = true;

        const std::size_t take = std::min(prev.size(), length - okm.size());
        okm.insert(okm.end(), prev.begin(), prev.begin() + static_cast<std::ptrdiff_t>(take));
    }
    SecureZero(prev);
    return okm;
}

Hkdf2Output NoiseHkdf2(std::span<const std::uint8_t, 32> chaining_key,
                       std::span<const std::uint8_t> input_key_material) noexcept {
    auto temp_key = HmacSha256(chaining_key, input_key_material);
    const std::array<std::uint8_t, 1> c1{0x01U};
    Hkdf2Output out{};
    out.first = HmacSha256(temp_key, c1);

    std::array<std::uint8_t, 33> buf2{};
    std::memcpy(buf2.data(), out.first.data(), 32U);
    buf2[32] = 0x02U;
    out.second = HmacSha256(temp_key, buf2);

    SecureZero(temp_key);
    SecureZero(buf2);
    return out;
}

Hkdf3Output NoiseHkdf3(std::span<const std::uint8_t, 32> chaining_key,
                       std::span<const std::uint8_t> input_key_material) noexcept {
    auto temp_key = HmacSha256(chaining_key, input_key_material);
    const std::array<std::uint8_t, 1> c1{0x01U};
    Hkdf3Output out{};
    out.first = HmacSha256(temp_key, c1);

    std::array<std::uint8_t, 33> buf{};
    std::memcpy(buf.data(), out.first.data(), 32U);
    buf[32] = 0x02U;
    out.second = HmacSha256(temp_key, buf);

    std::memcpy(buf.data(), out.second.data(), 32U);
    buf[32] = 0x03U;
    out.third = HmacSha256(temp_key, buf);

    SecureZero(temp_key);
    SecureZero(buf);
    return out;
}

} // namespace pigeon

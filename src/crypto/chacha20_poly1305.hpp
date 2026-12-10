#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "core/result.hpp"

namespace pigeon {

inline constexpr std::size_t kAeadKeySize = 32U;
inline constexpr std::size_t kAeadNonceSize = 12U;
inline constexpr std::size_t kAeadTagSize = 16U;

using AeadKey = std::array<std::uint8_t, kAeadKeySize>;
using AeadNonce = std::array<std::uint8_t, kAeadNonceSize>;

[[nodiscard]] AeadNonce NoiseNonce(std::uint64_t counter) noexcept;

void AeadEncryptInto(const AeadKey& key, const AeadNonce& nonce,
                     std::span<const std::uint8_t> ad,
                     std::span<const std::uint8_t> plaintext,
                     std::span<std::uint8_t> out_ciphertext_and_tag) noexcept;

[[nodiscard]] Result<std::size_t> AeadDecryptInto(const AeadKey& key, const AeadNonce& nonce,
                                                  std::span<const std::uint8_t> ad,
                                                  std::span<const std::uint8_t> ciphertext,
                                                  std::span<std::uint8_t> out_plaintext);

[[nodiscard]] std::vector<std::uint8_t> AeadEncrypt(const AeadKey& key, const AeadNonce& nonce,
                                                    std::span<const std::uint8_t> ad,
                                                    std::span<const std::uint8_t> plaintext);

[[nodiscard]] Result<std::vector<std::uint8_t>>
AeadDecrypt(const AeadKey& key, const AeadNonce& nonce, std::span<const std::uint8_t> ad,
            std::span<const std::uint8_t> ciphertext);

} // namespace pigeon

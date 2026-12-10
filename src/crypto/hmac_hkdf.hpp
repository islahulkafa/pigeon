#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "core/result.hpp"
#include "crypto/sha256.hpp"

namespace pigeon {

[[nodiscard]] Sha256Digest HmacSha256(std::span<const std::uint8_t> key,
                                      std::span<const std::uint8_t> data) noexcept;

[[nodiscard]] Sha256Digest HkdfExtract(std::span<const std::uint8_t> salt,
                                       std::span<const std::uint8_t> ikm) noexcept;

[[nodiscard]] Result<std::vector<std::uint8_t>> HkdfExpand(std::span<const std::uint8_t, 32> prk,
                                                           std::span<const std::uint8_t> info,
                                                           std::size_t length);

struct Hkdf2Output {
    std::array<std::uint8_t, 32> first{};
    std::array<std::uint8_t, 32> second{};
};

struct Hkdf3Output {
    std::array<std::uint8_t, 32> first{};
    std::array<std::uint8_t, 32> second{};
    std::array<std::uint8_t, 32> third{};
};

[[nodiscard]] Hkdf2Output NoiseHkdf2(std::span<const std::uint8_t, 32> chaining_key,
                                     std::span<const std::uint8_t> input_key_material) noexcept;

[[nodiscard]] Hkdf3Output NoiseHkdf3(std::span<const std::uint8_t, 32> chaining_key,
                                     std::span<const std::uint8_t> input_key_material) noexcept;

} // namespace pigeon

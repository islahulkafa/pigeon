#pragma once

#include <array>
#include <cstdint>
#include <span>

#include "core/result.hpp"

namespace pigeon {

using X25519Key = std::array<std::uint8_t, 32>;

struct X25519Keypair {
    X25519Key private_key{};
    X25519Key public_key{};
};

[[nodiscard]] X25519Key X25519(const X25519Key& scalar, const X25519Key& point) noexcept;
[[nodiscard]] X25519Key X25519PublicKey(const X25519Key& private_key) noexcept;
[[nodiscard]] bool IsAllZeroKey(const X25519Key& key) noexcept;
[[nodiscard]] Result<X25519Keypair> GenerateX25519Keypair();

} // namespace pigeon

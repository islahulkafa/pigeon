#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>

#include "transfer/resume_store.hpp"

namespace pigeon {

inline constexpr std::size_t kCkptBinarySize = 4U + 1U + 8U + 32U + 64U + 1U + 8U + 32U;

[[nodiscard]] std::array<std::uint8_t, kCkptBinarySize>
EncodeCheckpointBinary(const PartialCheckpoint& ckpt) noexcept;

[[nodiscard]] std::optional<PartialCheckpoint>
DecodeCheckpointBinary(std::span<const std::uint8_t> buf) noexcept;

} // namespace pigeon

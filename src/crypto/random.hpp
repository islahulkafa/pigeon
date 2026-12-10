#pragma once

#include <cstdint>
#include <span>

#include "core/result.hpp"

namespace pigeon {

[[nodiscard]] Result<void> FillRandom(std::span<std::uint8_t> out);

} // namespace pigeon

#pragma once

#include <cstdint>
#include <span>
#include <string>

#include "crypto/sha256.hpp"

namespace pigeon {

[[nodiscard]] std::string FormatPairingCode(const Sha256Digest& handshake_hash);

} // namespace pigeon

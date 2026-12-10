#include "trust/pairing_code.hpp"

#include "crypto/hmac_hkdf.hpp"

#include <format>
#include <string_view>

namespace pigeon {

std::string FormatPairingCode(const Sha256Digest& handshake_hash) {
    static constexpr std::string_view kInfo = "pigeon-pair-v1";
    const auto info_span = std::span<const std::uint8_t>(
        reinterpret_cast<const std::uint8_t*>(kInfo.data()), kInfo.size());
    const auto okm = HkdfExpand(handshake_hash, info_span, 4U);
    if (!okm || okm->size() < 4U) {
        return "000000";
    }
    const std::uint32_t raw = (static_cast<std::uint32_t>((*okm)[0]) << 24U) |
                              (static_cast<std::uint32_t>((*okm)[1]) << 16U) |
                              (static_cast<std::uint32_t>((*okm)[2]) << 8U) |
                              static_cast<std::uint32_t>((*okm)[3]);
    return std::format("{:06}", raw % 1000000U);
}

} // namespace pigeon

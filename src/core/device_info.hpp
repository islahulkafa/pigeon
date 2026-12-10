#pragma once

#include <array>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>

namespace pigeon {

using Fingerprint = std::array<std::uint8_t, 32>;
using Key32 = std::array<std::uint8_t, 32>;

enum class DevicePlatform : std::uint8_t {
    Unknown = 0,
    Windows = 1,
    Android = 2,
    Cli = 3
};

[[nodiscard]] inline std::string_view PlatformName(DevicePlatform platform) noexcept {
    switch (platform) {
    case DevicePlatform::Windows:
        return "Windows";
    case DevicePlatform::Android:
        return "Android";
    case DevicePlatform::Cli:
        return "CLI";
    case DevicePlatform::Unknown:
    default:
        return "Unknown";
    }
}

[[nodiscard]] inline std::string FingerprintToHex(const Fingerprint& fp) {
    std::string out;
    out.reserve(fp.size() * 2U);
    for (const std::uint8_t b : fp) {
        std::format_to(std::back_inserter(out), "{:02x}", b);
    }
    return out;
}

[[nodiscard]] inline std::string ShortFingerprint(const Fingerprint& fp) {
    return FingerprintToHex(fp).substr(0, 12);
}

} // namespace pigeon

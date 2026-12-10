#pragma once

#include "core/device_info.hpp"
#include "core/result.hpp"
#include "platform/endpoint.hpp"

#include <optional>
#include <string>
#include <string_view>

namespace pigeon {

struct ConnectUri {
    Endpoint endpoint{};
    std::optional<Fingerprint> fingerprint;
    std::string device_name;

    [[nodiscard]] bool operator==(const ConnectUri&) const = default;
};

[[nodiscard]] std::optional<Fingerprint> ParseFingerprintHex(std::string_view hex) noexcept;

[[nodiscard]] std::string FormatConnectUri(const Endpoint& endpoint, const Fingerprint& fp,
                                           std::string_view device_name);

[[nodiscard]] Result<ConnectUri> ParseConnectUri(std::string_view uri);

} // namespace pigeon

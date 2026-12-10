#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "core/device_info.hpp"
#include "core/result.hpp"

namespace pigeon {

struct TrustedDevice {
    Fingerprint fingerprint{};
    std::string display_name;
    std::int64_t paired_unix_sec{0};

    [[nodiscard]] bool operator==(const TrustedDevice&) const = default;
};

class TrustStore {
public:
    explicit TrustStore(std::filesystem::path file_path) : file_path_(std::move(file_path)) {}

    [[nodiscard]] Result<void> Load();
    [[nodiscard]] Result<void> SaveAtomic() const;

    [[nodiscard]] bool IsTrusted(const Fingerprint& fp) const noexcept;
    [[nodiscard]] std::optional<TrustedDevice> Find(const Fingerprint& fp) const;
    [[nodiscard]] const std::vector<TrustedDevice>& Devices() const noexcept { return devices_; }

    [[nodiscard]] Result<void> AddOrUpdate(const Fingerprint& fp, std::string display_name,
                                           std::int64_t paired_unix_sec);
    [[nodiscard]] Result<bool> Remove(const Fingerprint& fp);

private:
    std::filesystem::path file_path_;
    std::vector<TrustedDevice> devices_;
};

} // namespace pigeon

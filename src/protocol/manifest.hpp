#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

#include "core/result.hpp"

namespace pigeon {

inline constexpr std::size_t kMaxManifestEntries = 100000U;

struct ManifestEntry {
    std::string relative_path;
    std::uint64_t size{0};
    bool is_dir{false};

    [[nodiscard]] bool operator==(const ManifestEntry&) const = default;
};

struct TransferManifest {
    std::string sender_name;
    std::vector<ManifestEntry> entries;

    [[nodiscard]] std::uint64_t TotalBytes() const noexcept {
        std::uint64_t total = 0;
        for (const auto& entry : entries) {
            if (!entry.is_dir) {
                total += entry.size;
            }
        }
        return total;
    }

    [[nodiscard]] std::size_t FileCount() const noexcept {
        std::size_t count = 0;
        for (const auto& entry : entries) {
            if (!entry.is_dir) {
                ++count;
            }
        }
        return count;
    }

    [[nodiscard]] bool operator==(const TransferManifest&) const = default;
};

struct BuiltManifest {
    TransferManifest manifest;
    std::vector<std::filesystem::path> file_paths; // 1:1 with non-dir entries in manifest
};

[[nodiscard]] Result<BuiltManifest>
BuildManifestFromPaths(std::span<const std::filesystem::path> input_paths,
                       std::string sender_name);

} // namespace pigeon

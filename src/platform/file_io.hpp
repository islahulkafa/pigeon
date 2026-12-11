#pragma once

#include <cstddef>
#include <filesystem>
#include <span>
#include <vector>

#include "core/result.hpp"

namespace pigeon {

[[nodiscard]] Result<std::vector<std::byte>> ReadWholeFile(const std::filesystem::path& path,
                                                           std::size_t max_bytes = 64ULL * 1024ULL *
                                                                                   1024ULL);

[[nodiscard]] Result<void> AtomicWriteFile(const std::filesystem::path& path,
                                           std::span<const std::byte> data,
                                           bool restrict_permissions = false);

} // namespace pigeon

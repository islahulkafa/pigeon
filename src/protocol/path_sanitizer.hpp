#pragma once

#include <filesystem>
#include <string_view>

#include "core/result.hpp"

namespace pigeon {

[[nodiscard]] Result<std::filesystem::path> SanitizeRelativePath(std::string_view rel_path);

[[nodiscard]] std::filesystem::path ResolveCollisionPath(const std::filesystem::path& desired_path);

} // namespace pigeon

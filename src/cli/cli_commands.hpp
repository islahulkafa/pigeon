#pragma once

#include <cstddef>
#include <filesystem>
#include <vector>

#include "session/settings.hpp"

namespace pigeon::cli {

[[nodiscard]] int RunBench(std::size_t size_mib);

[[nodiscard]] int RunWebShare(bool receive_mode, bool require_pin, bool online_mode,
                              bool download_tunnel,
                              const std::vector<std::filesystem::path>& paths,
                              const SessionSettings& settings);

} // namespace pigeon::cli

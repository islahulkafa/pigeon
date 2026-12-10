#pragma once

#include <cstddef>
#include <filesystem>
#include <span>
#include <vector>

#include "core/result.hpp"

namespace pigeon {

struct UiState {
    bool has_window_rect{false};
    int window_x{0};
    int window_y{0};
    int window_w{1160};
    int window_h{720};
    bool window_maximized{false};
    float split_bottom_height{210.0F};
    bool inspector_open{true};
    bool sidebar_visible{true};

    [[nodiscard]] bool operator==(const UiState&) const = default;
};

[[nodiscard]] std::vector<std::byte> EncodeUiState(const UiState& state);
[[nodiscard]] Result<UiState> DecodeUiState(std::span<const std::byte> data);
[[nodiscard]] Result<UiState> LoadUiState(const std::filesystem::path& path);
[[nodiscard]] Result<void> SaveUiStateAtomic(const std::filesystem::path& path,
                                             const UiState& state);

} // namespace pigeon

#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <span>

namespace pigeon {

struct VisibleRows {
    std::size_t first{0};
    std::size_t last_exclusive{0};
    float first_row_y{0.0F};
};

[[nodiscard]] inline VisibleRows ComputeVisibleRows(std::size_t total_rows, float row_height,
                                                    float scroll_y,
                                                    float viewport_height) noexcept {
    if (total_rows == 0U || row_height <= 0.0F || viewport_height <= 0.0F) {
        return {};
    }
    const float clamped_scroll = std::max(0.0F, scroll_y);
    const auto first = static_cast<std::size_t>(std::floor(clamped_scroll / row_height));
    if (first >= total_rows) {
        return {};
    }
    const float first_y = static_cast<float>(first) * row_height - clamped_scroll;
    const auto visible_count =
        static_cast<std::size_t>(std::ceil((viewport_height - first_y) / row_height));
    const std::size_t last = std::min(total_rows, first + visible_count);
    return VisibleRows{first, last, first_y};
}

[[nodiscard]] inline std::optional<std::size_t>
HitTestColumnHeader(float local_x, std::span<const float> col_widths) noexcept {
    if (local_x < 0.0F) {
        return std::nullopt;
    }
    float x = 0.0F;
    for (std::size_t i = 0; i < col_widths.size(); ++i) {
        if (local_x >= x && local_x < x + col_widths[i]) {
            return i;
        }
        x += col_widths[i];
    }
    return std::nullopt;
}

[[nodiscard]] inline std::optional<std::size_t>
HitTestColumnDivider(float local_x, std::span<const float> col_widths,
                     float tolerance = 4.0F) noexcept {
    std::optional<std::size_t> last_visible;
    for (std::size_t i = 0; i < col_widths.size(); ++i) {
        if (col_widths[i] > 0.0F) {
            last_visible = i;
        }
    }
    if (!last_visible.has_value()) {
        return std::nullopt;
    }
    float x = 0.0F;
    for (std::size_t i = 0; i < col_widths.size(); ++i) {
        if (col_widths[i] <= 0.0F) {
            continue;
        }
        x += col_widths[i];
        if (i != *last_visible && std::abs(local_x - x) <= tolerance) {
            return i;
        }
    }
    return std::nullopt;
}

[[nodiscard]] inline std::array<float, 6> ComputeProportionWidths(float available_width,
                                                                  std::span<const float, 6> weights,
                                                                  std::span<const float, 6> mins) noexcept {
    std::array<float, 6> out{};
    if (available_width <= 0.0F) {
        return out;
    }
    float total_w = 0.0F;
    for (float w : weights) {
        total_w += w;
    }
    if (total_w <= 0.0F) {
        return out;
    }
    float sum = 0.0F;
    for (std::size_t i = 0; i < 6U; ++i) {
        out[i] = std::max(mins[i], (available_width * weights[i]) / total_w);
        sum += out[i];
    }
    if (sum > available_width && sum > 0.0F) {
        const float scale = available_width / sum;
        for (float& w : out) {
            w *= scale;
        }
    }
    return out;
}

} // namespace pigeon

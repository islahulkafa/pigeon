#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace pigeon {

struct ColorRgba {
    std::uint8_t r{0};
    std::uint8_t g{0};
    std::uint8_t b{0};
    std::uint8_t a{255};

    [[nodiscard]] constexpr std::uint32_t ToArgb() const noexcept {
        return (static_cast<std::uint32_t>(a) << 24U) | (static_cast<std::uint32_t>(r) << 16U) |
               (static_cast<std::uint32_t>(g) << 8U) | static_cast<std::uint32_t>(b);
    }
};

struct ThemePalette {
    ColorRgba bg_sidebar;
    ColorRgba bg_canvas;
    ColorRgba bg_surface;
    ColorRgba bg_elevated;
    ColorRgba bg_selected;
    ColorRgba border_subtle;
    ColorRgba border_strong;
    ColorRgba text_primary;
    ColorRgba text_secondary;
    ColorRgba text_muted;
    ColorRgba accent_primary;
    ColorRgba text_on_accent;
    ColorRgba status_active;
    ColorRgba status_done;
    ColorRgba status_warning;
    ColorRgba status_idle;
    ColorRgba status_error;
    ColorRgba icon_blue;
    ColorRgba icon_green;
    ColorRgba icon_orange;
    ColorRgba icon_red;
    ColorRgba icon_teal;

    [[nodiscard]] static ThemePalette Dark() noexcept;
    [[nodiscard]] static ThemePalette Light() noexcept;
};

[[nodiscard]] double ContrastRatio(ColorRgba fg, ColorRgba bg) noexcept;

[[nodiscard]] inline ColorRgba LerpColor(ColorRgba a, ColorRgba b, float t) noexcept {
    const float u = std::clamp(t, 0.0F, 1.0F);
    auto lerp_u8 = [u](std::uint8_t x, std::uint8_t y) noexcept -> std::uint8_t {
        const float v =
            static_cast<float>(x) + (static_cast<float>(y) - static_cast<float>(x)) * u;
        return static_cast<std::uint8_t>(std::clamp(std::lround(v), 0L, 255L));
    };
    return ColorRgba{lerp_u8(a.r, b.r), lerp_u8(a.g, b.g), lerp_u8(a.b, b.b), lerp_u8(a.a, b.a)};
}

} // namespace pigeon

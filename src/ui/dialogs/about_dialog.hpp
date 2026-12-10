#pragma once

#include "ui/layout/theme.hpp"
#include "ui/layout/widget_state.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkRect.h"

#include <functional>
#include <string>

namespace pigeon {

class AboutDialog {
public:
    void Open(std::string fingerprint_hex, std::function<void(std::string_view)> on_copy);
    void Render(SkCanvas* canvas, float w, float h, const SkFont& font_body,
                const SkFont& font_small, const SkFont& font_header, const ThemePalette& palette);
    void OnMouseMove(float x, float y);
    void OnMouseButton(bool down, float x, float y);
    bool OnKey(std::uint32_t vk, bool down);

    [[nodiscard]] bool ShouldClose() const noexcept { return close_requested_; }

private:
    std::string fingerprint_hex_;
    std::function<void(std::string_view)> on_copy_;
    SkRect copy_rect_{};
    SkRect close_rect_{};
    float mouse_x_{0.0F};
    float mouse_y_{0.0F};
    bool copied_{false};
    bool close_requested_{false};
};

} // namespace pigeon

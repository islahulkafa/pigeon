#pragma once

#include "ui/layout/theme.hpp"
#include "ui/layout/widget_state.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkRect.h"

#include <functional>
#include <string>

namespace pigeon {

class SendTextDialog {
public:
    void Open(std::string peer_name, std::string initial_text,
              std::function<std::string()> on_get_clipboard,
              std::function<void(std::string text)> on_send);
    void Render(SkCanvas* canvas, float w, float h, const SkFont& font_body,
                const SkFont& font_small, const SkFont& font_header, const ThemePalette& palette,
                bool show_cursor);
    void OnMouseMove(float x, float y);
    void OnMouseButton(bool down, float x, float y);
    void OnKey(std::uint32_t vk, bool down, bool ctrl, bool shift);
    void OnChar(std::uint32_t codepoint);

    [[nodiscard]] bool ShouldClose() const noexcept { return close_requested_; }

private:
    void TrySubmit();

    std::string peer_name_;
    TextInputState text_input_;
    SkRect text_rect_{};
    SkRect paste_rect_{};
    SkRect send_rect_{};
    SkRect cancel_rect_{};
    std::string error_text_;
    std::function<std::string()> on_get_clipboard_;
    std::function<void(std::string)> on_send_;
    float mouse_x_{0.0F};
    float mouse_y_{0.0F};
    bool close_requested_{false};
};

} // namespace pigeon

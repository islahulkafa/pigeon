#pragma once

#include "core/device_info.hpp"
#include "ui/layout/theme.hpp"
#include "ui/layout/widget_state.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkRect.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>

namespace pigeon {

class AddDeviceDialog {
public:
    using SubmitCallback =
        std::function<std::string(std::string_view ip, std::uint16_t port, std::string name,
                                  std::optional<Fingerprint> expected_fp)>;

    void Open(SubmitCallback on_submit);
    void Render(SkCanvas* canvas, float w, float h, const SkFont& font_body,
                const SkFont& font_small, const ThemePalette& palette, bool show_cursor);
    void OnMouseMove(float x, float y);
    void OnMouseButton(bool down, float x, float y);
    void OnKey(std::uint32_t vk, bool down, bool ctrl, bool shift);
    void OnChar(std::uint32_t codepoint);
    void InsertText(std::string_view utf8);

    [[nodiscard]] bool ShouldClose() const noexcept { return close_requested_; }

private:
    void TrySubmit();
    [[nodiscard]] TextInputState* FocusedInput() noexcept;

    TextInputState ip_input_;
    TextInputState port_input_;
    TextInputState name_input_;
    SkRect ip_rect_{};
    SkRect port_rect_{};
    SkRect name_rect_{};
    SkRect add_rect_{};
    SkRect cancel_rect_{};
    std::string error_text_;
    SubmitCallback on_submit_;
    float mouse_x_{0.0F};
    float mouse_y_{0.0F};
    bool close_requested_{false};
};

} // namespace pigeon

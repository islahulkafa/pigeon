#pragma once

#include "session/snapshot.hpp"
#include "ui/layout/theme.hpp"
#include "ui/layout/widget_state.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkRect.h"

#include <functional>
#include <string>

namespace pigeon {

class IncomingRequestDialog {
public:
    void Open(PendingRequestSnapshot req,
              std::function<void(std::uint64_t, bool, bool)> on_decision);
    void Render(SkCanvas* canvas, float w, float h, const SkFont& font_body,
                const SkFont& font_small, const SkFont& font_header, const ThemePalette& palette);
    void OnMouseMove(float x, float y);
    void OnMouseButton(bool down, float x, float y);
    bool OnKey(std::uint32_t vk, bool down);

    [[nodiscard]] bool ShouldClose() const noexcept { return close_requested_; }
    [[nodiscard]] std::uint64_t RequestId() const noexcept { return req_.request_id; }

private:
    PendingRequestSnapshot req_{};
    std::function<void(std::uint64_t, bool, bool)> on_decision_;
    SkRect accept_rect_{};
    SkRect open_url_rect_{};
    SkRect decline_rect_{};
    float mouse_x_{0.0F};
    float mouse_y_{0.0F};
    bool close_requested_{false};
};

} // namespace pigeon

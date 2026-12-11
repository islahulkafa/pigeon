#pragma once

#include <algorithm>

namespace pigeon {

struct UiRect {
    float x{0.0F};
    float y{0.0F};
    float w{0.0F};
    float h{0.0F};

    [[nodiscard]] constexpr bool Contains(float px, float py) const noexcept {
        return px >= x && px <= (x + w) && py >= y && py <= (y + h);
    }
};

struct WindowLayout {
    UiRect menubar{};
    UiRect toolbar{};
    UiRect sidebar{};
    UiRect table{};
    UiRect split{};
    UiRect inspector{};
    UiRect inspector_tab_strip{};
    UiRect statusbar{};
};

[[nodiscard]] constexpr WindowLayout ComputeWindowLayout(float width, float height,
                                                         bool sidebar_visible,
                                                         bool inspector_open,
                                                         float split_bottom_height) noexcept {
    constexpr float kMenuH = 24.0F;
    constexpr float kToolH = 36.0F;
    constexpr float kStatusH = 24.0F;
    constexpr float kSidebarW = 188.0F;
    constexpr float kSplitH = 4.0F;
    constexpr float kTabStripH = 24.0F;

    const float safe_w = std::max(0.0F, width);
    const float safe_h = std::max(0.0F, height);
    const float middle_y = kMenuH + kToolH;
    const float middle_h = std::max(0.0F, safe_h - middle_y - kStatusH);
    const float sb_w = sidebar_visible ? std::min(kSidebarW, safe_w) : 0.0F;
    const float content_x = sb_w;
    const float content_w = std::max(0.0F, safe_w - sb_w);

    const float strip_h = std::min(kTabStripH, middle_h);
    const float split_h = inspector_open ? std::min(kSplitH, middle_h - strip_h) : 0.0F;
    const float insp_h =
        inspector_open ? std::clamp(split_bottom_height, 0.0F, std::max(0.0F, middle_h - strip_h - split_h))
                       : 0.0F;
    const float table_h = std::max(0.0F, middle_h - strip_h - split_h - insp_h);

    WindowLayout out;
    out.menubar = UiRect{0.0F, 0.0F, safe_w, kMenuH};
    out.toolbar = UiRect{0.0F, kMenuH, safe_w, kToolH};
    out.sidebar = sidebar_visible ? UiRect{0.0F, middle_y, sb_w, middle_h} : UiRect{};
    out.table = UiRect{content_x, middle_y, content_w, table_h};
    out.split = UiRect{content_x, middle_y + table_h, content_w, split_h};
    out.inspector = UiRect{content_x, middle_y + table_h + split_h, content_w, insp_h};
    out.inspector_tab_strip =
        UiRect{content_x, middle_y + table_h + split_h + insp_h, content_w, strip_h};
    out.statusbar = UiRect{0.0F, std::max(0.0F, safe_h - kStatusH), safe_w, kStatusH};
    return out;
}

} // namespace pigeon

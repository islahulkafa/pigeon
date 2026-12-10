#pragma once

#include "ui/layout/animation.hpp"
#include "ui/layout/theme.hpp"
#include "ui/layout/widget_state.hpp"
#include "ui/widgets/icons.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"
#include "include/core/SkFont.h"
#include "include/core/SkRect.h"

#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace pigeon {

enum class TextAlign { Left, Center, Right };

struct ContextMenuItem {
    std::string label;
    int action{0};
    bool is_separator{false};
    bool checkable{false};
    bool checked{false};
    bool destructive{false};
    std::optional<IconId> icon;
    SkRect rect{};
    AnimatedFloat check_anim{};

    [[nodiscard]] static ContextMenuItem Separator() {
        ContextMenuItem item;
        item.is_separator = true;
        return item;
    }

    [[nodiscard]] static ContextMenuItem Action(std::string text, int cmd,
                                                std::optional<IconId> ic = std::nullopt,
                                                bool is_destructive = false) {
        ContextMenuItem item;
        item.label = std::move(text);
        item.action = cmd;
        item.icon = ic;
        item.destructive = is_destructive;
        return item;
    }

    [[nodiscard]] static ContextMenuItem Check(std::string text, int cmd, bool is_checked) {
        ContextMenuItem item;
        item.label = std::move(text);
        item.action = cmd;
        item.checkable = true;
        item.checked = is_checked;
        item.check_anim.Snap(is_checked ? 1.0F : 0.0F);
        return item;
    }
};

[[nodiscard]] inline SkColor ToSkColor(ColorRgba c, std::uint8_t override_alpha = 255) noexcept {
    const std::uint8_t a =
        override_alpha == 255 ? c.a : static_cast<std::uint8_t>((c.a * override_alpha) / 255);
    return SkColorSetARGB(a, c.r, c.g, c.b);
}

[[nodiscard]] inline SkRect ToSkRect(UiRect r) noexcept {
    return SkRect::MakeXYWH(r.x, r.y, r.w, r.h);
}

[[nodiscard]] std::string EllipsizeText(std::string_view text, const SkFont& font, float max_width);

void DrawTextBox(SkCanvas* canvas, std::string_view text, const SkFont& font, ColorRgba color,
                 SkRect rect, TextAlign align = TextAlign::Left, bool ellipsize = true);

void DrawToolbarButton(SkCanvas* canvas, SkRect rect, std::string_view label, const SkFont& font,
                       const ThemePalette& palette, bool hovered, bool active, bool enabled,
                       bool primary = false, bool destructive = false);

void DrawIconButton(SkCanvas* canvas, SkRect rect, IconId icon, const ThemePalette& palette,
                    bool hovered, bool active, bool enabled, bool primary = false,
                    float hover_t = -1.0F, std::optional<ColorRgba> icon_color = std::nullopt);

void DrawGroupBox(SkCanvas* canvas, SkRect rect, std::string_view title, const SkFont& font,
                  const ThemePalette& palette);

void DrawClassicTabButton(SkCanvas* canvas, SkRect rect, std::string_view label, IconId icon,
                          ColorRgba icon_color, const SkFont& font, const ThemePalette& palette,
                          bool active, bool hovered, bool bottom_attached = false);

void DrawTooltip(SkCanvas* canvas, SkRect anchor_rect, float window_w, float window_h,
                 std::string_view text, const SkFont& font, const ThemePalette& palette,
                 float opacity = 1.0F);

void DrawDropdownTrigger(SkCanvas* canvas, SkRect rect, std::string_view selected_label,
                         const SkFont& font, const ThemePalette& palette, bool hovered, bool open,
                         bool enabled = true);

void DrawDropdownPopup(SkCanvas* canvas, const DropdownState& state, float mouse_x, float mouse_y,
                       const SkFont& font, const ThemePalette& palette);

void DrawTextInput(SkCanvas* canvas, SkRect rect, const TextInputState& input, const SkFont& font,
                   const ThemePalette& palette, bool show_cursor, bool leading_search_icon = false,
                   bool enabled = true);

void DrawClassicDialogFooter(SkCanvas* canvas, float win_w, float win_h,
                             const ThemePalette& palette, std::string_view error_text = {},
                             const SkFont* error_font = nullptr, float error_max_x = 0.0F);

void DrawCheckbox(SkCanvas* canvas, SkRect rect, bool checked, std::string_view label,
                  const SkFont& font, const ThemePalette& palette, float check_t = -1.0F,
                  bool indeterminate = false);

void DrawProgressBar(SkCanvas* canvas, SkRect rect, double progress, ColorRgba fill_color,
                     const SkFont& font, const ThemePalette& palette, bool show_label = true);

void DrawSplitHandle(SkCanvas* canvas, SkRect rect, bool hovered_or_dragging,
                     const ThemePalette& palette);

void LayoutContextMenu(std::vector<ContextMenuItem>& items, SkRect& out_menu_rect, float anchor_x,
                       float anchor_y, float viewport_w, float viewport_h, const SkFont& font,
                       float min_width = 200.0F);

void DrawContextMenu(SkCanvas* canvas, SkRect menu_rect, std::span<const ContextMenuItem> items,
                     float mouse_x, float mouse_y, const SkFont& font, const ThemePalette& palette,
                     float reveal_t = 1.0F);

void DrawPigeonLogo(SkCanvas* canvas, SkRect rect);

} // namespace pigeon

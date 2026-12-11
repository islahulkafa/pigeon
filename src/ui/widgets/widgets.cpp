#include "ui/widgets/widgets.hpp"

#include "include/core/SkFontMetrics.h"
#include "include/core/SkPath.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkRRect.h"

#include <algorithm>
#include <format>

namespace pigeon {

namespace {

[[nodiscard]] float BaselineY(const SkFont& font, SkRect rect) noexcept {
    struct CachedMetrics {
        SkTypeface* typeface{nullptr};
        SkScalar size{0.0F};
        float ascent{0.0F};
        float descent{0.0F};
    };
    static thread_local std::array<CachedMetrics, 4> cache{};
    static thread_local std::size_t next_slot{0};
    SkTypeface* tf = font.getTypeface();
    const SkScalar sz = font.getSize();
    for (const auto& c : cache) {
        if (c.typeface == tf && c.size == sz) {
            const float text_h = c.descent - c.ascent;
            return rect.y() + (rect.height() - text_h) * 0.5F - c.ascent;
        }
    }
    SkFontMetrics metrics{};
    font.getMetrics(&metrics);
    cache[next_slot] = CachedMetrics{tf, sz, metrics.fAscent, metrics.fDescent};
    next_slot = (next_slot + 1U) % cache.size();
    const float text_h = metrics.fDescent - metrics.fAscent;
    return rect.y() + (rect.height() - text_h) * 0.5F - metrics.fAscent;
}

} // namespace

std::string EllipsizeText(std::string_view text, const SkFont& font, float max_width) {
    if (text.empty() || max_width <= 4.0F) {
        return {};
    }
    const float full_w = font.measureText(text.data(), text.size(), SkTextEncoding::kUTF8);
    if (full_w <= max_width) {
        return std::string(text);
    }
    static constexpr std::string_view kEllipsis = "...";
    const float ell_w = font.measureText(kEllipsis.data(), kEllipsis.size(), SkTextEncoding::kUTF8);
    if (ell_w >= max_width) {
        return {};
    }
    std::size_t lo = 0;
    std::size_t hi = text.size();
    while (lo < hi) {
        const std::size_t mid = lo + (hi - lo + 1U) / 2U;
        std::size_t safe_mid = mid;
        while (safe_mid > 0 && (static_cast<unsigned char>(text[safe_mid]) & 0xC0U) == 0x80U) {
            --safe_mid;
        }
        const float w = font.measureText(text.data(), safe_mid, SkTextEncoding::kUTF8) + ell_w;
        if (w <= max_width) {
            lo = std::max(lo + 1U, safe_mid);
        } else {
            hi = safe_mid > 0 ? safe_mid - 1U : 0;
        }
    }
    while (lo > 0 && (static_cast<unsigned char>(text[lo]) & 0xC0U) == 0x80U) {
        --lo;
    }
    std::string out(text.substr(0, lo));
    out.append(kEllipsis);
    return out;
}

void DrawTextBox(SkCanvas* canvas, std::string_view text, const SkFont& font, ColorRgba color,
                 SkRect rect, TextAlign align, bool ellipsize) {
    if (canvas == nullptr || text.empty() || rect.width() <= 1.0F) {
        return;
    }
    std::string ellipsized;
    std::string_view shown = text;
    if (ellipsize) {
        ellipsized = EllipsizeText(text, font, rect.width());
        shown = ellipsized;
    }
    if (shown.empty()) {
        return;
    }
    float x = rect.x();
    if (align != TextAlign::Left) {
        const float w = font.measureText(shown.data(), shown.size(), SkTextEncoding::kUTF8);
        if (align == TextAlign::Center) {
            x = rect.x() + std::max(0.0F, (rect.width() - w) * 0.5F);
        } else {
            x = rect.right() - w;
        }
    }
    SkPaint paint;
    paint.setAntiAlias(true);
    paint.setColor(ToSkColor(color));
    canvas->drawSimpleText(shown.data(), shown.size(), SkTextEncoding::kUTF8, x,
                           BaselineY(font, rect), font, paint);
}

void DrawToolbarButton(SkCanvas* canvas, SkRect rect, std::string_view label, const SkFont& font,
                       const ThemePalette& palette, bool hovered, bool active, bool enabled,
                       bool primary, bool destructive) {
    if (canvas == nullptr) {
        return;
    }
    ColorRgba bg = palette.bg_elevated;
    ColorRgba fg = palette.text_primary;
    ColorRgba border = palette.border_strong;

    if (destructive) {
        bg = palette.status_error;
        fg = palette.text_on_accent;
        border = palette.status_error;
    } else if (primary) {
        bg = palette.accent_primary;
        fg = palette.text_on_accent;
        border = palette.accent_primary;
    } else if (active) {
        bg = palette.bg_selected;
        fg = palette.text_on_accent;
        border = palette.accent_primary;
    }
    if (hovered && enabled) {
        if (destructive) {
            bg = LerpColor(palette.status_error, palette.text_on_accent, 0.12F);
            border = bg;
        } else if (primary) {
            bg = LerpColor(palette.accent_primary, palette.text_on_accent, 0.10F);
            border = bg;
        } else {
            bg = LerpColor(palette.bg_elevated, palette.text_primary, 0.06F);
            border = palette.accent_primary;
        }
    }
    if (!enabled) {
        fg = palette.text_muted;
        bg = palette.bg_surface;
        border = palette.border_subtle;
    }

    const SkRRect rrect = SkRRect::MakeRectXY(rect, 2.0F, 2.0F);
    SkPaint fill;
    fill.setAntiAlias(true);
    fill.setColor(ToSkColor(bg));
    canvas->drawRRect(rrect, fill);

    SkRect border_rect = rect;
    border_rect.inset(0.5F, 0.5F);
    SkPaint stroke;
    stroke.setAntiAlias(true);
    stroke.setStyle(SkPaint::kStroke_Style);
    stroke.setStrokeWidth(1.0F);
    stroke.setColor(ToSkColor(border));
    canvas->drawRRect(SkRRect::MakeRectXY(border_rect, 2.0F, 2.0F), stroke);

    SkRect text_rect = rect;
    text_rect.inset(10.0F, 0.0F);
    DrawTextBox(canvas, label, font, fg, text_rect, TextAlign::Center, true);
}

void DrawIconButton(SkCanvas* canvas, SkRect rect, IconId icon, const ThemePalette& palette,
                    bool hovered, bool active, bool enabled, bool primary, float hover_t,
                    std::optional<ColorRgba> icon_color) {
    if (canvas == nullptr) {
        return;
    }
    const float ht = hover_t >= 0.0F ? std::clamp(hover_t, 0.0F, 1.0F) : (hovered ? 1.0F : 0.0F);
    const SkRRect rrect = SkRRect::MakeRectXY(rect, 2.0F, 2.0F);

    if (primary) {
        SkPaint fill;
        fill.setAntiAlias(true);
        ColorRgba bg = palette.accent_primary;
        if (!enabled) {
            bg.a = 120;
        } else if (ht > 0.01F) {
            bg = LerpColor(palette.accent_primary, palette.text_on_accent, 0.10F * ht);
        }
        fill.setColor(ToSkColor(bg));
        canvas->drawRRect(rrect, fill);
    } else if (active || (enabled && ht > 0.01F)) {
        const float alpha = active ? 1.0F : ht;
        SkPaint fill;
        fill.setAntiAlias(true);
        fill.setColor(ToSkColor(palette.bg_elevated, static_cast<std::uint8_t>(255.0F * alpha)));
        canvas->drawRRect(rrect, fill);

        SkRect br = rect;
        br.inset(0.5F, 0.5F);
        SkPaint border;
        border.setAntiAlias(true);
        border.setStyle(SkPaint::kStroke_Style);
        border.setStrokeWidth(1.0F);
        border.setColor(ToSkColor(palette.border_strong, static_cast<std::uint8_t>(220.0F * alpha)));
        canvas->drawRRect(SkRRect::MakeRectXY(br, 2.0F, 2.0F), border);
    }

    ColorRgba fg = primary ? palette.text_on_accent
                           : (icon_color.has_value()
                                  ? *icon_color
                                  : (active ? palette.accent_primary : palette.text_primary));
    if (!enabled) {
        fg = palette.text_muted;
        fg.a = 115;
    }

    const float icon_sz = std::clamp(std::min(rect.width(), rect.height()) * 0.68F, 18.0F, 26.0F);
    const SkRect icon_box = SkRect::MakeXYWH(rect.centerX() - icon_sz * 0.5F,
                                             rect.centerY() - icon_sz * 0.5F, icon_sz, icon_sz);
    DrawIcon(canvas, icon, icon_box, fg, 1.75F);
}

void DrawGroupBox(SkCanvas* canvas, SkRect rect, std::string_view title, const SkFont& font,
                  const ThemePalette& palette) {
    if (canvas == nullptr || rect.width() < 24.0F || rect.height() < 20.0F) {
        return;
    }
    SkRect box = rect;
    box.fTop += 7.0F;
    box.inset(0.5F, 0.5F);
    SkPaint stroke;
    stroke.setAntiAlias(true);
    stroke.setStyle(SkPaint::kStroke_Style);
    stroke.setStrokeWidth(1.0F);
    stroke.setColor(ToSkColor(palette.border_subtle));
    canvas->drawRRect(SkRRect::MakeRectXY(box, 2.0F, 2.0F), stroke);

    if (!title.empty()) {
        const float tw = font.measureText(title.data(), title.size(), SkTextEncoding::kUTF8);
        const SkRect mask = SkRect::MakeXYWH(rect.left() + 8.0F, rect.top(),
                                             std::min(rect.width() - 16.0F, tw + 8.0F), 14.0F);
        SkPaint bg;
        bg.setColor(ToSkColor(palette.bg_surface));
        canvas->drawRect(mask, bg);
        DrawTextBox(canvas, title, font, palette.text_primary,
                    SkRect::MakeXYWH(mask.left() + 4.0F, mask.top(), mask.width() - 4.0F, 14.0F),
                    TextAlign::Left, true);
    }
}

void DrawClassicTabButton(SkCanvas* canvas, SkRect rect, std::string_view label, IconId icon,
                          ColorRgba icon_color, const SkFont& font, const ThemePalette& palette,
                          bool active, bool hovered, bool bottom_attached) {
    if (canvas == nullptr || rect.width() <= 4.0F) {
        return;
    }
    const ColorRgba bg =
        active ? palette.bg_surface : (hovered ? palette.bg_elevated : palette.bg_canvas);
    SkPaint fill;
    fill.setColor(ToSkColor(bg));
    canvas->drawRect(rect, fill);

    SkPaint border;
    border.setColor(ToSkColor(palette.border_strong));
    border.setStrokeWidth(1.0F);
    canvas->drawLine(rect.left(), rect.top(), rect.left(), rect.bottom(), border);
    canvas->drawLine(rect.right(), rect.top(), rect.right(), rect.bottom(), border);
    if (bottom_attached) {
        canvas->drawLine(rect.left(), rect.bottom(), rect.right(), rect.bottom(), border);
        if (!active) {
            canvas->drawLine(rect.left(), rect.top(), rect.right(), rect.top(), border);
        }
    } else {
        canvas->drawLine(rect.left(), rect.top(), rect.right(), rect.top(), border);
        if (!active) {
            canvas->drawLine(rect.left(), rect.bottom(), rect.right(), rect.bottom(), border);
        }
    }

    const float icon_sz = 17.0F;
    const float gap = 6.0F;
    const float text_w = font.measureText(label.data(), label.size(), SkTextEncoding::kUTF8);
    const float content_w = icon_sz + gap + text_w;
    const float ix = std::max(rect.left() + 6.0F, rect.centerX() - content_w * 0.5F);
    const float iy = rect.centerY() - icon_sz * 0.5F;
    DrawIcon(canvas, icon, SkRect::MakeXYWH(ix, iy, icon_sz, icon_sz), icon_color, 1.6F);
    DrawTextBox(canvas, label, font, active ? palette.text_primary : palette.text_secondary,
                SkRect::MakeLTRB(ix + icon_sz + gap, rect.top(), rect.right() - 6.0F, rect.bottom()),
                TextAlign::Left, true);
}

void DrawTooltip(SkCanvas* canvas, SkRect anchor_rect, float window_w, float window_h,
                 std::string_view text, const SkFont& font, const ThemePalette& palette,
                 float opacity) {
    const float alpha = std::clamp(opacity, 0.0F, 1.0F);
    if (canvas == nullptr || text.empty() || alpha <= 0.01F) {
        return;
    }
    const float text_w = font.measureText(text.data(), text.size(), SkTextEncoding::kUTF8);
    const float tip_w = std::min(std::max(40.0F, window_w - 16.0F), text_w + 18.0F);
    const float tip_h = 24.0F;
    const float x = std::clamp(anchor_rect.centerX() - tip_w * 0.5F, 8.0F,
                               std::max(8.0F, window_w - tip_w - 8.0F));
    float y = anchor_rect.bottom() + 6.0F;
    if (y + tip_h > window_h - 8.0F) {
        y = std::max(8.0F, anchor_rect.top() - tip_h - 6.0F);
    }
    const SkRect box = SkRect::MakeXYWH(x, y, tip_w, tip_h);
    SkPaint fill;
    fill.setColor(ToSkColor(palette.bg_elevated, static_cast<std::uint8_t>(255.0F * alpha)));
    canvas->drawRRect(SkRRect::MakeRectXY(box, 3.0F, 3.0F), fill);
    SkPaint border;
    border.setStyle(SkPaint::kStroke_Style);
    border.setColor(ToSkColor(palette.border_strong, static_cast<std::uint8_t>(255.0F * alpha)));
    canvas->drawRRect(SkRRect::MakeRectXY(box, 3.0F, 3.0F), border);
    DrawTextBox(canvas, text, font, palette.text_primary,
                SkRect::MakeXYWH(x + 8.0F, y, tip_w - 16.0F, tip_h), TextAlign::Left, true);
}

void DrawDropdownTrigger(SkCanvas* canvas, SkRect rect, std::string_view selected_label,
                         const SkFont& font, const ThemePalette& palette, bool hovered, bool open,
                         bool enabled) {
    if (canvas == nullptr || rect.width() <= 8.0F) {
        return;
    }
    const SkRRect rrect = SkRRect::MakeRectXY(rect, 2.0F, 2.0F);
    SkPaint fill;
    fill.setColor(ToSkColor(!enabled
                                ? palette.bg_surface
                                : ((hovered || open) ? palette.bg_elevated : palette.bg_canvas)));
    canvas->drawRRect(rrect, fill);

    SkRect br = rect;
    br.inset(0.5F, 0.5F);
    SkPaint border;
    border.setStyle(SkPaint::kStroke_Style);
    border.setStrokeWidth(1.0F);
    border.setColor(
        ToSkColor(open ? palette.accent_primary
                       : (hovered && enabled ? palette.border_strong : palette.border_subtle)));
    canvas->drawRRect(SkRRect::MakeRectXY(br, 2.0F, 2.0F), border);

    const ColorRgba fg = enabled ? palette.text_primary : palette.text_muted;
    const SkRect text_r =
        SkRect::MakeLTRB(rect.left() + 8.0F, rect.top(), rect.right() - 22.0F, rect.bottom());
    DrawTextBox(canvas, selected_label, font, fg, text_r, TextAlign::Left, true);

    const SkRect chev_r =
        SkRect::MakeXYWH(rect.right() - 18.0F, rect.centerY() - 6.0F, 12.0F, 12.0F);
    DrawIcon(canvas, open ? IconId::ChevronUp : IconId::ChevronDown, chev_r, palette.text_secondary,
             1.6F);
}

void DrawDropdownPopup(SkCanvas* canvas, const DropdownState& state, float mouse_x, float mouse_y,
                       const SkFont& font, const ThemePalette& palette) {
    if (canvas == nullptr || !state.open || state.options.empty()) {
        return;
    }
    const SkRect popup = ToSkRect(state.popup_rect);
    const SkRRect frame = SkRRect::MakeRectXY(popup, 2.0F, 2.0F);

    SkRect shadow_r = popup;
    shadow_r.offset(0.0F, 2.0F);
    SkPaint shadow;
    shadow.setColor(ToSkColor({0, 0, 0, 64}));
    canvas->drawRRect(SkRRect::MakeRectXY(shadow_r, 2.0F, 2.0F), shadow);

    SkPaint bg;
    bg.setColor(ToSkColor(palette.bg_elevated));
    canvas->drawRRect(frame, bg);

    for (std::size_t i = 0; i < state.options.size() && i < state.item_rects.size(); ++i) {
        const SkRect ir = ToSkRect(state.item_rects[i]);
        const bool hovered = ir.contains(mouse_x, mouse_y);
        const bool selected = (i == state.selected_index);
        if (hovered) {
            SkPaint hbg;
            hbg.setColor(ToSkColor(palette.bg_selected));
            canvas->drawRect(ir, hbg);
        } else if (selected) {
            SkPaint sbg;
            sbg.setColor(ToSkColor(palette.bg_surface));
            canvas->drawRect(ir, sbg);
        }
        const ColorRgba fg = hovered ? palette.text_on_accent
                                     : (selected ? palette.accent_primary : palette.text_primary);
        DrawTextBox(canvas, state.options[i], font, fg,
                    SkRect::MakeLTRB(ir.left() + 8.0F, ir.top(), ir.right() - 8.0F, ir.bottom()),
                    TextAlign::Left, true);
    }

    SkRect br = popup;
    br.inset(0.5F, 0.5F);
    SkPaint border;
    border.setStyle(SkPaint::kStroke_Style);
    border.setStrokeWidth(1.0F);
    border.setColor(ToSkColor(palette.border_strong));
    canvas->drawRRect(SkRRect::MakeRectXY(br, 2.0F, 2.0F), border);
}

void DrawTextInput(SkCanvas* canvas, SkRect rect, const TextInputState& input, const SkFont& font,
                   const ThemePalette& palette, bool show_cursor, bool leading_search_icon,
                   bool enabled) {
    if (canvas == nullptr) {
        return;
    }
    SkPaint fill;
    fill.setColor(ToSkColor(enabled ? palette.bg_canvas : palette.bg_surface));
    canvas->drawRRect(SkRRect::MakeRectXY(rect, 2.0F, 2.0F), fill);

    SkRect br = rect;
    br.inset(0.5F, 0.5F);
    SkPaint border;
    border.setStyle(SkPaint::kStroke_Style);
    border.setColor(ToSkColor(input.focused ? palette.accent_primary : palette.border_strong));
    canvas->drawRRect(SkRRect::MakeRectXY(br, 2.0F, 2.0F), border);

    float text_x = rect.left() + 8.0F;
    if (leading_search_icon) {
        DrawIcon(canvas, IconId::Search,
                 SkRect::MakeXYWH(rect.left() + 6.0F, rect.centerY() - 8.0F, 16.0F, 16.0F),
                 palette.text_muted, 1.6F);
        text_x = rect.left() + 27.0F;
    }

    const SkRect text_rect = SkRect::MakeLTRB(text_x, rect.top(), rect.right() - 8.0F, rect.bottom());
    canvas->save();
    canvas->clipRect(text_rect);

    if (input.text.empty()) {
        DrawTextBox(canvas, input.placeholder, font, palette.text_muted, text_rect, TextAlign::Left,
                    true);
    } else {
        if (input.focused && input.HasSelection()) {
            const auto [lo, hi] = input.SelectionRange();
            const float x0 = text_x + font.measureText(input.text.data(), lo, SkTextEncoding::kUTF8);
            const float x1 = text_x + font.measureText(input.text.data(), hi, SkTextEncoding::kUTF8);
            SkPaint sel;
            sel.setColor(ToSkColor(palette.bg_selected, 140));
            canvas->drawRect(SkRect::MakeLTRB(x0, rect.top() + 3.0F, x1, rect.bottom() - 3.0F), sel);
        }
        DrawTextBox(canvas, input.text, font, enabled ? palette.text_primary : palette.text_muted,
                    text_rect, TextAlign::Left, false);
    }

    if (input.focused && show_cursor && enabled) {
        const float cx =
            text_x + font.measureText(input.text.data(), std::min(input.cursor, input.text.size()),
                                      SkTextEncoding::kUTF8);
        SkPaint caret;
        caret.setColor(ToSkColor(palette.text_primary));
        caret.setStrokeWidth(1.2F);
        canvas->drawLine(cx, rect.top() + 4.0F, cx, rect.bottom() - 4.0F, caret);
    }
    canvas->restore();
}

void DrawClassicDialogFooter(SkCanvas* canvas, float win_w, float win_h,
                             const ThemePalette& palette, std::string_view error_text,
                             const SkFont* error_font, float error_max_x) {
    const float footer_y = win_h - DialogMetrics::kFooterH;
    SkPaint bg;
    bg.setColor(ToSkColor(palette.bg_surface));
    canvas->drawRect(SkRect::MakeXYWH(0.0F, footer_y, win_w, DialogMetrics::kFooterH), bg);

    SkPaint line;
    line.setColor(ToSkColor(palette.border_subtle));
    canvas->drawLine(0.0F, footer_y, win_w, footer_y, line);

    if (!error_text.empty() && error_font != nullptr && error_max_x > DialogMetrics::kMargin) {
        DrawTextBox(canvas, error_text, *error_font, palette.status_error,
                    SkRect::MakeLTRB(DialogMetrics::kMargin, footer_y, error_max_x, win_h),
                    TextAlign::Left, true);
    }
}

void DrawCheckbox(SkCanvas* canvas, SkRect rect, bool checked, std::string_view label,
                  const SkFont& font, const ThemePalette& palette, float check_t,
                  bool indeterminate) {
    if (canvas == nullptr) {
        return;
    }
    const float t = indeterminate ? 1.0F
                                  : (check_t >= 0.0F ? std::clamp(check_t, 0.0F, 1.0F)
                                                     : (checked ? 1.0F : 0.0F));
    const float box_size = 14.0F;
    const float box_y = rect.y() + (rect.height() - box_size) * 0.5F;
    const SkRect box = SkRect::MakeXYWH(rect.x(), box_y, box_size, box_size);
    const SkRRect rbox = SkRRect::MakeRectXY(box, 2.0F, 2.0F);

    SkPaint box_paint;
    box_paint.setAntiAlias(true);
    box_paint.setColor(ToSkColor(LerpColor(palette.bg_canvas, palette.accent_primary, t)));
    canvas->drawRRect(rbox, box_paint);

    if (t < 0.99F) {
        SkRect br = box;
        br.inset(0.5F, 0.5F);
        SkPaint border_paint;
        border_paint.setAntiAlias(true);
        border_paint.setStyle(SkPaint::kStroke_Style);
        border_paint.setStrokeWidth(1.0F);
        border_paint.setColor(
            ToSkColor(LerpColor(palette.border_strong, palette.accent_primary, t)));
        canvas->drawRRect(SkRRect::MakeRectXY(br, 2.0F, 2.0F), border_paint);
    }

    if (indeterminate) {
        SkPaint dash;
        dash.setAntiAlias(true);
        dash.setColor(ToSkColor(palette.text_on_accent));
        canvas->drawRect(
            SkRect::MakeXYWH(box.left() + 3.0F, box.centerY() - 1.0F, box.width() - 6.0F, 2.0F),
            dash);
    } else if (t > 0.01F) {
        SkPathBuilder pb;
        pb.moveTo(box.left() + 3.0F, box.centerY() + 0.5F);
        pb.lineTo(box.left() + 5.8F, box.bottom() - 3.5F);
        pb.lineTo(box.right() - 3.0F, box.top() + 3.5F);
        const SkPath check = pb.detach();

        SkPaint tick;
        tick.setAntiAlias(true);
        tick.setStyle(SkPaint::kStroke_Style);
        tick.setStrokeWidth(1.5F);
        tick.setStrokeCap(SkPaint::kRound_Cap);
        tick.setStrokeJoin(SkPaint::kRound_Join);
        tick.setColor(ToSkColor(palette.text_on_accent, static_cast<std::uint8_t>(t * 255.0F)));
        canvas->drawPath(check, tick);
    }

    if (!label.empty()) {
        const SkRect text_rect =
            SkRect::MakeLTRB(box.right() + 7.0F, rect.top(), rect.right(), rect.bottom());
        DrawTextBox(canvas, label, font, palette.text_primary, text_rect, TextAlign::Left, true);
    }
}

void DrawProgressBar(SkCanvas* canvas, SkRect rect, double progress, ColorRgba fill_color,
                     const SkFont& font, const ThemePalette& palette, bool show_label) {
    const double clamped = std::clamp(progress, 0.0, 1.0);
    SkPaint bg;
    bg.setColor(ToSkColor(palette.bg_canvas));
    canvas->drawRRect(SkRRect::MakeRectXY(rect, 2.0F, 2.0F), bg);

    if (clamped > 0.0) {
        SkPaint bar;
        bar.setColor(ToSkColor(fill_color));
        const SkRect fill_r = SkRect::MakeXYWH(rect.left(), rect.top(),
                                               rect.width() * static_cast<float>(clamped),
                                               rect.height());
        canvas->drawRRect(SkRRect::MakeRectXY(fill_r, 2.0F, 2.0F), bar);
    }

    SkPaint border;
    border.setStyle(SkPaint::kStroke_Style);
    border.setColor(ToSkColor(palette.border_strong));
    canvas->drawRRect(SkRRect::MakeRectXY(rect, 2.0F, 2.0F), border);

    if (show_label) {
        const std::string pct = std::format("{:.0f}%", clamped * 100.0);
        DrawTextBox(canvas, pct, font, clamped > 0.55 ? palette.text_on_accent : palette.text_primary,
                    rect, TextAlign::Center, false);
    }
}

void DrawSplitHandle(SkCanvas* canvas, SkRect rect, bool hovered_or_dragging,
                     const ThemePalette& palette) {
    SkPaint bg;
    bg.setColor(ToSkColor(hovered_or_dragging ? palette.accent_primary : palette.border_subtle));
    canvas->drawRect(rect, bg);
}

void LayoutContextMenu(std::vector<ContextMenuItem>& items, SkRect& out_menu_rect, float anchor_x,
                       float anchor_y, float viewport_w, float viewport_h, const SkFont& font,
                       float min_width) {
    constexpr float kPadY = 3.0F;
    constexpr float kItemH = 24.0F;
    constexpr float kSepH = 7.0F;
    constexpr float kLeftGutter = 32.0F;
    constexpr float kRightPad = 14.0F;

    float max_label_w = 0.0F;
    float total_h = kPadY * 2.0F;
    for (const auto& item : items) {
        if (item.is_separator) {
            total_h += kSepH;
        } else {
            total_h += kItemH;
            const float w =
                font.measureText(item.label.data(), item.label.size(), SkTextEncoding::kUTF8);
            max_label_w = std::max(max_label_w, w);
        }
    }

    const float menu_w = std::max(min_width, std::ceil(kLeftGutter + max_label_w + kRightPad));
    const float mx = std::min(anchor_x, std::max(4.0F, viewport_w - menu_w - 8.0F));
    const float my = std::min(anchor_y, std::max(4.0F, viewport_h - total_h - 8.0F));
    out_menu_rect = SkRect::MakeXYWH(mx, my, menu_w, total_h);

    float y = my + kPadY;
    for (auto& item : items) {
        if (item.is_separator) {
            item.rect = SkRect::MakeXYWH(mx, y, menu_w, kSepH);
            y += kSepH;
        } else {
            item.rect = SkRect::MakeXYWH(mx + 4.0F, y, menu_w - 8.0F, kItemH);
            y += kItemH;
        }
    }
}

void DrawContextMenu(SkCanvas* canvas, SkRect menu_rect, std::span<const ContextMenuItem> items,
                     float mouse_x, float mouse_y, const SkFont& font, const ThemePalette& palette,
                     float reveal_t) {
    const float alpha = std::clamp(reveal_t, 0.0F, 1.0F);
    if (canvas == nullptr || items.empty() || alpha <= 0.01F) {
        return;
    }

    const bool use_layer = alpha < 0.99F;
    if (use_layer) {
        canvas->saveLayerAlpha(nullptr, static_cast<std::uint8_t>(alpha * 255.0F));
    }
    const float dy = -(1.0F - alpha) * 3.0F;
    canvas->save();
    canvas->translate(0.0F, dy);

    SkPaint shadow;
    shadow.setAntiAlias(true);
    shadow.setColor(SkColorSetARGB(36, 0, 0, 0));
    SkRect shadow_rect = menu_rect;
    shadow_rect.offset(1.0F, 2.0F);
    canvas->drawRRect(SkRRect::MakeRectXY(shadow_rect, 2.0F, 2.0F), shadow);

    const SkRRect frame = SkRRect::MakeRectXY(menu_rect, 2.0F, 2.0F);
    SkPaint bg;
    bg.setAntiAlias(true);
    bg.setColor(ToSkColor(palette.bg_surface));
    canvas->drawRRect(frame, bg);

    SkPaint border;
    border.setAntiAlias(true);
    border.setStyle(SkPaint::kStroke_Style);
    border.setStrokeWidth(1.0F);
    border.setColor(ToSkColor(palette.border_strong));
    canvas->drawRRect(frame, border);

    for (const auto& item : items) {
        if (item.is_separator) {
            SkPaint sep;
            sep.setColor(ToSkColor(palette.border_subtle));
            const float sy = item.rect.centerY();
            canvas->drawLine(item.rect.left() + 6.0F, sy, item.rect.right() - 6.0F, sy, sep);
            continue;
        }

        const bool hovered = item.rect.contains(mouse_x, mouse_y);
        if (hovered) {
            SkPaint hover;
            hover.setAntiAlias(true);
            hover.setColor(item.destructive ? ToSkColor(palette.status_error)
                                            : ToSkColor(palette.bg_selected));
            canvas->drawRRect(SkRRect::MakeRectXY(item.rect, 2.0F, 2.0F), hover);
        }

        if (item.checkable) {
            const SkRect check_rect =
                SkRect::MakeXYWH(item.rect.left() + 8.0F, item.rect.top(),
                                 item.rect.width() - 16.0F, item.rect.height());
            DrawCheckbox(canvas, check_rect, item.checked, item.label, font, palette,
                         item.checked ? 1.0F : 0.0F);
            continue;
        }

        if (item.icon.has_value()) {
            const ColorRgba icon_color =
                hovered ? palette.text_on_accent
                        : (item.destructive ? palette.status_error : palette.text_secondary);
            const SkRect icon_box =
                SkRect::MakeXYWH(item.rect.left() + 8.0F, item.rect.centerY() - 7.0F, 14.0F, 14.0F);
            DrawIcon(canvas, *item.icon, icon_box, icon_color, 1.5F);
        }

        const SkRect text_r = SkRect::MakeLTRB(item.rect.left() + 30.0F, item.rect.top(),
                                               item.rect.right() - 10.0F, item.rect.bottom());
        DrawTextBox(canvas, item.label, font,
                    hovered ? palette.text_on_accent
                            : (item.destructive ? palette.status_error : palette.text_primary),
                    text_r, TextAlign::Left, true);
    }
    canvas->restore();
    if (use_layer) {
        canvas->restore();
    }
}

void DrawPigeonLogo(SkCanvas* canvas, SkRect rect) {
    if (canvas == nullptr || rect.width() <= 0.0F || rect.height() <= 0.0F) {
        return;
    }
    const float side = std::min(rect.width(), rect.height());
    const float scale = side / 24.0F;
    const float ox = rect.x() + (rect.width() - side) * 0.5F;
    const float oy = rect.y() + (rect.height() - side) * 0.5F;

    canvas->save();
    canvas->translate(ox, oy);
    canvas->scale(scale, scale);

    auto draw_tri = [&](SkPoint a, SkPoint b, SkPoint c, ColorRgba col) {
        SkPathBuilder pb;
        pb.moveTo(a);
        pb.lineTo(b);
        pb.lineTo(c);
        pb.close();
        SkPaint p;
        p.setAntiAlias(true);
        p.setColor(ToSkColor(col));
        canvas->drawPath(pb.detach(), p);
    };

    draw_tri({1.0F, 21.5F}, {11.2F, 2.0F}, {14.8F, 11.5F}, ColorRgba{0x1B, 0x5E, 0x8A, 255});
    draw_tri({23.0F, 3.5F}, {14.8F, 11.5F}, {12.2F, 20.8F}, ColorRgba{0x32, 0x8C, 0xC1, 255});
    draw_tri({12.2F, 20.8F}, {8.0F, 16.8F}, {14.8F, 11.5F}, ColorRgba{0x2A, 0x72, 0xDA, 255});

    canvas->restore();
}

} // namespace pigeon

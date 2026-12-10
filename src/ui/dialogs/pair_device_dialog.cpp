#include "ui/dialogs/pair_device_dialog.hpp"

#include "ui/widgets/widgets.hpp"

#include "include/core/SkRRect.h"

#include <format>

namespace pigeon {

void PairDeviceDialog::Open(PendingRequestSnapshot req,
                            std::function<void(std::uint64_t, bool)> on_decision) {
    req_ = std::move(req);
    on_decision_ = std::move(on_decision);
    close_requested_ = false;
}

void PairDeviceDialog::Render(SkCanvas* canvas, float w, float h, const SkFont& font_body,
                              const SkFont& font_small, const SkFont& font_header,
                              const ThemePalette& palette) {
    canvas->clear(ToSkColor(palette.bg_surface));

    const UiRect body = ComputeDialogBodyRect(w, h);
    DrawTextBox(canvas, std::format("Pair with {}", req_.peer_name), font_header,
                palette.text_primary, SkRect::MakeXYWH(body.x, body.y, body.w, 24.0F));
    DrawTextBox(canvas, "Verify this 6-digit code matches the other device:", font_body,
                palette.text_secondary, SkRect::MakeXYWH(body.x, body.y + 30.0F, body.w, 20.0F));

    const SkRect code_box = SkRect::MakeXYWH(body.x + 24.0F, body.y + 62.0F, body.w - 48.0F, 54.0F);
    SkPaint bg;
    bg.setColor(ToSkColor(palette.bg_canvas));
    canvas->drawRRect(SkRRect::MakeRectXY(code_box, 4.0F, 4.0F), bg);
    SkPaint br;
    br.setStyle(SkPaint::kStroke_Style);
    br.setColor(ToSkColor(palette.accent_primary));
    canvas->drawRRect(SkRRect::MakeRectXY(code_box, 4.0F, 4.0F), br);

    std::string spaced = req_.pairing_code;
    if (spaced.size() == 6U) {
        spaced = spaced.substr(0, 3) + " " + spaced.substr(3, 3);
    }
    SkFont big_font = font_header;
    big_font.setSize(28.0F);
    DrawTextBox(canvas, spaced, big_font, palette.text_primary, code_box, TextAlign::Center, false);

    DrawTextBox(canvas, std::format("Peer fingerprint: {}", ShortFingerprint(req_.peer_fingerprint)),
                font_small, palette.text_muted,
                SkRect::MakeXYWH(body.x, body.y + 126.0F, body.w, 18.0F), TextAlign::Center);

    DrawClassicDialogFooter(canvas, w, h, palette);
    const auto [primary_ui, cancel_ui] = ComputeDialogFooterButtons(w, h, 112.0F, 88.0F);
    confirm_rect_ = ToSkRect(primary_ui);
    cancel_rect_ = ToSkRect(cancel_ui);

    DrawToolbarButton(canvas, confirm_rect_, "Confirm Match", font_body, palette,
                      confirm_rect_.contains(mouse_x_, mouse_y_), false, true, true, false);
    DrawToolbarButton(canvas, cancel_rect_, "Cancel", font_body, palette,
                      cancel_rect_.contains(mouse_x_, mouse_y_), false, true, false, false);
}

void PairDeviceDialog::OnMouseMove(float x, float y) {
    mouse_x_ = x;
    mouse_y_ = y;
}

void PairDeviceDialog::OnMouseButton(bool down, float x, float y) {
    mouse_x_ = x;
    mouse_y_ = y;
    if (down) {
        return;
    }
    if (confirm_rect_.contains(x, y)) {
        close_requested_ = true;
        if (on_decision_) {
            on_decision_(req_.request_id, true);
        }
    } else if (cancel_rect_.contains(x, y)) {
        close_requested_ = true;
        if (on_decision_) {
            on_decision_(req_.request_id, false);
        }
    }
}

bool PairDeviceDialog::OnKey(std::uint32_t vk, bool down) {
    if (!down) {
        return false;
    }
    if (vk == 0x0D) {
        close_requested_ = true;
        if (on_decision_) {
            on_decision_(req_.request_id, true);
        }
        return true;
    }
    if (vk == 0x1B) {
        close_requested_ = true;
        if (on_decision_) {
            on_decision_(req_.request_id, false);
        }
        return true;
    }
    return false;
}

} // namespace pigeon

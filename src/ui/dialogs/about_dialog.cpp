#include "ui/dialogs/about_dialog.hpp"

#include "core/version.hpp"
#include "ui/widgets/widgets.hpp"

#include <format>

namespace pigeon {

void AboutDialog::Open(std::string fingerprint_hex,
                       std::function<void(std::string_view)> on_copy) {
    fingerprint_hex_ = std::move(fingerprint_hex);
    on_copy_ = std::move(on_copy);
    copied_ = false;
    close_requested_ = false;
}

void AboutDialog::Render(SkCanvas* canvas, float w, float h, const SkFont& font_body,
                         const SkFont& font_small, const SkFont& font_header,
                         const ThemePalette& palette) {
    canvas->clear(ToSkColor(palette.bg_surface));

    const UiRect body = ComputeDialogBodyRect(w, h);
    DrawPigeonLogo(canvas, SkRect::MakeXYWH(body.x, body.y + 4.0F, 48.0F, 48.0F));
    DrawTextBox(canvas, std::format("Pigeon {}", VersionString()), font_header,
                palette.text_primary,
                SkRect::MakeXYWH(body.x + 60.0F, body.y + 6.0F, body.w - 60.0F, 24.0F));
    DrawTextBox(canvas, "Offline LAN file sharing (Noise XX + X25519 + ChaCha20-Poly1305)",
                font_small, palette.text_secondary,
                SkRect::MakeXYWH(body.x + 60.0F, body.y + 32.0F, body.w - 60.0F, 18.0F));

    DrawTextBox(canvas, "Device Identity Fingerprint (SHA-256):", font_small, palette.text_muted,
                SkRect::MakeXYWH(body.x, body.y + 72.0F, body.w, 18.0F));
    DrawTextBox(canvas, fingerprint_hex_, font_small, palette.text_primary,
                SkRect::MakeXYWH(body.x, body.y + 92.0F, body.w, 18.0F));

    DrawClassicDialogFooter(canvas, w, h, palette);
    const auto [copy_ui, close_ui] = ComputeDialogFooterButtons(w, h, 128.0F, 88.0F);
    copy_rect_ = ToSkRect(copy_ui);
    close_rect_ = ToSkRect(close_ui);

    DrawToolbarButton(canvas, copy_rect_, copied_ ? "Copied" : "Copy Fingerprint", font_small,
                      palette, copy_rect_.contains(mouse_x_, mouse_y_), false, true);
    DrawToolbarButton(canvas, close_rect_, "Close", font_body, palette,
                      close_rect_.contains(mouse_x_, mouse_y_), false, true, true, false);
}

void AboutDialog::OnMouseMove(float x, float y) {
    mouse_x_ = x;
    mouse_y_ = y;
}

void AboutDialog::OnMouseButton(bool down, float x, float y) {
    mouse_x_ = x;
    mouse_y_ = y;
    if (down) {
        return;
    }
    if (copy_rect_.contains(x, y)) {
        if (on_copy_) {
            on_copy_(fingerprint_hex_);
            copied_ = true;
        }
    } else if (close_rect_.contains(x, y)) {
        close_requested_ = true;
    }
}

bool AboutDialog::OnKey(std::uint32_t vk, bool down) {
    if (down && (vk == 0x1B || vk == 0x0D)) {
        close_requested_ = true;
        return true;
    }
    return false;
}

} // namespace pigeon

#include "ui/dialogs/send_text_dialog.hpp"

#include "protocol/message_codec.hpp"
#include "ui/widgets/widgets.hpp"

#include <format>

namespace pigeon {

void SendTextDialog::Open(std::string peer_name, std::string initial_text,
                          std::function<std::string()> on_get_clipboard,
                          std::function<void(std::string text)> on_send) {
    peer_name_ = std::move(peer_name);
    on_get_clipboard_ = std::move(on_get_clipboard);
    on_send_ = std::move(on_send);
    text_input_.placeholder = "Text or URL";
    text_input_.SetText(std::move(initial_text));
    text_input_.Focus(true);
    error_text_.clear();
    close_requested_ = false;
}

void SendTextDialog::TrySubmit() {
    if (text_input_.text.empty()) {
        error_text_ = "Enter text";
        return;
    }
    if (text_input_.text.size() > kMaxTextMessageBytes) {
        error_text_ = "Text exceeds 60 KiB limit";
        return;
    }
    close_requested_ = true;
    if (on_send_) {
        on_send_(text_input_.text);
    }
}

void SendTextDialog::Render(SkCanvas* canvas, float w, float h, const SkFont& font_body,
                            const SkFont& font_small, const SkFont& font_header,
                            const ThemePalette& palette, bool show_cursor) {
    canvas->clear(ToSkColor(palette.bg_surface));

    const UiRect body = ComputeDialogBodyRect(w, h);
    float y = body.y;

    DrawTextBox(canvas, std::format("Send text to {}", peer_name_), font_header,
                palette.text_primary, SkRect::MakeXYWH(body.x, y, body.w, 22.0F));
    y += 28.0F;

    DrawTextBox(canvas, "Message", font_small, palette.text_secondary,
                SkRect::MakeXYWH(body.x, y, body.w - 118.0F, 22.0F));
    paste_rect_ = SkRect::MakeXYWH(body.x + body.w - 78.0F, y - 2.0F, 78.0F, 24.0F);
    DrawToolbarButton(canvas, paste_rect_, "Paste", font_small, palette,
                      paste_rect_.contains(mouse_x_, mouse_y_), false, true, false, false);
    y += 26.0F;

    text_rect_ = SkRect::MakeXYWH(body.x, y, body.w, DialogMetrics::kInputH);
    DrawTextInput(canvas, text_rect_, text_input_, font_body, palette, show_cursor);
    y += DialogMetrics::kInputH + 8.0F;

    if (text_input_.text.size() > 4096U) {
        DrawTextBox(canvas,
                    std::format("{} / {}", FormatBytes(text_input_.text.size()),
                                FormatBytes(kMaxTextMessageBytes)),
                    font_small, palette.text_muted, SkRect::MakeXYWH(body.x, y, body.w, 16.0F));
    }

    const auto [primary_ui, cancel_ui] = ComputeDialogFooterButtons(w, h, 92.0F, 88.0F);
    send_rect_ = ToSkRect(primary_ui);
    cancel_rect_ = ToSkRect(cancel_ui);
    DrawClassicDialogFooter(canvas, w, h, palette, error_text_, &font_small,
                            send_rect_.left() - 8.0F);

    DrawToolbarButton(canvas, send_rect_, "Send", font_body, palette,
                      send_rect_.contains(mouse_x_, mouse_y_), false, true, true, false);
    DrawToolbarButton(canvas, cancel_rect_, "Cancel", font_body, palette,
                      cancel_rect_.contains(mouse_x_, mouse_y_), false, true, false, false);
}

void SendTextDialog::OnMouseMove(float x, float y) {
    mouse_x_ = x;
    mouse_y_ = y;
}

void SendTextDialog::OnMouseButton(bool down, float x, float y) {
    mouse_x_ = x;
    mouse_y_ = y;
    if (down) {
        if (text_rect_.contains(x, y)) {
            text_input_.Focus(false);
        } else {
            text_input_.Blur();
        }
        return;
    }
    if (paste_rect_.contains(x, y)) {
        if (on_get_clipboard_) {
            text_input_.SetText(on_get_clipboard_());
            text_input_.Focus(true);
            error_text_.clear();
        }
    } else if (send_rect_.contains(x, y)) {
        TrySubmit();
    } else if (cancel_rect_.contains(x, y)) {
        close_requested_ = true;
    }
}

void SendTextDialog::OnKey(std::uint32_t vk, bool down, bool ctrl, bool shift) {
    if (!down) {
        return;
    }
    if (vk == 0x1B) {
        close_requested_ = true;
        return;
    }
    if (vk == 0x0D) {
        TrySubmit();
        return;
    }
    if (ctrl && vk == 'V' && on_get_clipboard_) {
        text_input_.SetText(on_get_clipboard_());
        text_input_.Focus(true);
        error_text_.clear();
        return;
    }
    if (!text_input_.focused) {
        return;
    }
    if (vk == 0x08) {
        text_input_.Backspace();
    } else if (vk == 0x2E) {
        text_input_.DeleteForward();
    } else if (vk == 0x25) {
        text_input_.MoveLeft(shift);
    } else if (vk == 0x27) {
        text_input_.MoveRight(shift);
    } else if (vk == 0x24) {
        text_input_.MoveHome(shift);
    } else if (vk == 0x23) {
        text_input_.MoveEnd(shift);
    } else if (ctrl && vk == 'A') {
        text_input_.SelectAll();
    }
}

void SendTextDialog::OnChar(std::uint32_t codepoint) {
    if (text_input_.focused) {
        text_input_.InsertChar(codepoint);
        error_text_.clear();
    }
}

} // namespace pigeon

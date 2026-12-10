#include "ui/dialogs/incoming_request_dialog.hpp"

#include "protocol/message_codec.hpp"
#include "ui/widgets/widgets.hpp"

#include <algorithm>
#include <format>

namespace pigeon {

void IncomingRequestDialog::Open(PendingRequestSnapshot req,
                                 std::function<void(std::uint64_t, bool, bool)> on_decision) {
    req_ = std::move(req);
    on_decision_ = std::move(on_decision);
    open_url_rect_ = SkRect::MakeEmpty();
    close_requested_ = false;
}

void IncomingRequestDialog::Render(SkCanvas* canvas, float w, float h, const SkFont& font_body,
                                   const SkFont& font_small, const SkFont& font_header,
                                   const ThemePalette& palette) {
    canvas->clear(ToSkColor(palette.bg_surface));

    const UiRect body = ComputeDialogBodyRect(w, h);
    if (req_.is_text_request) {
        DrawTextBox(canvas, std::format("Incoming text from {}", req_.peer_name), font_header,
                    palette.text_primary, SkRect::MakeXYWH(body.x, body.y, body.w, 24.0F));
        DrawTextBox(canvas,
                    std::format("{} bytes  |  Fingerprint {}", req_.text_content.size(),
                                ShortFingerprint(req_.peer_fingerprint)),
                    font_small, palette.text_secondary,
                    SkRect::MakeXYWH(body.x, body.y + 26.0F, body.w, 18.0F));

        const SkRect text_box =
            SkRect::MakeXYWH(body.x, body.y + 52.0F, body.w, std::max(60.0F, body.h - 56.0F));
        DrawGroupBox(canvas, text_box, "Preview", font_small, palette);
        DrawTextBox(canvas, req_.text_content, font_body, palette.text_primary,
                    SkRect::MakeXYWH(text_box.left() + 10.0F, text_box.top() + 22.0F,
                                     text_box.width() - 20.0F, text_box.height() - 30.0F),
                    TextAlign::Left, true);

        DrawClassicDialogFooter(canvas, w, h, palette);
        const bool is_url = IsHttpUrl(req_.text_content);
        const auto [primary_ui, cancel_ui] = ComputeDialogFooterButtons(w, h, 96.0F, 92.0F);
        accept_rect_ = ToSkRect(primary_ui);
        decline_rect_ = ToSkRect(cancel_ui);
        if (is_url) {
            open_url_rect_ =
                SkRect::MakeXYWH(decline_rect_.left() - 8.0F - 110.0F, decline_rect_.top(), 110.0F,
                                 decline_rect_.height());
            DrawToolbarButton(canvas, open_url_rect_, "Copy & Open", font_body, palette,
                              open_url_rect_.contains(mouse_x_, mouse_y_), false, true, false,
                              false);
        } else {
            open_url_rect_ = SkRect::MakeEmpty();
        }
        DrawToolbarButton(canvas, accept_rect_, "Copy", font_body, palette,
                          accept_rect_.contains(mouse_x_, mouse_y_), false, true, true, false);
        DrawToolbarButton(canvas, decline_rect_, "Decline", font_body, palette,
                          decline_rect_.contains(mouse_x_, mouse_y_), false, true, false, false);
        return;
    }

    open_url_rect_ = SkRect::MakeEmpty();
    DrawTextBox(canvas, std::format("Incoming transfer from {}", req_.peer_name), font_header,
                palette.text_primary, SkRect::MakeXYWH(body.x, body.y, body.w, 24.0F));
    DrawTextBox(
        canvas,
        std::format("{} files, {} total  |  Fingerprint {}", req_.manifest.FileCount(),
                    FormatBytes(req_.manifest.TotalBytes()),
                    ShortFingerprint(req_.peer_fingerprint)),
        font_small, palette.text_secondary,
        SkRect::MakeXYWH(body.x, body.y + 26.0F, body.w, 18.0F));

    const SkRect list_box =
        SkRect::MakeXYWH(body.x, body.y + 52.0F, body.w, std::max(60.0F, body.h - 56.0F));
    DrawGroupBox(canvas, list_box, "Files", font_small, palette);

    float row_y = list_box.top() + 20.0F;
    const float max_y = list_box.bottom() - 8.0F;
    for (const auto& entry : req_.manifest.entries) {
        if (entry.is_dir) {
            continue;
        }
        if (row_y + 18.0F > max_y) {
            DrawTextBox(canvas, "...", font_small, palette.text_muted,
                        SkRect::MakeXYWH(list_box.left() + 10.0F, row_y, list_box.width() - 20.0F,
                                         18.0F));
            break;
        }
        DrawTextBox(
            canvas, entry.relative_path, font_small, palette.text_primary,
            SkRect::MakeXYWH(list_box.left() + 10.0F, row_y, list_box.width() - 96.0F, 18.0F));
        DrawTextBox(canvas, FormatBytes(entry.size), font_small, palette.text_secondary,
                    SkRect::MakeXYWH(list_box.right() - 84.0F, row_y, 74.0F, 18.0F),
                    TextAlign::Right);
        row_y += 20.0F;
    }

    DrawClassicDialogFooter(canvas, w, h, palette);
    const auto [primary_ui, cancel_ui] = ComputeDialogFooterButtons(w, h, 96.0F, 92.0F);
    accept_rect_ = ToSkRect(primary_ui);
    decline_rect_ = ToSkRect(cancel_ui);

    DrawToolbarButton(canvas, accept_rect_, "Accept", font_body, palette,
                      accept_rect_.contains(mouse_x_, mouse_y_), false, true, true, false);
    DrawToolbarButton(canvas, decline_rect_, "Decline", font_body, palette,
                      decline_rect_.contains(mouse_x_, mouse_y_), false, true, false, false);
}

void IncomingRequestDialog::OnMouseMove(float x, float y) {
    mouse_x_ = x;
    mouse_y_ = y;
}

void IncomingRequestDialog::OnMouseButton(bool down, float x, float y) {
    mouse_x_ = x;
    mouse_y_ = y;
    if (down) {
        return;
    }
    if (accept_rect_.contains(x, y)) {
        close_requested_ = true;
        if (on_decision_) {
            on_decision_(req_.request_id, true, false);
        }
    } else if (!open_url_rect_.isEmpty() && open_url_rect_.contains(x, y)) {
        close_requested_ = true;
        if (on_decision_) {
            on_decision_(req_.request_id, true, true);
        }
    } else if (decline_rect_.contains(x, y)) {
        close_requested_ = true;
        if (on_decision_) {
            on_decision_(req_.request_id, false, false);
        }
    }
}

bool IncomingRequestDialog::OnKey(std::uint32_t vk, bool down) {
    if (!down) {
        return false;
    }
    if (vk == 0x0D) { // VK_RETURN
        close_requested_ = true;
        if (on_decision_) {
            on_decision_(req_.request_id, true, false);
        }
        return true;
    }
    if (vk == 0x1B) { // VK_ESCAPE
        close_requested_ = true;
        if (on_decision_) {
            on_decision_(req_.request_id, false, false);
        }
        return true;
    }
    return false;
}

} // namespace pigeon

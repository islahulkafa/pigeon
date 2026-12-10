#include "ui/dialogs/send_files_dialog.hpp"

#include "ui/layout/table_model.hpp"
#include "ui/widgets/widgets.hpp"

#include <algorithm>
#include <format>

namespace pigeon {

namespace {

constexpr float kPeerRowH = 38.0F;

std::string FileNameUtf8(const std::filesystem::path& p) {
    const auto u8 = p.filename().u8string();
    if (!u8.empty()) {
        return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
    }
    const auto full = p.u8string();
    return std::string(reinterpret_cast<const char*>(full.data()), full.size());
}

} // namespace

void SendFilesDialog::Open(std::vector<std::filesystem::path> paths,
                           std::vector<PeerSnapshot> peers, SendCallback on_send) {
    paths_ = std::move(paths);
    peers_ = std::move(peers);
    on_send_ = std::move(on_send);
    selected_index_ = peers_.empty() ? std::nullopt : std::optional<std::size_t>(0U);
    scroll_.offset_y = 0.0F;
    scroll_.target_offset_y = 0.0F;
    close_requested_ = false;
}

void SendFilesDialog::AddPaths(const std::vector<std::filesystem::path>& paths) {
    for (const auto& p : paths) {
        if (std::find(paths_.begin(), paths_.end(), p) == paths_.end()) {
            paths_.push_back(p);
        }
    }
}

void SendFilesDialog::UpdatePeers(std::vector<PeerSnapshot> peers) {
    std::optional<Fingerprint> prev_fp;
    if (selected_index_.has_value() && *selected_index_ < peers_.size()) {
        prev_fp = peers_[*selected_index_].fingerprint;
    }
    peers_ = std::move(peers);
    if (peers_.empty()) {
        selected_index_.reset();
        return;
    }
    if (prev_fp.has_value()) {
        for (std::size_t i = 0; i < peers_.size(); ++i) {
            if (peers_[i].fingerprint == *prev_fp) {
                selected_index_ = i;
                return;
            }
        }
    }
    if (!selected_index_.has_value() || *selected_index_ >= peers_.size()) {
        selected_index_ = 0U;
    }
}

void SendFilesDialog::Render(SkCanvas* canvas, float w, float h, const SkFont& font_body,
                             const SkFont& font_small, const SkFont& font_header,
                             const ThemePalette& palette) {
    canvas->clear(ToSkColor(palette.bg_surface));

    const UiRect body = ComputeDialogBodyRect(w, h);
    float y = body.y + 4.0F;

    const std::string title =
        paths_.size() == 1U
            ? std::format("Send \"{}\"", FileNameUtf8(paths_.front()))
            : std::format("Send {} items", paths_.size());
    DrawTextBox(canvas, title, font_header, palette.text_primary,
                SkRect::MakeXYWH(body.x, y, body.w, 22.0F));
    y += 26.0F;

    DrawTextBox(canvas, "Select destination device", font_small, palette.text_secondary,
                SkRect::MakeXYWH(body.x, y, body.w, 16.0F));
    y += 20.0F;

    list_rect_ = SkRect::MakeLTRB(body.x, y, body.x + body.w, body.y + body.h - 4.0F);
    SkPaint list_bg;
    list_bg.setColor(ToSkColor(palette.bg_canvas));
    canvas->drawRect(list_rect_, list_bg);

    scroll_.SetBounds(static_cast<float>(peers_.size()) * kPeerRowH, list_rect_.height());

    if (peers_.empty()) {
        DrawTextBox(canvas, "Listening for nearby Pigeon devices on LAN...", font_small,
                    palette.text_muted, list_rect_, TextAlign::Center);
    } else {
        canvas->save();
        canvas->clipRect(list_rect_);
        const auto vis = ComputeVisibleRows(peers_.size(), kPeerRowH, scroll_.offset_y,
                                            list_rect_.height());
        for (std::size_t i = vis.first; i < vis.last_exclusive; ++i) {
            const float row_y =
                list_rect_.top() + vis.first_row_y + static_cast<float>(i - vis.first) * kPeerRowH;
            const SkRect row_r = SkRect::MakeXYWH(list_rect_.left(), row_y, list_rect_.width(),
                                                  kPeerRowH);
            const bool selected = selected_index_.has_value() && *selected_index_ == i;
            if (selected) {
                SkPaint sel;
                sel.setColor(ToSkColor(palette.bg_selected));
                canvas->drawRect(row_r, sel);
            } else if (i % 2U == 1U) {
                SkPaint alt;
                alt.setColor(ToSkColor(palette.bg_surface, 90));
                canvas->drawRect(row_r, alt);
            }

            const auto& p = peers_[i];
            const ColorRgba fg = selected ? palette.text_on_accent : palette.text_primary;
            const ColorRgba sub_fg = selected ? palette.text_on_accent : palette.text_secondary;
            const ColorRgba badge_fg =
                selected ? palette.text_on_accent
                         : (p.trusted ? palette.status_active : palette.status_done);

            const std::string badge = p.trusted ? "Paired" : (p.manual ? "Manual" : "Online");
            const SkRect badge_r =
                SkRect::MakeXYWH(row_r.right() - 72.0F, row_y + 4.0F, 62.0F, kPeerRowH - 8.0F);
            DrawTextBox(canvas, badge, font_small, badge_fg, badge_r, TextAlign::Right);

            DrawTextBox(canvas, p.device_name, font_body, fg,
                        SkRect::MakeXYWH(row_r.left() + 10.0F, row_y + 3.0F,
                                         row_r.width() - 88.0F, 18.0F));
            DrawTextBox(canvas,
                        std::format("{} - {}", PlatformName(p.platform), p.endpoint.ToString()),
                        font_small, sub_fg,
                        SkRect::MakeXYWH(row_r.left() + 10.0F, row_y + 20.0F,
                                         row_r.width() - 88.0F, 15.0F));
        }
        canvas->restore();
    }

    SkPaint list_border;
    list_border.setStyle(SkPaint::kStroke_Style);
    list_border.setStrokeWidth(1.0F);
    list_border.setColor(ToSkColor(palette.border_subtle));
    canvas->drawRect(list_rect_, list_border);

    DrawClassicDialogFooter(canvas, w, h, palette);
    const auto [primary_ui, cancel_ui] = ComputeDialogFooterButtons(w, h, 96.0F, 88.0F);
    send_rect_ = ToSkRect(primary_ui);
    cancel_rect_ = ToSkRect(cancel_ui);

    const bool can_send =
        selected_index_.has_value() && *selected_index_ < peers_.size() && !paths_.empty();
    DrawToolbarButton(canvas, send_rect_, "Send", font_body, palette,
                      can_send && send_rect_.contains(mouse_x_, mouse_y_), false, can_send, true,
                      false);
    DrawToolbarButton(canvas, cancel_rect_, "Cancel", font_body, palette,
                      cancel_rect_.contains(mouse_x_, mouse_y_), false, true, false, false);
}

std::optional<std::size_t> SendFilesDialog::HitTestRow(float x, float y) const noexcept {
    if (!list_rect_.contains(x, y) || peers_.empty()) {
        return std::nullopt;
    }
    const float rel_y = (y - list_rect_.top()) + scroll_.offset_y;
    if (rel_y < 0.0F) {
        return std::nullopt;
    }
    const auto idx = static_cast<std::size_t>(rel_y / kPeerRowH);
    if (idx >= peers_.size()) {
        return std::nullopt;
    }
    return idx;
}

void SendFilesDialog::ConfirmSend() {
    if (!selected_index_.has_value() || *selected_index_ >= peers_.size() || paths_.empty()) {
        return;
    }
    const PeerSnapshot chosen = peers_[*selected_index_];
    auto out_paths = std::move(paths_);
    close_requested_ = true;
    if (on_send_) {
        on_send_(chosen, std::move(out_paths));
    }
}

void SendFilesDialog::OnMouseMove(float x, float y) {
    mouse_x_ = x;
    mouse_y_ = y;
}

void SendFilesDialog::OnMouseButton(bool down, float x, float y) {
    mouse_x_ = x;
    mouse_y_ = y;
    if (down) {
        return;
    }
    if (auto row = HitTestRow(x, y); row.has_value()) {
        const auto now = std::chrono::steady_clock::now();
        const bool is_double =
            last_click_row_.has_value() && *last_click_row_ == *row &&
            (now - last_click_time_) <= std::chrono::milliseconds(400);
        selected_index_ = *row;
        last_click_row_ = *row;
        last_click_time_ = now;
        if (is_double) {
            ConfirmSend();
        }
        return;
    }
    if (send_rect_.contains(x, y)) {
        ConfirmSend();
    } else if (cancel_rect_.contains(x, y)) {
        close_requested_ = true;
    }
}

void SendFilesDialog::OnMouseWheel(float delta_y) {
    scroll_.ScrollBy(-delta_y * 36.0F);
}

bool SendFilesDialog::OnKey(std::uint32_t vk, bool down) {
    if (!down) {
        return false;
    }
    if (vk == 0x1B) { // VK_ESCAPE
        close_requested_ = true;
        return true;
    }
    if (vk == 0x0D) { // VK_RETURN
        ConfirmSend();
        return true;
    }
    if (vk == 0x26 && !peers_.empty()) { // VK_UP
        if (!selected_index_.has_value() || *selected_index_ == 0U) {
            selected_index_ = 0U;
        } else {
            --(*selected_index_);
        }
        return true;
    }
    if (vk == 0x28 && !peers_.empty()) { // VK_DOWN
        if (!selected_index_.has_value()) {
            selected_index_ = 0U;
        } else if (*selected_index_ + 1U < peers_.size()) {
            ++(*selected_index_);
        }
        return true;
    }
    return false;
}

} // namespace pigeon

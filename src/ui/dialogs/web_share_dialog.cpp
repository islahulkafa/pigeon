#include "ui/dialogs/web_share_dialog.hpp"

#include "protocol/manifest.hpp"
#include "transfer/file_source.hpp"
#include "ui/widgets/widgets.hpp"

#include "include/core/SkPaint.h"
#include "include/core/SkRRect.h"

#include <algorithm>
#include <format>

namespace pigeon {

void WebShareDialog::Open(std::vector<NetworkInterfaceInfo> interfaces, std::string device_name,
                          std::filesystem::path download_dir, std::filesystem::path data_dir,
                          std::function<void(std::string_view)> on_copy,
                          std::function<void(std::function<void(std::vector<std::filesystem::path>)>)>
                              on_pick_files,
                          std::function<void(std::function<void(std::optional<std::filesystem::path>)>)>
                              on_pick_folder,
                          std::function<void()> on_status_wake,
                          std::shared_ptr<BandwidthLimiter> send_limiter,
                          std::shared_ptr<BandwidthLimiter> receive_limiter) {
    entries_.clear();
    for (const auto& iface : interfaces) {
        if (!iface.is_up || iface.is_loopback || !iface.ipv4.has_value()) {
            continue;
        }
        const std::string tag = iface.description.empty() ? iface.name : iface.description;
        entries_.push_back(InterfaceEntry{
            .label = std::format("{} ({})", iface.ipv4->ToString(), tag),
            .ip = *iface.ipv4,
        });
    }
    if (entries_.empty()) {
        entries_.push_back(InterfaceEntry{
            .label = "127.0.0.1 (Loopback)",
            .ip = IpAddress::LoopbackV4(),
        });
    }

    device_name_ = std::move(device_name);
    download_dir_ = std::move(download_dir);
    data_dir_ = std::move(data_dir);
    on_copy_ = std::move(on_copy);
    on_pick_files_ = std::move(on_pick_files);
    on_pick_folder_ = std::move(on_pick_folder);
    on_status_wake_ = std::move(on_status_wake);
    send_limiter_ = std::move(send_limiter);
    receive_limiter_ = std::move(receive_limiter);

    mode_ = WebShareMode::Send;
    require_pin_ = false;
    share_online_ = false;
    shared_paths_.clear();
    shared_file_count_ = 0;
    shared_total_bytes_ = 0;
    cached_public_origin_.clear();
    lan_url_.clear();
    copied_feedback_ = false;
    close_requested_ = false;

    iface_dropdown_.Close();
    iface_dropdown_.options.clear();
    for (const auto& e : entries_) {
        iface_dropdown_.options.push_back(e.label);
    }
    iface_dropdown_.selected_index = 0U;
    RestartServer();
}

void WebShareDialog::Close() noexcept {
    tunnel_.Stop();
    server_.Stop();
}

void WebShareDialog::RestartServer() {
    tunnel_.Stop();
    server_.Stop();
    copied_feedback_ = false;
    cached_public_origin_.clear();
    shared_file_count_ = 0;
    shared_total_bytes_ = 0;

    if (mode_ == WebShareMode::Send && shared_paths_.empty()) {
        current_url_.clear();
        lan_url_.clear();
        qr_ = CachedQrCode{};
        return;
    }

    WebShareConfig cfg;
    cfg.mode = mode_;
    cfg.device_name = device_name_;
    cfg.download_dir = download_dir_;
    cfg.require_pin = require_pin_;
    cfg.max_upload_bytes = share_online_ ? kOnlineMaxUploadBytes : 0ULL;
    cfg.on_status_changed = on_status_wake_;
    cfg.send_limiter = send_limiter_;
    cfg.receive_limiter = receive_limiter_;

    if (mode_ == WebShareMode::Send) {
        auto built = BuildManifestFromPaths(shared_paths_, device_name_);
        if (!built) {
            current_url_.clear();
            qr_ = CachedQrCode{};
            return;
        }
        std::size_t idx = 0;
        for (const auto& entry : built->manifest.entries) {
            if (entry.is_dir) {
                continue;
            }
            if (idx >= built->file_paths.size()) {
                break;
            }
            auto src = PathFileSource::Open(built->file_paths[idx]);
            if (src.has_value()) {
                cfg.items.push_back(WebShareItem{
                    .relative_path = entry.relative_path,
                    .size = entry.size,
                    .source = std::make_unique<PathFileSource>(std::move(*src)),
                });
                ++shared_file_count_;
                shared_total_bytes_ += entry.size;
            }
            ++idx;
        }
        if (cfg.items.empty()) {
            current_url_.clear();
            qr_ = CachedQrCode{};
            return;
        }
    }

    if (!server_.Start(std::move(cfg))) {
        current_url_.clear();
        lan_url_.clear();
        qr_ = CachedQrCode{};
        return;
    }
    const auto st = server_.Status();
    if (share_online_ && st.running) {
        tunnel_.Start(st.port, data_dir_, on_status_wake_);
    }
    RebuildQr();
}

void WebShareDialog::RebuildQr() {
    if (entries_.empty()) {
        return;
    }
    const auto st = server_.Status();
    if (!st.running) {
        current_url_.clear();
        lan_url_.clear();
        qr_ = CachedQrCode{};
        return;
    }
    const std::size_t idx = std::min(iface_dropdown_.selected_index, entries_.size() - 1U);
    lan_url_ = server_.BuildUrl(entries_[idx].ip.ToString());
    const auto tst = tunnel_.Status();
    if (share_online_ && tst.state == TunnelState::Ready && !tst.public_origin.empty()) {
        cached_public_origin_ = tst.public_origin;
        current_url_ = server_.BuildPublicUrl(tst.public_origin);
    } else {
        cached_public_origin_.clear();
        current_url_ = lan_url_;
    }
    qr_.Build(current_url_);
}

void WebShareDialog::Render(SkCanvas* canvas, float w, float h, const SkFont& font_body,
                            const SkFont& font_small, const SkFont& font_header,
                            const ThemePalette& palette) {
    canvas->clear(ToSkColor(palette.bg_surface));

    const UiRect body = ComputeDialogBodyRect(w, h);
    float y = body.y + 2.0F;

    const float half_w = (body.w - 6.0F) * 0.5F;
    tab_send_rect_ = SkRect::MakeXYWH(body.x, y, half_w, 28.0F);
    tab_recv_rect_ = SkRect::MakeXYWH(body.x + half_w + 6.0F, y, half_w, 28.0F);
    DrawToolbarButton(canvas, tab_send_rect_, "Share Files", font_body, palette,
                      tab_send_rect_.contains(mouse_x_, mouse_y_), false, true,
                      mode_ == WebShareMode::Send, false);
    DrawToolbarButton(canvas, tab_recv_rect_, "Receive Files", font_body, palette,
                      tab_recv_rect_.contains(mouse_x_, mouse_y_), false, true,
                      mode_ == WebShareMode::Receive, false);
    y += 36.0F;

    if (mode_ == WebShareMode::Send) {
        pick_files_rect_ = SkRect::MakeXYWH(body.x, y, half_w, 28.0F);
        pick_folder_rect_ = SkRect::MakeXYWH(body.x + half_w + 6.0F, y, half_w, 28.0F);
        DrawToolbarButton(canvas, pick_files_rect_, "Choose Files...", font_body, palette,
                          pick_files_rect_.contains(mouse_x_, mouse_y_), false, true, false, false);
        DrawToolbarButton(canvas, pick_folder_rect_, "Choose Folder...", font_body, palette,
                          pick_folder_rect_.contains(mouse_x_, mouse_y_), false, true, false,
                          false);
        y += 34.0F;
        const std::string summary =
            shared_file_count_ == 0U
                ? "No files selected"
                : std::format("{}, {}", FormatCount(shared_file_count_, "file", "files"),
                              FormatBytes(shared_total_bytes_));
        DrawTextBox(canvas, summary, font_small, palette.text_secondary,
                    SkRect::MakeXYWH(body.x, y, body.w, 16.0F));
        y += 22.0F;
    } else {
        pick_files_rect_ = SkRect::MakeEmpty();
        pick_folder_rect_ = SkRect::MakeEmpty();
        const std::string folder_name =
            download_dir_.has_filename() ? PathToUtf8(download_dir_.filename())
                                         : PathToUtf8(download_dir_);
        DrawTextBox(canvas, std::format("Saves to {}", folder_name), font_small,
                    palette.text_secondary, SkRect::MakeXYWH(body.x, y, body.w, 16.0F));
        y += 22.0F;
    }

    iface_rect_ = SkRect::MakeXYWH(body.x, y, body.w, DialogMetrics::kInputH);
    const std::string_view iface_label =
        iface_dropdown_.selected_index < iface_dropdown_.options.size()
            ? std::string_view(iface_dropdown_.options[iface_dropdown_.selected_index])
            : std::string_view{};
    DrawDropdownTrigger(canvas, iface_rect_, iface_label, font_small, palette,
                        iface_rect_.contains(mouse_x_, mouse_y_), iface_dropdown_.open);
    y += DialogMetrics::kInputH + 8.0F;

    const auto st = server_.Status();
    const auto tst = tunnel_.Status();
    if (share_online_ && tst.state == TunnelState::Ready &&
        tst.public_origin != cached_public_origin_) {
        RebuildQr();
    }

    pin_check_rect_ = SkRect::MakeXYWH(body.x, y, 180.0F, 22.0F);
    DrawCheckbox(canvas, pin_check_rect_, require_pin_, "Require 4-digit PIN", font_small, palette);
    if (require_pin_ && st.running && !st.pin.empty()) {
        DrawTextBox(canvas, std::format("PIN: {}", st.pin), font_header, palette.accent_primary,
                    SkRect::MakeXYWH(body.x + 184.0F, y - 1.0F, body.w - 184.0F, 24.0F),
                    TextAlign::Right);
    }
    y += 26.0F;

    online_check_rect_ = SkRect::MakeXYWH(body.x, y, 220.0F, 22.0F);
    DrawCheckbox(canvas, online_check_rect_, share_online_, "Share online (HTTPS)", font_small,
                 palette);
    y += 26.0F;

    tunnel_action_rect_ = SkRect::MakeEmpty();
    if (share_online_) {
        if (tst.state == TunnelState::MissingBinary) {
            DrawTextBox(canvas, "Tunnel helper missing", font_small, palette.text_secondary,
                        SkRect::MakeXYWH(body.x, y + 4.0F, body.w - 156.0F, 18.0F));
            tunnel_action_rect_ = SkRect::MakeXYWH(body.x + body.w - 150.0F, y, 150.0F, 26.0F);
            DrawToolbarButton(canvas, tunnel_action_rect_, "Download helper", font_small,
                              palette, tunnel_action_rect_.contains(mouse_x_, mouse_y_), false,
                              true, true, false);
            y += 32.0F;
        } else if (tst.state == TunnelState::Downloading) {
            const std::string dl_msg =
                tst.download_total_bytes > 0U
                    ? std::format("Downloading helper... {} / {}",
                                  FormatBytes(tst.download_bytes),
                                  FormatBytes(tst.download_total_bytes))
                    : std::format("Downloading helper... {}",
                                  FormatBytes(tst.download_bytes));
            DrawTextBox(canvas, dl_msg, font_small, palette.accent_primary,
                        SkRect::MakeXYWH(body.x, y, body.w, 18.0F));
            y += 22.0F;
        } else if (tst.state == TunnelState::Starting) {
            DrawTextBox(canvas, "Starting HTTPS tunnel...", font_small,
                        palette.text_secondary, SkRect::MakeXYWH(body.x, y, body.w, 18.0F));
            y += 22.0F;
        } else if (tst.state == TunnelState::Ready) {
            DrawTextBox(canvas, "HTTPS tunnel active", font_small, palette.status_done,
                        SkRect::MakeXYWH(body.x, y, body.w, 18.0F));
            y += 22.0F;
        } else if (tst.state == TunnelState::Error) {
            const std::string err = tst.error_message.empty() ? "Tunnel error" : tst.error_message;
            DrawTextBox(canvas, err, font_small, palette.status_error,
                        SkRect::MakeXYWH(body.x, y + 4.0F, body.w - 76.0F, 18.0F));
            tunnel_action_rect_ = SkRect::MakeXYWH(body.x + body.w - 70.0F, y, 70.0F, 26.0F);
            DrawToolbarButton(canvas, tunnel_action_rect_, "Retry", font_small, palette,
                              tunnel_action_rect_.contains(mouse_x_, mouse_y_), false, true);
            y += 32.0F;
        }
    }

    const float footer_top = h - DialogMetrics::kFooterH - 60.0F;
    const float avail_h = std::max(120.0F, footer_top - y);
    const float card_sz = std::min(body.w - 20.0F, avail_h);
    const SkRect card_r =
        SkRect::MakeXYWH(body.x + (body.w - card_sz) * 0.5F, y, card_sz, card_sz);

    if (st.running && qr_.size > 0) {
        qr_.Draw(canvas, card_r, palette);
    } else {
        SkPaint card_p;
        card_p.setColor(ToSkColor(palette.bg_elevated));
        canvas->drawRRect(SkRRect::MakeRectXY(card_r, 6.0F, 6.0F), card_p);
        DrawTextBox(canvas, "No active share", font_body, palette.text_muted, card_r,
                    TextAlign::Center);
    }

    const float info_y = footer_top + 6.0F;
    if (st.running && !current_url_.empty()) {
        DrawTextBox(canvas, current_url_, font_small, palette.text_secondary,
                    SkRect::MakeXYWH(body.x, info_y, body.w, 16.0F), TextAlign::Center);
        if (share_online_ && !lan_url_.empty() && current_url_ != lan_url_) {
            DrawTextBox(canvas, std::format("LAN: {}", lan_url_), font_small, palette.text_muted,
                        SkRect::MakeXYWH(body.x, info_y + 17.0F, body.w, 15.0F),
                        TextAlign::Center);
        }
        const std::string stats =
            mode_ == WebShareMode::Send
                ? std::format("Served: {} ({})", FormatCount(st.files_served, "file", "files"),
                              FormatBytes(st.bytes_transferred))
                : std::format("Received: {} ({})", FormatCount(st.files_received, "file", "files"),
                              FormatBytes(st.bytes_transferred));
        DrawTextBox(canvas, stats, font_small, palette.accent_primary,
                    SkRect::MakeXYWH(body.x, info_y + 34.0F, body.w, 16.0F), TextAlign::Center);
    }

    DrawClassicDialogFooter(canvas, w, h, palette);
    const auto [primary_ui, cancel_ui] = ComputeDialogFooterButtons(w, h, 108.0F, 108.0F);
    copy_rect_ = ToSkRect(primary_ui);
    close_rect_ = ToSkRect(cancel_ui);

    DrawToolbarButton(canvas, copy_rect_, copied_feedback_ ? "Copied" : "Copy link", font_body,
                      palette, copy_rect_.contains(mouse_x_, mouse_y_), false, st.running, true,
                      false);
    DrawToolbarButton(canvas, close_rect_, "Close", font_body, palette,
                      close_rect_.contains(mouse_x_, mouse_y_), false, true, false, false);

    if (iface_dropdown_.open) {
        LayoutDropdownPopup(iface_dropdown_,
                            UiRect{iface_rect_.left(), iface_rect_.top(), iface_rect_.width(),
                                   iface_rect_.height()},
                            w, h);
        DrawDropdownPopup(canvas, iface_dropdown_, mouse_x_, mouse_y_, font_small, palette);
    }
}

void WebShareDialog::OnMouseMove(float x, float y) {
    mouse_x_ = x;
    mouse_y_ = y;
}

void WebShareDialog::OnMouseButton(bool down, float x, float y) {
    mouse_x_ = x;
    mouse_y_ = y;
    if (down) {
        return;
    }
    if (iface_dropdown_.open) {
        if (auto hit = iface_dropdown_.HitTestItem(x, y); hit.has_value()) {
            iface_dropdown_.selected_index = *hit;
            copied_feedback_ = false;
            RebuildQr();
        }
        iface_dropdown_.Close();
        return;
    }
    if (tab_send_rect_.contains(x, y) && mode_ != WebShareMode::Send) {
        mode_ = WebShareMode::Send;
        RestartServer();
    } else if (tab_recv_rect_.contains(x, y) && mode_ != WebShareMode::Receive) {
        mode_ = WebShareMode::Receive;
        RestartServer();
    } else if (mode_ == WebShareMode::Send && pick_files_rect_.contains(x, y)) {
        if (on_pick_files_) {
            on_pick_files_([this](std::vector<std::filesystem::path> picked) {
                if (!picked.empty()) {
                    shared_paths_ = std::move(picked);
                    RestartServer();
                }
            });
        }
    } else if (mode_ == WebShareMode::Send && pick_folder_rect_.contains(x, y)) {
        if (on_pick_folder_) {
            on_pick_folder_([this](std::optional<std::filesystem::path> folder) {
                if (folder.has_value()) {
                    shared_paths_ = {*folder};
                    RestartServer();
                }
            });
        }
    } else if (iface_rect_.contains(x, y)) {
        iface_dropdown_.open = true;
    } else if (pin_check_rect_.contains(x, y)) {
        require_pin_ = !require_pin_;
        RestartServer();
    } else if (online_check_rect_.contains(x, y)) {
        share_online_ = !share_online_;
        if (share_online_) {
            require_pin_ = true;
        }
        RestartServer();
    } else if (!tunnel_action_rect_.isEmpty() && tunnel_action_rect_.contains(x, y)) {
        const auto st = server_.Status();
        const auto tst = tunnel_.Status();
        if (st.running) {
            if (tst.state == TunnelState::MissingBinary) {
                tunnel_.DownloadBinaryAndStart(st.port, data_dir_, on_status_wake_);
            } else if (tst.state == TunnelState::Error) {
                tunnel_.Start(st.port, data_dir_, on_status_wake_);
            }
        }
    } else if (copy_rect_.contains(x, y) && server_.Status().running && !current_url_.empty()) {
        copied_feedback_ = true;
        if (on_copy_) {
            on_copy_(current_url_);
        }
    } else if (close_rect_.contains(x, y)) {
        Close();
        close_requested_ = true;
    }
}

bool WebShareDialog::OnKey(std::uint32_t vk, bool down) {
    if (!down) {
        return false;
    }
    if (vk == 0x1B) { // VK_ESCAPE
        if (iface_dropdown_.open) {
            iface_dropdown_.Close();
        } else {
            Close();
            close_requested_ = true;
        }
        return true;
    }
    return false;
}

} // namespace pigeon

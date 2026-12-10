#include "ui/dialogs/qr_code_dialog.hpp"

#include "trust/connect_uri.hpp"
#include "ui/widgets/widgets.hpp"

#include "include/core/SkPaint.h"
#include "include/core/SkRRect.h"

#include <algorithm>
#include <format>

namespace pigeon {

void QrCodeDialog::Open(std::vector<NetworkInterfaceInfo> interfaces, std::uint16_t tcp_port,
                        Fingerprint self_fp, std::string device_name,
                        std::function<void(std::string_view)> on_copy) {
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

    tcp_port_ = tcp_port;
    self_fp_ = self_fp;
    device_name_ = std::move(device_name);
    on_copy_ = std::move(on_copy);
    copied_feedback_ = false;
    close_requested_ = false;

    iface_dropdown_.Close();
    iface_dropdown_.options.clear();
    for (const auto& e : entries_) {
        iface_dropdown_.options.push_back(e.label);
    }
    iface_dropdown_.selected_index = 0U;
    RebuildQr();
}

void QrCodeDialog::RebuildQr() {
    if (entries_.empty()) {
        return;
    }
    const std::size_t idx = std::min(iface_dropdown_.selected_index, entries_.size() - 1U);
    current_uri_ =
        FormatConnectUri(Endpoint{entries_[idx].ip, tcp_port_}, self_fp_, device_name_);
    if (auto res = GenerateQrCode(current_uri_); res.has_value()) {
        qr_ = std::move(*res);
    } else {
        qr_ = QrCode{};
    }
}

void QrCodeDialog::Render(SkCanvas* canvas, float w, float h, const SkFont& font_body,
                          const SkFont& font_small, const SkFont& font_header,
                          const ThemePalette& palette) {
    canvas->clear(ToSkColor(palette.bg_surface));

    const UiRect body = ComputeDialogBodyRect(w, h);
    float y = body.y + 4.0F;

    DrawTextBox(canvas, device_name_, font_header, palette.text_primary,
                SkRect::MakeXYWH(body.x, y, body.w, 22.0F));
    y += 24.0F;

    DrawTextBox(canvas, std::format("Fingerprint: {}", ShortFingerprint(self_fp_)), font_small,
                palette.text_secondary, SkRect::MakeXYWH(body.x, y, body.w, 16.0F));
    y += 20.0F;

    iface_rect_ = SkRect::MakeXYWH(body.x, y, body.w, DialogMetrics::kInputH);
    const std::string_view iface_label =
        iface_dropdown_.selected_index < iface_dropdown_.options.size()
            ? std::string_view(iface_dropdown_.options[iface_dropdown_.selected_index])
            : std::string_view{};
    DrawDropdownTrigger(canvas, iface_rect_, iface_label, font_small, palette,
                        iface_rect_.contains(mouse_x_, mouse_y_), iface_dropdown_.open);
    y += DialogMetrics::kInputH + 14.0F;

    const float footer_top = h - DialogMetrics::kFooterH - 10.0F;
    const float avail_h = std::max(120.0F, footer_top - y);
    const float card_sz = std::min(body.w, avail_h);
    const SkRect card_r =
        SkRect::MakeXYWH(body.x + (body.w - card_sz) * 0.5F, y, card_sz, card_sz);

    SkPaint white_p;
    white_p.setColor(SK_ColorWHITE);
    canvas->drawRRect(SkRRect::MakeRectXY(card_r, 6.0F, 6.0F), white_p);

    if (qr_.size > 0) {
        const float quiet = 12.0F;
        const float inner = std::max(40.0F, card_sz - 2.0F * quiet);
        const int mod_px = std::max(1, static_cast<int>(inner) / qr_.size);
        const float qr_px = static_cast<float>(mod_px * qr_.size);
        const float ox = std::floor(card_r.centerX() - qr_px * 0.5F);
        const float oy = std::floor(card_r.centerY() - qr_px * 0.5F);

        SkPaint dark_p;
        dark_p.setAntiAlias(false);
        dark_p.setColor(SK_ColorBLACK);
        for (int my = 0; my < qr_.size; ++my) {
            for (int mx = 0; mx < qr_.size; ++mx) {
                if (qr_.At(mx, my)) {
                    canvas->drawRect(SkRect::MakeXYWH(ox + static_cast<float>(mx * mod_px),
                                                      oy + static_cast<float>(my * mod_px),
                                                      static_cast<float>(mod_px),
                                                      static_cast<float>(mod_px)),
                                     dark_p);
                }
            }
        }
    }

    DrawClassicDialogFooter(canvas, w, h, palette);
    const auto [primary_ui, cancel_ui] = ComputeDialogFooterButtons(w, h, 108.0F, 88.0F);
    copy_rect_ = ToSkRect(primary_ui);
    close_rect_ = ToSkRect(cancel_ui);

    DrawToolbarButton(canvas, copy_rect_, copied_feedback_ ? "Copied" : "Copy Link", font_body,
                      palette, copy_rect_.contains(mouse_x_, mouse_y_), false, true, true, false);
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

void QrCodeDialog::OnMouseMove(float x, float y) {
    mouse_x_ = x;
    mouse_y_ = y;
}

void QrCodeDialog::OnMouseButton(bool down, float x, float y) {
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
    if (iface_rect_.contains(x, y)) {
        iface_dropdown_.open = true;
    } else if (copy_rect_.contains(x, y)) {
        copied_feedback_ = true;
        if (on_copy_ && !current_uri_.empty()) {
            on_copy_(current_uri_);
        }
    } else if (close_rect_.contains(x, y)) {
        close_requested_ = true;
    }
}

bool QrCodeDialog::OnKey(std::uint32_t vk, bool down) {
    if (!down) {
        return false;
    }
    if (vk == 0x1B) { // VK_ESCAPE
        if (iface_dropdown_.open) {
            iface_dropdown_.Close();
        } else {
            close_requested_ = true;
        }
        return true;
    }
    return false;
}

} // namespace pigeon

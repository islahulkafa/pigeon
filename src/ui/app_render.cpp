#include "ui/app.hpp"

#include "ui/layout/table_model.hpp"
#include "ui/widgets/widgets.hpp"

#include "include/core/SkRRect.h"

#include <algorithm>
#include <array>
#include <format>

namespace pigeon {

namespace {

std::string_view StatusLabel(TransferStatus s) noexcept {
    switch (s) {
    case TransferStatus::PendingAccept:
        return "Waiting...";
    case TransferStatus::Transferring:
        return "Transferring";
    case TransferStatus::Completed:
        return "Completed";
    case TransferStatus::Declined:
        return "Declined";
    case TransferStatus::Cancelled:
        return "Cancelled";
    case TransferStatus::Paused:
        return "Paused";
    case TransferStatus::Failed:
    default:
        return "Failed";
    }
}

ColorRgba StatusColor(TransferStatus s, const ThemePalette& p) noexcept {
    switch (s) {
    case TransferStatus::Transferring:
        return p.status_active;
    case TransferStatus::Completed:
        return p.status_done;
    case TransferStatus::PendingAccept:
    case TransferStatus::Paused:
        return p.status_warning;
    case TransferStatus::Declined:
    case TransferStatus::Failed:
        return p.status_error;
    case TransferStatus::Cancelled:
    default:
        return p.status_idle;
    }
}

} // namespace

void PigeonApp::RenderFrame() {
    if (window_.IsMinimized() || !backend_.IsReady()) {
        return;
    }
    SkCanvas* canvas = backend_.BeginFrame();
    if (canvas == nullptr) {
        return;
    }

    const float dpi = std::max(1.0F, window_.DpiScale());
    const float logical_w = static_cast<float>(backend_.Width()) / dpi;
    const float logical_h = static_cast<float>(backend_.Height()) / dpi;

    canvas->save();
    canvas->scale(dpi, dpi);
    canvas->clear(ToSkColor(palette_.bg_surface));

    const SessionSnapshot empty_snap;
    const SessionSnapshot& snap = snapshot_ ? *snapshot_ : empty_snap;

    tooltip_zones_.clear();
    DrawMenuBar(canvas, menubar_rect_);
    DrawToolbar(canvas, toolbar_rect_, snap);
    if (sidebar_visible_) {
        DrawSidebar(canvas, sidebar_rect_, snap);
    }
    DrawMainTable(canvas, table_rect_, snap);
    if (inspector_open_) {
        DrawSplitHandle(canvas, split_rect_,
                        split_.dragging || split_rect_.contains(mouse_x_, mouse_y_), palette_);
        DrawInspector(canvas, inspector_rect_, snap);
    }
    DrawInspectorTabStrip(canvas, inspector_tab_strip_rect_);
    DrawStatusBar(canvas, statusbar_rect_, snap);

    if (drag_overlay_active_ && !drop_hover_row_.has_value()) {
        SkPaint scrim;
        scrim.setColor(ToSkColor(palette_.bg_canvas, 160));
        canvas->drawRect(SkRect::MakeWH(logical_w, logical_h), scrim);

        const float card_w = std::min(360.0F, logical_w - 48.0F);
        const float card_h = 112.0F;
        const SkRect card = SkRect::MakeXYWH((logical_w - card_w) * 0.5F,
                                             (logical_h - card_h) * 0.5F, card_w, card_h);
        SkPaint bg;
        bg.setColor(ToSkColor(palette_.bg_elevated));
        canvas->drawRRect(SkRRect::MakeRectXY(card, 4.0F, 4.0F), bg);
        SkPaint br;
        br.setStyle(SkPaint::kStroke_Style);
        br.setStrokeWidth(2.0F);
        br.setColor(ToSkColor(palette_.accent_primary));
        canvas->drawRRect(SkRRect::MakeRectXY(card, 4.0F, 4.0F), br);
        DrawIcon(canvas, IconId::Send,
                 SkRect::MakeXYWH(card.centerX() - 15.0F, card.top() + 20.0F, 30.0F, 30.0F),
                 palette_.accent_primary, 1.8F);
        DrawTextBox(canvas, drag_overlay_hint_, font_header_, palette_.text_primary,
                    SkRect::MakeXYWH(card.left() + 14.0F, card.top() + 62.0F, card.width() - 28.0F,
                                     26.0F),
                    TextAlign::Center);
    }

    if (context_menu_open_) {
        DrawContextMenu(canvas, context_menu_rect_, context_menu_items_, mouse_x_, mouse_y_,
                        font_body_, palette_, 1.0F);
    } else if (hovered_tooltip_.has_value() &&
               (std::chrono::steady_clock::now() - tooltip_hover_since_) >=
                   std::chrono::milliseconds(400)) {
        DrawTooltip(canvas, ToSkRect(hovered_tooltip_->rect), logical_w, logical_h,
                    hovered_tooltip_->text, font_small_, palette_, 1.0F);
    }

    canvas->restore();
    backend_.EndFrame();
}

void PigeonApp::DrawMenuBar(SkCanvas* canvas, SkRect area) {
    SkPaint bg;
    bg.setColor(ToSkColor(palette_.bg_surface));
    canvas->drawRect(area, bg);

    SkPaint sep;
    sep.setColor(ToSkColor(palette_.border_subtle));
    canvas->drawLine(area.left(), area.bottom() - 0.5F, area.right(), area.bottom() - 0.5F, sep);

    static constexpr std::array<std::string_view, 4> kMenus{"File", "View", "Devices", "Help"};
    menu_item_rects_.clear();
    float x = area.left() + 4.0F;
    for (std::size_t i = 0; i < kMenus.size(); ++i) {
        const float tw =
            font_body_.measureText(kMenus[i].data(), kMenus[i].size(), SkTextEncoding::kUTF8);
        const float w = std::ceil(tw) + 16.0F;
        const SkRect r = SkRect::MakeXYWH(x, area.top() + 1.0F, w, area.height() - 2.0F);
        menu_item_rects_.push_back(r);
        const bool active =
            (context_menu_open_ && open_menu_idx_.has_value() && *open_menu_idx_ == i);
        const bool hovered = r.contains(mouse_x_, mouse_y_);
        if (active || hovered) {
            SkPaint hl;
            hl.setColor(ToSkColor(active ? palette_.bg_selected : palette_.bg_elevated));
            canvas->drawRect(r, hl);
        }
        DrawTextBox(canvas, kMenus[i], font_body_,
                    active ? palette_.text_on_accent : palette_.text_primary, r, TextAlign::Center,
                    false);
        x += w + 2.0F;
    }
}

void PigeonApp::DrawToolbar(SkCanvas* canvas, SkRect area, const SessionSnapshot& snap) {
    SkPaint bg;
    bg.setColor(ToSkColor(palette_.bg_surface));
    canvas->drawRect(area, bg);

    const bool has_peer =
        (active_section_ == SidebarSection::Nearby) && selected_row_.has_value() &&
        (*selected_row_ < FilteredPeers(snap).size());
    const bool has_tx_row = (active_section_ == SidebarSection::Transfers) &&
                            selected_row_.has_value() && (*selected_row_ < snap.transfers.size());
    const bool has_active_tx =
        has_tx_row &&
        (snap.transfers[*selected_row_].status == TransferStatus::Transferring ||
         snap.transfers[*selected_row_].status == TransferStatus::PendingAccept ||
         snap.transfers[*selected_row_].status == TransferStatus::Paused);
    const bool can_pause_tx = has_tx_row && snap.transfers[*selected_row_].can_pause;
    const bool can_resume_tx = has_tx_row && snap.transfers[*selected_row_].can_resume;

    toolbar_buttons_ = {
        ToolbarButtonDef{IconId::Send, "Send Files...", {}, true, has_peer, palette_.text_on_accent},
        ToolbarButtonDef{IconId::Folder, "Send Folder...", {}, false, has_peer, palette_.icon_orange},
        ToolbarButtonDef{IconId::FileText, "Send Text / Clipboard... (Ctrl+T)", {}, false, has_peer,
                         palette_.icon_blue},
        ToolbarButtonDef{IconId::Plus, "Add Device by IP...", {}, false, true, palette_.icon_blue},
        ToolbarButtonDef{IconId::QrCode, "My QR Code...", {}, false, true, palette_.icon_blue},
        ToolbarButtonDef{IconId::Refresh, "Refresh Nearby Devices", {}, false, true,
                         palette_.icon_teal},
        ToolbarButtonDef{IconId::Shield, "Pair Selected Device", {}, false, has_peer,
                         palette_.icon_green},
        ToolbarButtonDef{can_resume_tx ? IconId::Play : IconId::Pause,
                         can_resume_tx ? "Resume Transfer"
                                       : (can_pause_tx ? "Pause Transfer"
                                                       : "Pause / Resume Transfer"),
                         {},
                         false,
                         can_pause_tx || can_resume_tx,
                         can_resume_tx ? palette_.icon_green : palette_.status_warning},
        ToolbarButtonDef{IconId::Close, "Cancel Transfer", {}, false, has_active_tx,
                         palette_.icon_red},
        ToolbarButtonDef{IconId::Settings, "Settings...", {}, false, true, palette_.text_secondary},
    };

    float x = area.left() + 8.0F;
    const float btn_sz = 32.0F;
    const float btn_y = area.centerY() - btn_sz * 0.5F;
    for (std::size_t i = 0; i < toolbar_buttons_.size(); ++i) {
        if (i == 3U || i == 9U) {
            SkPaint sep;
            sep.setColor(ToSkColor(palette_.border_subtle));
            canvas->drawLine(x + 3.0F, area.top() + 7.0F, x + 3.0F, area.bottom() - 7.0F, sep);
            x += 10.0F;
        }
        auto& btn = toolbar_buttons_[i];
        btn.rect = SkRect::MakeXYWH(x, btn_y, btn_sz, btn_sz);
        DrawIconButton(canvas, btn.rect, btn.icon, palette_, btn.rect.contains(mouse_x_, mouse_y_),
                       false, btn.enabled, btn.primary, -1.0F, btn.icon_color);
        tooltip_zones_.push_back(
            TooltipZone{UiRect{btn.rect.left(), btn.rect.top(), btn.rect.width(), btn.rect.height()},
                        btn.tooltip});
        x += btn_sz + 4.0F;
    }

    const float search_w = std::min(220.0F, std::max(120.0F, area.right() - x - 16.0F));
    search_rect_ = SkRect::MakeXYWH(area.right() - search_w - 8.0F, area.centerY() - 12.0F,
                                    search_w, 24.0F);
    DrawTextInput(canvas, search_rect_, search_input_, font_small_, palette_, cursor_visible_, true);

    SkPaint line;
    line.setColor(ToSkColor(palette_.border_subtle));
    canvas->drawLine(area.left(), area.bottom() - 0.5F, area.right(), area.bottom() - 0.5F, line);
}

void PigeonApp::DrawSidebar(SkCanvas* canvas, SkRect area, const SessionSnapshot& snap) {
    SkPaint bg;
    bg.setColor(ToSkColor(palette_.bg_sidebar));
    canvas->drawRect(area, bg);

    struct Item {
        SidebarSection sec;
        IconId icon;
        ColorRgba color;
        std::string label;
    };
    const std::array<Item, 4> items = {{
        {SidebarSection::Nearby, IconId::Devices, palette_.icon_blue,
         std::format("Nearby ({})", snap.peers.size())},
        {SidebarSection::Transfers, IconId::Transfer, palette_.icon_green,
         std::format("Transfers ({})", snap.transfers.size())},
        {SidebarSection::History, IconId::History, palette_.icon_teal,
         std::format("History ({})", snap.history.size())},
        {SidebarSection::Trusted, IconId::Shield, palette_.icon_orange,
         std::format("Trusted ({})", snap.trusted_devices.size())},
    }};

    sidebar_item_rects_.clear();
    float y = area.top() + 8.0F;
    for (const auto& it : items) {
        const SkRect row = SkRect::MakeXYWH(area.left() + 6.0F, y, area.width() - 12.0F, 32.0F);
        sidebar_item_rects_.push_back(row);
        const bool active = (active_section_ == it.sec);
        const bool hovered = row.contains(mouse_x_, mouse_y_);
        if (active || hovered) {
            SkPaint hl;
            hl.setColor(ToSkColor(active ? palette_.bg_selected : palette_.bg_elevated));
            canvas->drawRRect(SkRRect::MakeRectXY(row, 3.0F, 3.0F), hl);
        }
        DrawIcon(canvas, it.icon, SkRect::MakeXYWH(row.left() + 8.0F, row.centerY() - 9.5F, 19.0F, 19.0F),
                 active ? palette_.text_on_accent : it.color, 1.75F);
        DrawTextBox(canvas, it.label, font_body_,
                    active ? palette_.text_on_accent : palette_.text_primary,
                    SkRect::MakeLTRB(row.left() + 34.0F, row.top(), row.right() - 8.0F, row.bottom()));
        y += 35.0F;
    }

    SkPaint border;
    border.setColor(ToSkColor(palette_.border_subtle));
    canvas->drawLine(area.right() - 0.5F, area.top(), area.right() - 0.5F, area.bottom(), border);
}

void PigeonApp::DrawMainTable(SkCanvas* canvas, SkRect area, const SessionSnapshot& snap) {
    SkPaint bg;
    bg.setColor(ToSkColor(palette_.bg_canvas));
    canvas->drawRect(area, bg);

    constexpr float kHeaderH = 26.0F;
    constexpr float kRowH = 28.0F;

    const SkRect header_r = SkRect::MakeXYWH(area.left(), area.top(), area.width(), kHeaderH);
    SkPaint hbg;
    hbg.setColor(ToSkColor(palette_.bg_surface));
    canvas->drawRect(header_r, hbg);

    static constexpr std::array<float, 6> kWeights{2.4F, 1.1F, 1.6F, 1.2F, 1.8F, 1.2F};
    static constexpr std::array<float, 6> kMins{120.0F, 68.0F, 100.0F, 72.0F, 110.0F, 76.0F};
    const auto col_w = ComputeProportionWidths(area.width(), kWeights, kMins);

    std::array<std::string_view, 6> headers{};
    if (active_section_ == SidebarSection::Nearby) {
        headers = {"Device Name", "Platform", "Address", "Trust", "Fingerprint", "State"};
    } else if (active_section_ == SidebarSection::Transfers) {
        headers = {"Peer", "Direction", "Current File", "Size", "Progress", "Status"};
    } else if (active_section_ == SidebarSection::History) {
        headers = {"Peer", "Direction", "Files", "Size", "Status", "Notes"};
    } else {
        headers = {"Device Name", "Fingerprint", "Paired", "Auto-Accept", "Status", ""};
    }

    float cx = area.left();
    SkPaint div_paint;
    div_paint.setColor(ToSkColor(palette_.border_subtle));
    for (std::size_t i = 0; i < 6U; ++i) {
        DrawTextBox(canvas, headers[i], font_small_, palette_.text_secondary,
                    SkRect::MakeXYWH(cx + 8.0F, header_r.top(), col_w[i] - 12.0F, kHeaderH));
        cx += col_w[i];
        if (i < 5U) {
            canvas->drawLine(cx, header_r.top() + 4.0F, cx, header_r.bottom() - 4.0F, div_paint);
        }
    }
    canvas->drawLine(area.left(), header_r.bottom() - 0.5F, area.right(), header_r.bottom() - 0.5F,
                     div_paint);

    const SkRect body_r =
        SkRect::MakeLTRB(area.left(), header_r.bottom(), area.right(), area.bottom());

    std::size_t total_rows = 0;
    const auto peers = FilteredPeers(snap);
    if (active_section_ == SidebarSection::Nearby) {
        total_rows = peers.size();
    } else if (active_section_ == SidebarSection::Transfers) {
        total_rows = snap.transfers.size();
    } else if (active_section_ == SidebarSection::History) {
        total_rows = snap.history.size();
    } else {
        total_rows = snap.trusted_devices.size();
    }

    table_scroll_.SetBounds(static_cast<float>(total_rows) * kRowH, body_r.height());

    if (total_rows == 0U) {
        const std::string_view empty_msg =
            active_section_ == SidebarSection::Nearby
                ? "Listening for nearby Pigeon devices on LAN... (or click + to add by IP)"
                : (active_section_ == SidebarSection::Transfers
                       ? "No active transfers. Select a nearby device or drop files on a device row."
                       : (active_section_ == SidebarSection::History
                              ? "No completed transfers yet."
                              : "No paired devices yet. Pair a device to skip accept prompts."));
        DrawTextBox(canvas, empty_msg, font_body_, palette_.text_muted, body_r, TextAlign::Center);
        return;
    }

    canvas->save();
    canvas->clipRect(body_r);

    const auto vis =
        ComputeVisibleRows(total_rows, kRowH, table_scroll_.offset_y, body_r.height());
    for (std::size_t r = vis.first; r < vis.last_exclusive; ++r) {
        const float y = body_r.top() + vis.first_row_y + static_cast<float>(r - vis.first) * kRowH;
        const SkRect row_r = SkRect::MakeXYWH(body_r.left(), y, body_r.width(), kRowH);

        const bool selected = selected_row_.has_value() && *selected_row_ == r;
        const bool drop_target =
            drag_overlay_active_ && active_section_ == SidebarSection::Nearby &&
            drop_hover_row_.has_value() && *drop_hover_row_ == r;
        if (drop_target) {
            SkPaint hl;
            hl.setColor(ToSkColor(palette_.accent_primary, 180));
            canvas->drawRect(row_r, hl);
        } else if (selected) {
            SkPaint hl;
            hl.setColor(ToSkColor(palette_.bg_selected));
            canvas->drawRect(row_r, hl);
        } else if (r % 2U == 1U) {
            SkPaint alt;
            alt.setColor(ToSkColor(palette_.bg_surface, 90));
            canvas->drawRect(row_r, alt);
        }

        const ColorRgba fg = (selected || drop_target) ? palette_.text_on_accent
                                                       : palette_.text_primary;
        const ColorRgba sub_fg = (selected || drop_target) ? palette_.text_on_accent
                                                           : palette_.text_secondary;

        float x = row_r.left();
        auto cell = [&](std::size_t col) {
            const SkRect cr = SkRect::MakeXYWH(x + 8.0F, y, col_w[col] - 12.0F, kRowH);
            x += col_w[col];
            return cr;
        };

        if (active_section_ == SidebarSection::Nearby) {
            const auto& p = *peers[r];
            DrawTextBox(canvas, p.device_name, font_body_, fg, cell(0));
            DrawTextBox(canvas, PlatformName(p.platform), font_small_, sub_fg, cell(1));
            DrawTextBox(canvas, p.endpoint.ToString(), font_small_, sub_fg, cell(2));
            DrawTextBox(canvas, p.trusted ? "Paired" : "Untrusted", font_small_,
                        p.trusted ? palette_.status_active : sub_fg, cell(3));
            DrawTextBox(canvas, ShortFingerprint(p.fingerprint), font_small_, sub_fg, cell(4));
            DrawTextBox(canvas, drop_target ? "Drop to send" : (p.manual ? "Manual" : "Online"),
                        font_small_, drop_target ? fg : palette_.status_done, cell(5));
        } else if (active_section_ == SidebarSection::Transfers) {
            const auto& t = snap.transfers[r];
            DrawTextBox(canvas, t.peer_name, font_body_, fg, cell(0));
            DrawTextBox(canvas, t.direction == TransferDirection::Send ? "Send" : "Receive",
                        font_small_, sub_fg, cell(1));
            DrawTextBox(canvas,
                        t.current_file.empty() ? std::format("{} files", t.file_count)
                                               : t.current_file,
                        font_small_, sub_fg, cell(2));
            DrawTextBox(canvas, FormatBytes(t.total_bytes), font_small_, sub_fg, cell(3));
            const SkRect prog_r = cell(4);
            const double pct =
                t.total_bytes > 0U
                    ? static_cast<double>(t.bytes_transferred) / static_cast<double>(t.total_bytes)
                    : (t.status == TransferStatus::Completed ? 1.0 : 0.0);
            DrawProgressBar(canvas,
                            SkRect::MakeXYWH(prog_r.left(), prog_r.centerY() - 7.5F, prog_r.width(),
                                             15.0F),
                            pct, StatusColor(t.status, palette_), font_small_, palette_, true);
            std::string status_text;
            if (t.status == TransferStatus::Transferring && t.retry_attempt > 0U) {
                status_text = std::format("Reconnecting ({}/3)", t.retry_attempt);
            } else if (t.status == TransferStatus::Transferring) {
                const std::string eta = FormatEta(t.eta_seconds);
                status_text = eta.empty() ? FormatSpeed(t.speed_bps)
                                          : std::format("{}, {}", FormatSpeed(t.speed_bps), eta);
            } else {
                status_text = StatusLabel(t.status);
            }
            DrawTextBox(canvas, status_text, font_small_,
                        selected ? fg : StatusColor(t.status, palette_), cell(5));
        } else if (active_section_ == SidebarSection::History) {
            const auto& h = snap.history[r];
            DrawTextBox(canvas, h.peer_name, font_body_, fg, cell(0));
            DrawTextBox(canvas, h.direction == TransferDirection::Send ? "Send" : "Receive",
                        font_small_, sub_fg, cell(1));
            DrawTextBox(canvas, std::format("{}", h.file_count), font_small_, sub_fg, cell(2));
            DrawTextBox(canvas, FormatBytes(h.total_bytes), font_small_, sub_fg, cell(3));
            DrawTextBox(canvas, StatusLabel(h.status), font_small_,
                        selected ? fg : StatusColor(h.status, palette_), cell(4));
            DrawTextBox(canvas, h.error_message.empty() ? h.summary : h.error_message, font_small_,
                        sub_fg, cell(5));
        } else {
            const auto& d = snap.trusted_devices[r];
            DrawTextBox(canvas, d.display_name, font_body_, fg, cell(0));
            DrawTextBox(canvas, FingerprintToHex(d.fingerprint), font_small_, sub_fg, cell(1));
            DrawTextBox(canvas, "Trusted", font_small_, palette_.status_active, cell(2));
            DrawTextBox(canvas, settings_.auto_accept_trusted ? "Enabled" : "Prompt", font_small_,
                        sub_fg, cell(3));
            DrawTextBox(canvas, "Right-click to revoke", font_small_, sub_fg, cell(4));
            (void)cell(5);
        }
    }

    canvas->restore();
}

void PigeonApp::DrawInspector(SkCanvas* canvas, SkRect area, const SessionSnapshot& snap) {
    SkPaint bg;
    bg.setColor(ToSkColor(palette_.bg_surface));
    canvas->drawRect(area, bg);

    canvas->save();
    canvas->clipRect(area);
    const float pad = 10.0F;
    float y = area.top() + pad;

    if (active_inspector_tab_ == InspectorTab::Details) {
        if (active_section_ == SidebarSection::Nearby && selected_row_.has_value()) {
            const auto peers = FilteredPeers(snap);
            if (*selected_row_ < peers.size()) {
                const auto& p = *peers[*selected_row_];
                DrawTextBox(canvas, std::format("Device: {} ({})", p.device_name, PlatformName(p.platform)),
                            font_header_, palette_.text_primary,
                            SkRect::MakeXYWH(area.left() + pad, y, area.width() - 2 * pad, 20.0F));
                y += 24.0F;
                DrawTextBox(canvas, std::format("Address: {}", p.endpoint.ToString()), font_small_,
                            palette_.text_secondary,
                            SkRect::MakeXYWH(area.left() + pad, y, area.width() - 2 * pad, 18.0F));
                y += 20.0F;
                DrawTextBox(canvas, std::format("Fingerprint: {}", FingerprintToHex(p.fingerprint)),
                            font_small_, palette_.text_secondary,
                            SkRect::MakeXYWH(area.left() + pad, y, area.width() - 2 * pad, 18.0F));
                y += 20.0F;
                DrawTextBox(canvas,
                            p.trusted ? "Trust: Paired (auto-accept enabled)"
                                      : "Trust: Untrusted (confirmation prompt required)",
                            font_small_, palette_.text_secondary,
                            SkRect::MakeXYWH(area.left() + pad, y, area.width() - 2 * pad, 18.0F));
                canvas->restore();
                return;
            }
        }
        if (active_section_ == SidebarSection::Transfers && selected_row_.has_value() &&
            *selected_row_ < snap.transfers.size()) {
            const auto& t = snap.transfers[*selected_row_];
            DrawTextBox(canvas,
                        std::format("{} with {} - {}",
                                    t.direction == TransferDirection::Send ? "Send" : "Receive",
                                    t.peer_name, StatusLabel(t.status)),
                        font_header_, palette_.text_primary,
                        SkRect::MakeXYWH(area.left() + pad, y, area.width() - 2 * pad, 20.0F));
            y += 24.0F;
            const std::string eta = FormatEta(t.eta_seconds);
            const std::string speed_line =
                t.retry_attempt > 0U
                    ? std::format("Transferred: {} / {} (Reconnecting {}/3)",
                                  FormatBytes(t.bytes_transferred), FormatBytes(t.total_bytes),
                                  t.retry_attempt)
                    : (eta.empty()
                           ? std::format("Transferred: {} / {} ({})",
                                         FormatBytes(t.bytes_transferred),
                                         FormatBytes(t.total_bytes), FormatSpeed(t.speed_bps))
                           : std::format("Transferred: {} / {} ({}, {})",
                                         FormatBytes(t.bytes_transferred),
                                         FormatBytes(t.total_bytes), FormatSpeed(t.speed_bps),
                                         eta));
            DrawTextBox(canvas, speed_line, font_small_, palette_.text_secondary,
                        SkRect::MakeXYWH(area.left() + pad, y, area.width() - 2 * pad, 18.0F));
            y += 20.0F;
            if (!t.error_message.empty()) {
                DrawTextBox(canvas, std::format("Error: {}", t.error_message), font_small_,
                            palette_.status_error,
                            SkRect::MakeXYWH(area.left() + pad, y, area.width() - 2 * pad, 18.0F));
            } else if (t.is_text && !t.text_content.empty()) {
                DrawTextBox(canvas, std::format("Text: {}", t.text_content), font_small_,
                            palette_.text_primary,
                            SkRect::MakeXYWH(area.left() + pad, y, area.width() - 2 * pad, 18.0F));
            }
            canvas->restore();
            return;
        }
        if (active_section_ == SidebarSection::History && selected_row_.has_value() &&
            *selected_row_ < snap.history.size()) {
            const auto& h = snap.history[*selected_row_];
            DrawTextBox(canvas,
                        std::format("{} with {} - {}",
                                    h.direction == TransferDirection::Send ? "Sent" : "Received",
                                    h.peer_name, StatusLabel(h.status)),
                        font_header_, palette_.text_primary,
                        SkRect::MakeXYWH(area.left() + pad, y, area.width() - 2 * pad, 20.0F));
            y += 24.0F;
            if (h.is_text) {
                DrawTextBox(canvas, std::format("Text: {}", h.text_content), font_small_,
                            palette_.text_secondary,
                            SkRect::MakeXYWH(area.left() + pad, y, area.width() - 2 * pad, 18.0F));
            } else if (!h.primary_path.empty()) {
                DrawTextBox(canvas, std::format("Path: {}", h.primary_path), font_small_,
                            palette_.text_secondary,
                            SkRect::MakeXYWH(area.left() + pad, y, area.width() - 2 * pad, 18.0F));
            }
            canvas->restore();
            return;
        }
        DrawTextBox(canvas,
                    std::format("This device: {}  |  Port {}  |  Fingerprint {}",
                                snap.device_name, snap.tcp_port,
                                ShortFingerprint(snap.self_fingerprint)),
                    font_body_, palette_.text_secondary,
                    SkRect::MakeXYWH(area.left() + pad, y, area.width() - 2 * pad, 20.0F));
    } else if (active_inspector_tab_ == InspectorTab::Files) {
        if (active_section_ == SidebarSection::Transfers && selected_row_.has_value() &&
            *selected_row_ < snap.transfers.size()) {
            const auto& t = snap.transfers[*selected_row_];
            for (const auto& f : t.files) {
                if (y + 18.0F > area.bottom() - 4.0F) {
                    break;
                }
                DrawTextBox(canvas, f.relative_path, font_small_, palette_.text_primary,
                            SkRect::MakeXYWH(area.left() + pad, y, area.width() - 120.0F, 18.0F));
                DrawTextBox(canvas, f.is_dir ? "<dir>" : FormatBytes(f.size), font_small_,
                            palette_.text_secondary,
                            SkRect::MakeXYWH(area.right() - 104.0F, y, 94.0F, 18.0F),
                            TextAlign::Right);
                y += 19.0F;
            }
        } else {
            DrawTextBox(canvas, "Select a transfer to inspect its files.", font_small_,
                        palette_.text_muted,
                        SkRect::MakeXYWH(area.left() + pad, y, area.width() - 2 * pad, 18.0F));
        }
    } else {
        // Log tab: newest first
        for (auto it = snap.logs.rbegin(); it != snap.logs.rend(); ++it) {
            if (y + 18.0F > area.bottom() - 4.0F) {
                break;
            }
            const ColorRgba col = it->level == LogLevel::Error
                                      ? palette_.status_error
                                      : (it->level == LogLevel::Warning ? palette_.status_warning
                                                                        : palette_.text_secondary);
            DrawTextBox(canvas, it->message, font_small_, col,
                        SkRect::MakeXYWH(area.left() + pad, y, area.width() - 2 * pad, 18.0F));
            y += 18.0F;
        }
    }

    canvas->restore();
}

void PigeonApp::DrawInspectorTabStrip(SkCanvas* canvas, SkRect area) {
    SkPaint bg;
    bg.setColor(ToSkColor(palette_.bg_canvas));
    canvas->drawRect(area, bg);

    SkPaint top_line;
    top_line.setColor(ToSkColor(palette_.border_strong));
    canvas->drawLine(area.left(), area.top(), area.right(), area.top(), top_line);

    struct TabDef {
        InspectorTab tab;
        std::string_view label;
        IconId icon;
        ColorRgba color;
    };
    const std::array<TabDef, 3> tabs = {{
        {InspectorTab::Details, "Details", IconId::Info, palette_.icon_blue},
        {InspectorTab::Files, "Files", IconId::FileText, palette_.icon_orange},
        {InspectorTab::Log, "Log", IconId::History, palette_.icon_teal},
    }};

    inspector_tab_rects_.clear();
    float x = area.left();
    for (const auto& td : tabs) {
        const SkRect r = SkRect::MakeXYWH(x, area.top(), 92.0F, area.height());
        inspector_tab_rects_.push_back(r);
        DrawClassicTabButton(canvas, r, td.label, td.icon, td.color, font_small_, palette_,
                             inspector_open_ && active_inspector_tab_ == td.tab,
                             r.contains(mouse_x_, mouse_y_), true);
        x += 92.0F;
    }
}

void PigeonApp::DrawStatusBar(SkCanvas* canvas, SkRect area, const SessionSnapshot& snap) {
    SkPaint bg;
    bg.setColor(ToSkColor(palette_.bg_surface));
    canvas->drawRect(area, bg);

    SkPaint line;
    line.setColor(ToSkColor(palette_.border_subtle));
    canvas->drawLine(area.left(), area.top(), area.right(), area.top(), line);

    const std::string left = std::format("{}  |  Port {}  |  Nearby: {}  |  Transfers: {}",
                                         snap.device_name, snap.tcp_port, snap.peers.size(),
                                         snap.transfers.size());
    DrawTextBox(canvas, left, font_small_, palette_.text_secondary,
                SkRect::MakeLTRB(area.left() + 10.0F, area.top(), area.right() - 150.0F,
                                 area.bottom()));

    discoverable_badge_rect_ =
        SkRect::MakeLTRB(area.right() - 140.0F, area.top() + 2.0F, area.right() - 8.0F,
                         area.bottom() - 2.0F);
    const std::string_view badge = snap.discoverable ? "Discoverable: On" : "Discoverable: Off";
    DrawTextBox(canvas, badge, font_small_,
                snap.discoverable ? palette_.status_active : palette_.text_muted,
                discoverable_badge_rect_, TextAlign::Right);
}

} // namespace pigeon

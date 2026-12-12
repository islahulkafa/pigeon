#include "ui/app.hpp"

#include "protocol/message_codec.hpp"

#include <algorithm>

namespace pigeon {

namespace {

enum MenuCmd {
    kCmdSendFiles = 1,
    kCmdSendFolder,
    kCmdSendText,
    kCmdAddByIp,
    kCmdRefresh,
    kCmdPair,
    kCmdSettings,
    kCmdToggleSidebar,
    kCmdToggleInspector,
    kCmdThemeSystem,
    kCmdThemeDark,
    kCmdThemeLight,
    kCmdAbout,
    kCmdExit,
    kCmdRevokeTrust,
    kCmdClearHistory,
    kCmdOpenFile,
    kCmdRevealInExplorer,
    kCmdCopyText,
    kCmdOpenUrl,
    kCmdRetryTransfer,
    kCmdPauseTransfer,
    kCmdResumeTransfer,
    kCmdCancelTransfer,
    kCmdShowQr,
    kCmdWebShare,
};

} // namespace

std::optional<std::size_t> PigeonApp::HitTestTableRow(float lx, float ly) const noexcept {
    constexpr float kHeaderH = 26.0F;
    constexpr float kRowH = 28.0F;
    const SkRect body =
        SkRect::MakeLTRB(table_rect_.left(), table_rect_.top() + kHeaderH, table_rect_.right(),
                         table_rect_.bottom());
    if (!body.contains(lx, ly)) {
        return std::nullopt;
    }
    const float rel_y = (ly - body.top()) + table_scroll_.offset_y;
    if (rel_y < 0.0F) {
        return std::nullopt;
    }
    const auto idx = static_cast<std::size_t>(rel_y / kRowH);
    if (!snapshot_) {
        return std::nullopt;
    }
    std::size_t count = 0;
    if (active_section_ == SidebarSection::Nearby) {
        count = FilteredPeers(*snapshot_).size();
    } else if (active_section_ == SidebarSection::Transfers) {
        count = snapshot_->transfers.size();
    } else if (active_section_ == SidebarSection::History) {
        count = snapshot_->history.size();
    } else {
        count = snapshot_->trusted_devices.size();
    }
    if (idx >= count) {
        return std::nullopt;
    }
    return idx;
}

void PigeonApp::OnMouseMove(float phys_x, float phys_y) {
    const float dpi = std::max(1.0F, window_.DpiScale());
    mouse_x_ = phys_x / dpi;
    mouse_y_ = phys_y / dpi;

    if (split_.dragging) {
        const float avail = table_rect_.height() + inspector_rect_.height();
        split_.UpdateDrag(mouse_y_, avail);
        RebuildLayout();
    }

    if (context_menu_open_ && open_menu_idx_.has_value()) {
        for (std::size_t i = 0; i < menu_item_rects_.size(); ++i) {
            if (menu_item_rects_[i].contains(mouse_x_, mouse_y_) && *open_menu_idx_ != i) {
                OpenMenuDropdown(i);
                break;
            }
        }
    }

    std::optional<TooltipZone> next_tip;
    if (!context_menu_open_ && !split_.dragging) {
        for (auto it = tooltip_zones_.rbegin(); it != tooltip_zones_.rend(); ++it) {
            if (it->rect.Contains(mouse_x_, mouse_y_)) {
                next_tip = *it;
                break;
            }
        }
    }
    const bool same_tip = next_tip.has_value() && hovered_tooltip_.has_value() &&
                          next_tip->text == hovered_tooltip_->text &&
                          next_tip->rect.x == hovered_tooltip_->rect.x &&
                          next_tip->rect.y == hovered_tooltip_->rect.y;
    if (!same_tip) {
        hovered_tooltip_ = std::move(next_tip);
        if (hovered_tooltip_.has_value()) {
            tooltip_hover_since_ = std::chrono::steady_clock::now();
            window_.ScheduleHoverTimer(420);
        } else {
            window_.CancelHoverTimer();
        }
    }

    if (inspector_open_ && (split_.dragging || split_rect_.contains(mouse_x_, mouse_y_))) {
        window_.SetCursorShape(CursorShape::SizeNS);
    } else if (search_rect_.contains(mouse_x_, mouse_y_)) {
        window_.SetCursorShape(CursorShape::IBeam);
    } else {
        window_.SetCursorShape(CursorShape::Arrow);
    }

    std::uint64_t hover_id = 0;
    for (std::size_t i = 0; i < menu_item_rects_.size(); ++i) {
        if (menu_item_rects_[i].contains(mouse_x_, mouse_y_)) {
            hover_id = 0x10000ULL | i;
            break;
        }
    }
    if (hover_id == 0U) {
        for (std::size_t i = 0; i < toolbar_buttons_.size(); ++i) {
            if (toolbar_buttons_[i].rect.contains(mouse_x_, mouse_y_)) {
                hover_id = 0x20000ULL | i;
                break;
            }
        }
    }
    if (hover_id == 0U) {
        for (std::size_t i = 0; i < sidebar_item_rects_.size(); ++i) {
            if (sidebar_item_rects_[i].contains(mouse_x_, mouse_y_)) {
                hover_id = 0x30000ULL | i;
                break;
            }
        }
    }
    if (hover_id == 0U) {
        for (std::size_t i = 0; i < inspector_tab_rects_.size(); ++i) {
            if (inspector_tab_rects_[i].contains(mouse_x_, mouse_y_)) {
                hover_id = 0x40000ULL | i;
                break;
            }
        }
    }
    if (hover_id == 0U && inspector_open_ && split_rect_.contains(mouse_x_, mouse_y_)) {
        hover_id = 0x50000ULL;
    }

    static std::uint64_t last_hover_id = 0;
    if (split_.dragging || context_menu_open_ || !same_tip || hover_id != last_hover_id) {
        last_hover_id = hover_id;
        window_.RequestRedraw();
    }
}

void PigeonApp::OnMouseButton(MouseButton btn, bool down, float phys_x, float phys_y, bool ctrl,
                              bool shift) {
    const float dpi = std::max(1.0F, window_.DpiScale());
    mouse_x_ = phys_x / dpi;
    mouse_y_ = phys_y / dpi;

    if (down) {
        hovered_tooltip_.reset();
        window_.CancelHoverTimer();
    }

    if (!down && split_.dragging) {
        split_.EndDrag();
        SaveUiStateNow();
        window_.RequestRedraw();
        return;
    }

    if (context_menu_open_) {
        if (!down) {
            if (context_menu_rect_.contains(mouse_x_, mouse_y_)) {
                for (const auto& item : context_menu_items_) {
                    if (!item.is_separator && item.rect.contains(mouse_x_, mouse_y_)) {
                        const int cmd = item.action;
                        context_menu_open_ = false;
                        open_menu_idx_.reset();
                        ExecuteMenuCommand(cmd);
                        window_.RequestRedraw();
                        return;
                    }
                }
            }
            context_menu_open_ = false;
            open_menu_idx_.reset();
            window_.RequestRedraw();
        }
        return;
    }

    if (down && btn == MouseButton::Left) {
        if (inspector_open_ && split_rect_.contains(mouse_x_, mouse_y_)) {
            split_.BeginDrag(mouse_y_);
            return;
        }
        if (search_rect_.contains(mouse_x_, mouse_y_)) {
            search_input_.Focus(false);
            UpdateCursorBlinkTimer();
            window_.RequestRedraw();
            return;
        }
        search_input_.Blur();
        UpdateCursorBlinkTimer();
    }

    if (down) {
        return;
    }

    if (btn == MouseButton::Right) {
        if (auto row = HitTestTableRow(mouse_x_, mouse_y_); row.has_value()) {
            selected_row_ = *row;
            open_menu_idx_.reset();
            context_menu_items_.clear();
            if (active_section_ == SidebarSection::Nearby) {
                context_menu_items_.push_back(
                    ContextMenuItem::Action("Send Files...", kCmdSendFiles, IconId::Send));
                context_menu_items_.push_back(
                    ContextMenuItem::Action("Send Folder...", kCmdSendFolder, IconId::Folder));
                context_menu_items_.push_back(
                    ContextMenuItem::Action("Send Text...", kCmdSendText, IconId::FileText));
                context_menu_items_.push_back(ContextMenuItem::Separator());
                context_menu_items_.push_back(
                    ContextMenuItem::Action("Pair", kCmdPair, IconId::Shield));
            } else if (active_section_ == SidebarSection::Transfers && snapshot_ &&
                       *row < snapshot_->transfers.size()) {
                const auto& tx = snapshot_->transfers[*row];
                if (tx.status == TransferStatus::Completed) {
                    if (tx.is_text) {
                        context_menu_items_.push_back(
                            ContextMenuItem::Action("Copy Text", kCmdCopyText, IconId::Copy));
                        if (IsHttpUrl(tx.text_content)) {
                            context_menu_items_.push_back(
                                ContextMenuItem::Action("Open Link", kCmdOpenUrl, IconId::Send));
                        }
                    } else if (!tx.saved_paths.empty()) {
                        context_menu_items_.push_back(
                            ContextMenuItem::Action("Open File", kCmdOpenFile, IconId::FileText));
                        context_menu_items_.push_back(ContextMenuItem::Action(
                            "Show in Folder", kCmdRevealInExplorer, IconId::Folder));
                    }
                } else if (tx.can_retry && tx.status == TransferStatus::Failed) {
                    context_menu_items_.push_back(
                        ContextMenuItem::Action("Retry Transfer", kCmdRetryTransfer, IconId::Refresh));
                } else {
                    if (tx.can_pause) {
                        context_menu_items_.push_back(
                            ContextMenuItem::Action("Pause Transfer", kCmdPauseTransfer,
                                                    IconId::Pause));
                    } else if (tx.can_resume) {
                        context_menu_items_.push_back(
                            ContextMenuItem::Action("Resume Transfer", kCmdResumeTransfer,
                                                    IconId::Play));
                    }
                    if (tx.status == TransferStatus::Transferring ||
                        tx.status == TransferStatus::PendingAccept ||
                        tx.status == TransferStatus::Paused) {
                        context_menu_items_.push_back(
                            ContextMenuItem::Action("Cancel Transfer", kCmdCancelTransfer,
                                                    IconId::Close, true));
                    }
                }
            } else if (active_section_ == SidebarSection::Trusted) {
                context_menu_items_.push_back(
                    ContextMenuItem::Action("Revoke Trust", kCmdRevokeTrust, IconId::Trash, true));
            } else if (active_section_ == SidebarSection::History && snapshot_ &&
                       *row < snapshot_->history.size()) {
                const auto& h = snapshot_->history[*row];
                if (h.status == TransferStatus::Completed) {
                    if (h.is_text) {
                        context_menu_items_.push_back(
                            ContextMenuItem::Action("Copy Text", kCmdCopyText, IconId::Copy));
                        if (IsHttpUrl(h.text_content)) {
                            context_menu_items_.push_back(
                                ContextMenuItem::Action("Open Link", kCmdOpenUrl, IconId::Send));
                        }
                    } else if (!h.primary_path.empty()) {
                        context_menu_items_.push_back(
                            ContextMenuItem::Action("Open File", kCmdOpenFile, IconId::FileText));
                        context_menu_items_.push_back(ContextMenuItem::Action(
                            "Show in Folder", kCmdRevealInExplorer, IconId::Folder));
                    }
                    context_menu_items_.push_back(ContextMenuItem::Separator());
                }
                context_menu_items_.push_back(
                    ContextMenuItem::Action("Clear History", kCmdClearHistory, IconId::Trash, true));
            }
            if (!context_menu_items_.empty()) {
                const float dpi_scale = std::max(1.0F, window_.DpiScale());
                const float logical_w = static_cast<float>(backend_.Width()) / dpi_scale;
                const float logical_h = static_cast<float>(backend_.Height()) / dpi_scale;
                LayoutContextMenu(context_menu_items_, context_menu_rect_, mouse_x_, mouse_y_,
                                  logical_w, logical_h, font_body_, 184.0F);
                context_menu_open_ = true;
                window_.RequestRedraw();
            }
        }
        return;
    }

    // Menu bar clicks
    for (std::size_t i = 0; i < menu_item_rects_.size(); ++i) {
        if (menu_item_rects_[i].contains(mouse_x_, mouse_y_)) {
            OpenMenuDropdown(i);
            window_.RequestRedraw();
            return;
        }
    }

    // Toolbar clicks
    for (std::size_t i = 0; i < toolbar_buttons_.size(); ++i) {
        if (toolbar_buttons_[i].enabled && toolbar_buttons_[i].rect.contains(mouse_x_, mouse_y_)) {
            switch (i) {
            case 0:
                TriggerSendFiles();
                break;
            case 1:
                TriggerSendFolder();
                break;
            case 2:
                TriggerSendText();
                break;
            case 3:
                OpenAddDeviceWindow();
                break;
            case 4:
                OpenQrCodeWindow();
                break;
            case 5:
                OpenWebShareWindow();
                break;
            case 6:
                session_.TriggerDiscoveryRefresh();
                break;
            case 7:
                TriggerPairSelected();
                break;
            case 8:
                if (snapshot_ && active_section_ == SidebarSection::Transfers &&
                    selected_row_.has_value() && *selected_row_ < snapshot_->transfers.size()) {
                    const auto& tx = snapshot_->transfers[*selected_row_];
                    if (tx.can_pause) {
                        (void)session_.PauseTransfer(tx.id);
                    } else if (tx.can_resume) {
                        (void)session_.ResumeTransfer(tx.id);
                    }
                }
                break;
            case 9:
                TriggerCancelSelected();
                break;
            case 10:
                OpenSettingsWindow();
                break;
            default:
                break;
            }
            window_.RequestRedraw();
            return;
        }
    }

    // Sidebar clicks
    for (std::size_t i = 0; i < sidebar_item_rects_.size(); ++i) {
        if (sidebar_item_rects_[i].contains(mouse_x_, mouse_y_)) {
            active_section_ = static_cast<SidebarSection>(i);
            selected_row_.reset();
            table_scroll_.ScrollBy(-100000.0F);
            window_.RequestRedraw();
            return;
        }
    }

    // Inspector tab strip clicks
    for (std::size_t i = 0; i < inspector_tab_rects_.size(); ++i) {
        if (inspector_tab_rects_[i].contains(mouse_x_, mouse_y_)) {
            const auto clicked = static_cast<InspectorTab>(i);
            if (inspector_open_ && active_inspector_tab_ == clicked) {
                inspector_open_ = false;
            } else {
                inspector_open_ = true;
                active_inspector_tab_ = clicked;
            }
            RebuildLayout();
            window_.RequestRedraw();
            return;
        }
    }

    // Status bar discoverable toggle
    if (discoverable_badge_rect_.contains(mouse_x_, mouse_y_) && snapshot_) {
        session_.SetDiscoverable(!snapshot_->discoverable);
        window_.SetTrayDiscoverableChecked(!snapshot_->discoverable);
        return;
    }

    // Table row selection & double-click action
    if (auto row = HitTestTableRow(mouse_x_, mouse_y_); row.has_value()) {
        const auto now = std::chrono::steady_clock::now();
        const bool is_double_click =
            last_click_row_.has_value() && *last_click_row_ == *row &&
            (now - last_click_time_) <= std::chrono::milliseconds(400);
        if (active_section_ == SidebarSection::Nearby && snapshot_) {
            const auto peers = FilteredPeers(*snapshot_);
            if (*row < peers.size()) {
                const Fingerprint& fp = peers[*row]->fingerprint;
                if (ctrl) {
                    auto it = std::find(selected_peer_fps_.begin(), selected_peer_fps_.end(), fp);
                    if (it != selected_peer_fps_.end()) {
                        selected_peer_fps_.erase(it);
                    } else {
                        selected_peer_fps_.push_back(fp);
                    }
                    selected_row_ = *row;
                } else if (shift && selected_row_.has_value() && *selected_row_ < peers.size()) {
                    const std::size_t lo = std::min(*selected_row_, *row);
                    const std::size_t hi = std::max(*selected_row_, *row);
                    selected_peer_fps_.clear();
                    for (std::size_t i = lo; i <= hi; ++i) {
                        selected_peer_fps_.push_back(peers[i]->fingerprint);
                    }
                    selected_row_ = *row;
                } else {
                    selected_peer_fps_.clear();
                    selected_peer_fps_.push_back(fp);
                    selected_row_ = *row;
                }
            }
        } else {
            selected_row_ = *row;
        }
        last_click_row_ = *row;
        last_click_time_ = now;
        if (is_double_click && snapshot_) {
            if (active_section_ == SidebarSection::Transfers && *row < snapshot_->transfers.size()) {
                const auto& tx = snapshot_->transfers[*row];
                if (tx.status == TransferStatus::Completed) {
                    if (tx.is_text) {
                        TriggerCopySelectedText(false);
                    } else if (!tx.saved_paths.empty()) {
                        TriggerOpenSelectedFile();
                    }
                }
            } else if (active_section_ == SidebarSection::History &&
                       *row < snapshot_->history.size()) {
                const auto& h = snapshot_->history[*row];
                if (h.status == TransferStatus::Completed) {
                    if (h.is_text) {
                        TriggerCopySelectedText(false);
                    } else if (!h.primary_path.empty()) {
                        TriggerOpenSelectedFile();
                    }
                }
            }
        }
        window_.RequestRedraw();
    }
}

void PigeonApp::OnMouseWheel(float delta_y, float phys_x, float phys_y) {
    const float dpi = std::max(1.0F, window_.DpiScale());
    const float lx = phys_x / dpi;
    const float ly = phys_y / dpi;
    if (table_rect_.contains(lx, ly)) {
        table_scroll_.ScrollBy(-delta_y * 42.0F);
        window_.RequestRedraw();
    }
}

void PigeonApp::OnKey(std::uint32_t vk, bool down, bool ctrl, bool shift, bool) {
    if (!down) {
        return;
    }
    if (search_input_.focused) {
        if (vk == 0x1B) {
            search_input_.SetText({});
            search_input_.Blur();
            UpdateCursorBlinkTimer();
        } else {
            search_input_.HandleKey(
                vk, ctrl, shift,
                [this]() { return window_.GetClipboardText(); },
                [this](std::string_view text) { window_.SetClipboardText(text); });
        }
        window_.RequestRedraw();
        return;
    }
    if (vk == 0x74) { // F5 refresh
        session_.TriggerDiscoveryRefresh();
    } else if (ctrl && vk == 'T') {
        TriggerSendText();
    }
}

void PigeonApp::OnChar(std::uint32_t codepoint) {
    if (search_input_.focused) {
        search_input_.InsertChar(codepoint);
        window_.RequestRedraw();
    }
}

void PigeonApp::OnDropFiles(std::vector<std::filesystem::path> paths, float phys_x, float phys_y) {
    if (paths.empty() || !snapshot_) {
        return;
    }
    const float dpi = std::max(1.0F, window_.DpiScale());
    const auto peers = FilteredPeers(*snapshot_);
    std::optional<std::size_t> target_idx;
    if (active_section_ == SidebarSection::Nearby) {
        target_idx = HitTestTableRow(phys_x / dpi, phys_y / dpi);
    }
    if (!target_idx.has_value() && selected_row_.has_value() && *selected_row_ < peers.size()) {
        target_idx = selected_row_;
    }
    if (!target_idx.has_value() && peers.size() == 1U) {
        target_idx = 0U;
    }
    if (!target_idx.has_value() || *target_idx >= peers.size()) {
        return;
    }
    const auto& p = *peers[*target_idx];
    (void)session_.SendFiles(p.endpoint, p.fingerprint, p.device_name, std::move(paths));
    active_section_ = SidebarSection::Transfers;
    selected_row_ = 0U;
    window_.RequestRedraw();
}

void PigeonApp::OnTrayCommand(std::uint32_t command_id) {
    if (command_id == kTrayCmdToggleDiscoverable && snapshot_) {
        const bool next = !snapshot_->discoverable;
        session_.SetDiscoverable(next);
        window_.SetTrayDiscoverableChecked(next);
    } else if (command_id == kTrayCmdExit) {
        force_exit_ = true;
        window_.RequestQuit();
    }
}

void PigeonApp::OpenMenuDropdown(std::size_t menu_idx) {
    if (menu_idx >= menu_item_rects_.size()) {
        return;
    }
    open_menu_idx_ = menu_idx;
    const SkRect& anchor = menu_item_rects_[menu_idx];
    const float dpi = std::max(1.0F, window_.DpiScale());
    const float logical_w = static_cast<float>(backend_.Width()) / dpi;
    const float logical_h = static_cast<float>(backend_.Height()) / dpi;

    context_menu_items_.clear();
    if (menu_idx == 0U) {
        context_menu_items_ = {
            ContextMenuItem::Action("Send Files...", kCmdSendFiles, IconId::Send),
            ContextMenuItem::Action("Send Folder...", kCmdSendFolder, IconId::Folder),
            ContextMenuItem::Action("Send Text...", kCmdSendText, IconId::FileText),
            ContextMenuItem::Separator(),
            ContextMenuItem::Action("Exit", kCmdExit, IconId::Close),
        };
    } else if (menu_idx == 1U) {
        context_menu_items_ = {
            ContextMenuItem::Check("Sidebar", kCmdToggleSidebar, sidebar_visible_),
            ContextMenuItem::Check("Inspector", kCmdToggleInspector, inspector_open_),
            ContextMenuItem::Separator(),
            ContextMenuItem::Check("System", kCmdThemeSystem,
                                   settings_.theme_mode == ThemeMode::System),
            ContextMenuItem::Check("Dark", kCmdThemeDark,
                                   settings_.theme_mode == ThemeMode::Dark),
            ContextMenuItem::Check("Light", kCmdThemeLight,
                                   settings_.theme_mode == ThemeMode::Light),
        };
    } else if (menu_idx == 2U) {
        context_menu_items_ = {
            ContextMenuItem::Action("Add Device...", kCmdAddByIp, IconId::Plus),
            ContextMenuItem::Action("QR Code...", kCmdShowQr, IconId::QrCode),
            ContextMenuItem::Action("Web Share...", kCmdWebShare, IconId::Globe),
            ContextMenuItem::Action("Refresh", kCmdRefresh, IconId::Refresh),
            ContextMenuItem::Action("Pair", kCmdPair, IconId::Shield),
            ContextMenuItem::Separator(),
            ContextMenuItem::Action("Settings...", kCmdSettings, IconId::Settings),
        };
    } else {
        context_menu_items_ = {
            ContextMenuItem::Action("About Pigeon", kCmdAbout, IconId::Info),
        };
    }
    LayoutContextMenu(context_menu_items_, context_menu_rect_, anchor.left(), anchor.bottom(),
                      logical_w, logical_h, font_body_, 210.0F);
    context_menu_open_ = true;
}

void PigeonApp::ExecuteMenuCommand(int cmd_id) {
    switch (cmd_id) {
    case kCmdSendFiles:
        TriggerSendFiles();
        break;
    case kCmdSendFolder:
        TriggerSendFolder();
        break;
    case kCmdSendText:
        TriggerSendText();
        break;
    case kCmdOpenFile:
        TriggerOpenSelectedFile();
        break;
    case kCmdRevealInExplorer:
        TriggerRevealSelectedFile();
        break;
    case kCmdCopyText:
        TriggerCopySelectedText(false);
        break;
    case kCmdOpenUrl:
        TriggerCopySelectedText(true);
        break;
    case kCmdRetryTransfer:
        if (snapshot_ && active_section_ == SidebarSection::Transfers &&
            selected_row_.has_value() && *selected_row_ < snapshot_->transfers.size()) {
            (void)session_.RetryTransfer(snapshot_->transfers[*selected_row_].id);
        }
        break;
    case kCmdPauseTransfer:
        if (snapshot_ && active_section_ == SidebarSection::Transfers &&
            selected_row_.has_value() && *selected_row_ < snapshot_->transfers.size()) {
            (void)session_.PauseTransfer(snapshot_->transfers[*selected_row_].id);
        }
        break;
    case kCmdResumeTransfer:
        if (snapshot_ && active_section_ == SidebarSection::Transfers &&
            selected_row_.has_value() && *selected_row_ < snapshot_->transfers.size()) {
            (void)session_.ResumeTransfer(snapshot_->transfers[*selected_row_].id);
        }
        break;
    case kCmdCancelTransfer:
        TriggerCancelSelected();
        break;
    case kCmdAddByIp:
        OpenAddDeviceWindow();
        break;
    case kCmdShowQr:
        OpenQrCodeWindow();
        break;
    case kCmdWebShare:
        OpenWebShareWindow();
        break;
    case kCmdRefresh:
        session_.TriggerDiscoveryRefresh();
        break;
    case kCmdPair:
        TriggerPairSelected();
        break;
    case kCmdSettings:
        OpenSettingsWindow();
        break;
    case kCmdToggleSidebar:
        sidebar_visible_ = !sidebar_visible_;
        RebuildLayout();
        break;
    case kCmdToggleInspector:
        inspector_open_ = !inspector_open_;
        RebuildLayout();
        break;
    case kCmdThemeSystem:
        ApplyThemeMode(ThemeMode::System);
        (void)session_.UpdateSettings(settings_);
        break;
    case kCmdThemeDark:
        ApplyThemeMode(ThemeMode::Dark);
        (void)session_.UpdateSettings(settings_);
        break;
    case kCmdThemeLight:
        ApplyThemeMode(ThemeMode::Light);
        (void)session_.UpdateSettings(settings_);
        break;
    case kCmdAbout:
        OpenAboutWindow();
        break;
    case kCmdRevokeTrust:
        if (snapshot_ && selected_row_.has_value() &&
            *selected_row_ < snapshot_->trusted_devices.size()) {
            (void)session_.RemoveTrustedDevice(snapshot_->trusted_devices[*selected_row_].fingerprint);
        }
        break;
    case kCmdClearHistory:
        session_.ClearHistory();
        break;
    case kCmdExit:
        force_exit_ = true;
        window_.RequestQuit();
        break;
    default:
        break;
    }
}

bool PigeonApp::IsPeerSelected(const Fingerprint& fp) const noexcept {
    return std::find(selected_peer_fps_.begin(), selected_peer_fps_.end(), fp) !=
           selected_peer_fps_.end();
}

std::vector<PeerSnapshot>
PigeonApp::ResolveTargetPeers(std::optional<std::size_t> peer_idx) const {
    std::vector<PeerSnapshot> out;
    if (!snapshot_) {
        return out;
    }
    const auto peers = FilteredPeers(*snapshot_);
    if (peer_idx.has_value()) {
        if (*peer_idx < peers.size()) {
            out.push_back(*peers[*peer_idx]);
        }
        return out;
    }
    if (!selected_peer_fps_.empty()) {
        for (const auto* p : peers) {
            if (IsPeerSelected(p->fingerprint)) {
                out.push_back(*p);
            }
        }
        if (!out.empty()) {
            return out;
        }
    }
    if (selected_row_.has_value() && *selected_row_ < peers.size()) {
        out.push_back(*peers[*selected_row_]);
    }
    return out;
}

void PigeonApp::TriggerSendFiles(std::optional<std::size_t> peer_idx) {
    const auto targets = ResolveTargetPeers(peer_idx);
    if (targets.empty()) {
        return;
    }
    window_.PickFilesAsync([this, targets](std::vector<std::filesystem::path> paths) {
        if (paths.empty()) {
            return;
        }
        (void)session_.SendFilesToPeers(targets, paths);
        active_section_ = SidebarSection::Transfers;
        selected_row_ = 0U;
        window_.RequestRedraw();
    });
}

void PigeonApp::TriggerSendFolder(std::optional<std::size_t> peer_idx) {
    const auto targets = ResolveTargetPeers(peer_idx);
    if (targets.empty()) {
        return;
    }
    window_.PickFolderAsync(
        "Select Folder to Send",
        [this, targets](std::optional<std::filesystem::path> folder) {
            if (!folder.has_value()) {
                return;
            }
            (void)session_.SendFilesToPeers(targets, {*folder});
            active_section_ = SidebarSection::Transfers;
            selected_row_ = 0U;
            window_.RequestRedraw();
        });
}

void PigeonApp::TriggerPairSelected() {
    if (!snapshot_ || active_section_ != SidebarSection::Nearby || !selected_row_.has_value()) {
        return;
    }
    const auto peers = FilteredPeers(*snapshot_);
    if (*selected_row_ >= peers.size()) {
        return;
    }
    const auto& p = *peers[*selected_row_];
    (void)session_.RequestPair(p.endpoint, p.device_name);
}

void PigeonApp::TriggerCancelSelected() {
    if (!snapshot_ || active_section_ != SidebarSection::Transfers || !selected_row_.has_value()) {
        return;
    }
    if (*selected_row_ >= snapshot_->transfers.size()) {
        return;
    }
    session_.CancelTransfer(snapshot_->transfers[*selected_row_].id);
}

} // namespace pigeon

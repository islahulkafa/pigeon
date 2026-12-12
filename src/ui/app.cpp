#include "ui/app.hpp"

#include "protocol/message_codec.hpp"
#include "ui/layout/ipc_codec.hpp"
#include "ui/layout/toast_codec.hpp"

#include "include/core/SkFontMgr.h"
#include "include/core/SkFontStyle.h"
#include "include/core/SkTypeface.h"
#ifdef _WIN32
#include "include/ports/SkTypeface_win.h"
#else
#include "include/ports/SkFontMgr_fontconfig.h"
#include "include/ports/SkFontScanner_FreeType.h"
#endif

#include <algorithm>
#include <format>
#include <iostream>

namespace pigeon {

PigeonApp::~PigeonApp() noexcept { Shutdown(); }

bool PigeonApp::Initialize(const std::vector<std::string>& initial_args) {
    settings_ = SessionSettings::Default();
    if (auto loaded = LoadSettings(settings_.data_dir / "settings.dat"); loaded.has_value()) {
        settings_ = *loaded;
    }
    if (auto ui_loaded = LoadUiState(settings_.data_dir / "ui_state.dat"); ui_loaded.has_value()) {
        ui_state_ = *ui_loaded;
        sidebar_visible_ = ui_state_.sidebar_visible;
        inspector_open_ = ui_state_.inspector_open;
        split_.bottom_height = std::clamp(ui_state_.split_bottom_height, 110.0F, 440.0F);
    }

    search_input_.placeholder = "Filter...";

    UiWindowCallbacks cb{};
    cb.on_resize = [this](int w, int h, bool minimized) {
        if (!minimized && w > 0 && h > 0) {
            backend_.Resize(w, h);
            RebuildLayout();
            window_.RequestRedraw();
        }
    };
    cb.on_dpi_changed = [this](float) {
        RebuildLayout();
        window_.RequestRedraw();
    };
    cb.on_paint = [this]() { RenderFrame(); };
    cb.on_wake = [this]() { OnWakeFromSession(); };
    cb.on_cursor_tick = [this]() {
        cursor_visible_ = !cursor_visible_;
        if (search_input_.focused) {
            window_.RequestRedraw();
        }
        if (add_device_host_.active) {
            add_device_host_.window.RequestRedraw();
        }
        if (send_text_host_.active) {
            send_text_host_.window.RequestRedraw();
        }
        if (settings_host_.active) {
            settings_host_.window.RequestRedraw();
        }
    };
    cb.on_system_settings_changed = [this]() {
        if (settings_.theme_mode == ThemeMode::System) {
            ApplyThemeMode(ThemeMode::System);
        }
    };
    cb.on_mouse_move = [this](float x, float y) { OnMouseMove(x, y); };
    cb.on_mouse_button = [this](MouseButton b, bool d, float x, float y, bool c, bool s) {
        OnMouseButton(b, d, x, y, c, s);
    };
    cb.on_mouse_wheel = [this](float dy, float x, float y, bool) { OnMouseWheel(dy, x, y); };
    cb.on_key = [this](std::uint32_t vk, bool d, bool c, bool s, bool a) { OnKey(vk, d, c, s, a); };
    cb.on_char = [this](std::uint32_t cp) { OnChar(cp); };
    cb.on_drop_files = [this](std::vector<std::filesystem::path> paths, float x, float y) {
        OnDropFiles(std::move(paths), x, y);
    };
    cb.on_drag_state = [this](bool active, std::string hint, float x, float y) {
        drag_overlay_active_ = active;
        drag_overlay_hint_ = std::move(hint);
        const float dpi = std::max(1.0F, window_.DpiScale());
        drop_hover_row_ = active ? HitTestTableRow(x / dpi, y / dpi) : std::nullopt;
        window_.RequestRedraw();
    };
    cb.on_ipc_args = [this](std::vector<std::string> args) {
        const StartupArgs parsed = ParseStartupArgs(args);
        std::vector<std::filesystem::path> valid_paths;
        std::error_code ec;
        for (const auto& s : parsed.send_paths) {
            auto p = std::filesystem::path(std::u8string(s.begin(), s.end()));
            if (std::filesystem::exists(p, ec)) {
                valid_paths.push_back(std::move(p));
            }
        }
        if (!valid_paths.empty()) {
            OpenSendFilesWindow(std::move(valid_paths));
        } else if (!parsed.start_minimized) {
            window_.ShowAndRestore();
        }
    };
    cb.on_tray_activate = [this]() {
        CheckPendingRequests();
        window_.RequestRedraw();
    };
    cb.on_toast_action = [this](std::string args) { HandleToastAction(args); };
    cb.on_clipboard_update = [this]() {
        if (!settings_.clipboard_sync_enabled || !snapshot_ || !snapshot_->running) {
            return;
        }
        if (window_.IsClipboardSensitive()) {
            return;
        }
        std::string text = window_.GetClipboardText();
        if (text.empty() || text.size() > kMaxTextMessageBytes) {
            return;
        }
        const auto hash = ComputeSha256(std::span<const std::uint8_t>(
            reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));
        if (last_applied_clip_hash_.has_value() && *last_applied_clip_hash_ == hash) {
            return;
        }
        last_applied_clip_hash_ = hash;
        (void)session_.BroadcastClipboard(std::move(text));
    };
    cb.on_tray_command = [this](std::uint32_t cmd) { OnTrayCommand(cmd); };
    cb.on_close_requested = [this]() {
        SaveUiStateNow();
        if (!force_exit_ && settings_.stay_discoverable_in_tray) {
            window_.ShowToast(ToastSpec{
                .tag = "tray",
                .title = "Pigeon",
                .body = "Running in tray",
                .launch_args = "show_main:0",
                .silent = true,
                .buttons = {},
            });
            return true;
        }
        return false;
    };
    cb.on_destroyed = [this]() { Shutdown(); };

    const StartupArgs parsed_init = ParseStartupArgs(initial_args);
    std::vector<std::filesystem::path> valid_init_paths;
    std::error_code ec;
    for (const auto& s : parsed_init.send_paths) {
        auto p = std::filesystem::path(std::u8string(s.begin(), s.end()));
        if (std::filesystem::exists(p, ec)) {
            valid_init_paths.push_back(std::move(p));
        }
    }

    UiWindowOptions main_opts{};
    main_opts.initially_visible = !(parsed_init.start_minimized || !valid_init_paths.empty());

    if (!window_.Create("Pigeon", ui_state_.window_w, ui_state_.window_h, std::move(cb),
                        main_opts)) {
        std::cerr << "Pigeon: failed to create main window\n";
        return false;
    }
    if (ui_state_.has_window_rect) {
        window_.RestorePlacementState(WindowPlacementState{
            .x = ui_state_.window_x,
            .y = ui_state_.window_y,
            .width = ui_state_.window_w,
            .height = ui_state_.window_h,
            .maximized = ui_state_.window_maximized,
        });
    }
    if (!backend_.Initialize(window_.NativeHandle(), window_.ClientWidth(),
                             window_.ClientHeight())) {
        std::cerr << "Pigeon: failed to initialize graphics backend\n";
        return false;
    }

    InitFonts();
    ApplyThemeMode(settings_.theme_mode);
    window_.SetTrayDiscoverableChecked(settings_.stay_discoverable_in_tray);
    UpdateCursorBlinkTimer();

    session_.SetWakeCallback([this]() { window_.PostWake(); });
    if (auto res = session_.Start(settings_); !res) {
        std::cerr << "Pigeon: session start failed: " << res.error().ToString() << "\n";
        return false;
    }
    snapshot_ = session_.Snapshot();
    RebuildLayout();

    if (!valid_init_paths.empty()) {
        OpenSendFilesWindow(std::move(valid_init_paths));
    } else if (!parsed_init.start_minimized) {
        window_.RequestRedraw();
    }
    return true;
}

int PigeonApp::Run() { return window_.RunMessageLoop(); }

void PigeonApp::Shutdown() noexcept {
    if (shutting_down_) {
        return;
    }
    shutting_down_ = true;
    SaveUiStateNow();
    window_.StopCursorTimer();
    for (SecondaryHost* host : AllSecondaryHosts()) {
        CloseSecondaryHost(*host);
    }
    session_.SetWakeCallback({});
    session_.Stop();
    backend_.Shutdown();
}

void PigeonApp::InitFonts() {
#ifdef _WIN32
    auto fm = SkFontMgr_New_DirectWrite();
    sk_sp<SkTypeface> regular;
    sk_sp<SkTypeface> semibold;
    if (fm != nullptr) {
        regular = fm->matchFamilyStyle("Segoe UI", SkFontStyle::Normal());
        semibold = fm->matchFamilyStyle("Segoe UI", SkFontStyle(600, 5, SkFontStyle::kUpright_Slant));
    }
#else
    auto fm = SkFontMgr_New_FontConfig(nullptr, SkFontScanner_Make_FreeType());
    sk_sp<SkTypeface> regular;
    sk_sp<SkTypeface> semibold;
    if (fm != nullptr) {
        for (const char* family : {"Inter", "Noto Sans", "Ubuntu", "Cantarell", "DejaVu Sans"}) {
            regular = fm->matchFamilyStyle(family, SkFontStyle::Normal());
            if (regular != nullptr) {
                semibold = fm->matchFamilyStyle(
                    family, SkFontStyle(600, 5, SkFontStyle::kUpright_Slant));
                break;
            }
        }
        if (regular == nullptr) {
            regular = fm->matchFamilyStyle(nullptr, SkFontStyle::Normal());
            semibold = fm->matchFamilyStyle(
                nullptr, SkFontStyle(600, 5, SkFontStyle::kUpright_Slant));
        }
    }
#endif
    font_body_ = SkFont(regular, 13.0F);
    font_body_.setSubpixel(true);
    font_small_ = SkFont(regular, 11.5F);
    font_small_.setSubpixel(true);
    font_header_ = SkFont(semibold ? semibold : regular, 14.5F);
    font_header_.setSubpixel(true);
}

void PigeonApp::RebuildLayout() {
    const float dpi = std::max(1.0F, window_.DpiScale());
    const float logical_w = static_cast<float>(backend_.Width()) / dpi;
    const float logical_h = static_cast<float>(backend_.Height()) / dpi;

    const auto layout = ComputeWindowLayout(logical_w, logical_h, sidebar_visible_,
                                            inspector_open_, split_.bottom_height);
    menubar_rect_ = ToSkRect(layout.menubar);
    toolbar_rect_ = ToSkRect(layout.toolbar);
    sidebar_rect_ = ToSkRect(layout.sidebar);
    table_rect_ = ToSkRect(layout.table);
    split_rect_ = ToSkRect(layout.split);
    inspector_rect_ = ToSkRect(layout.inspector);
    inspector_tab_strip_rect_ = ToSkRect(layout.inspector_tab_strip);
    statusbar_rect_ = ToSkRect(layout.statusbar);
}

void PigeonApp::OnWakeFromSession() {
    snapshot_ = session_.Snapshot();

    // Update taskbar progress for active transfers
    std::uint64_t done = 0;
    std::uint64_t total = 0;
    bool has_active = false;
    bool has_pending = false;
    if (snapshot_) {
        for (const auto& t : snapshot_->transfers) {
            if (t.status == TransferStatus::Transferring) {
                has_active = true;
                done += t.bytes_transferred;
                total += t.total_bytes;
            } else if (t.status == TransferStatus::PendingAccept) {
                has_pending = true;
            }
        }
    }
    const TaskbarProgressMode tb_mode =
        has_active ? TaskbarProgressMode::Normal : TaskbarProgressMode::None;
    if (tb_mode != last_taskbar_mode_ ||
        (has_active && (done != last_taskbar_done_ || total != last_taskbar_total_))) {
        last_taskbar_mode_ = tb_mode;
        last_taskbar_done_ = done;
        last_taskbar_total_ = total;
        window_.SetTaskbarProgress(tb_mode, done, total);
    }
    window_.SetPreventSleep(has_active || has_pending);

    if (snapshot_) {
        const bool fg = window_.IsForeground();
        for (const auto& t : snapshot_->transfers) {
            auto it = notified_transfer_states_.find(t.id);
            const bool changed = (it == notified_transfer_states_.end() || it->second != t.status);
            if (changed) {
                notified_transfer_states_[t.id] = t.status;
                if (!fg && settings_.stay_discoverable_in_tray) {
                    const std::string id_str = std::to_string(t.id);
                    if (t.status == TransferStatus::Completed) {
                        ToastSpec spec{
                            .tag = "tx_" + id_str,
                            .title = "Transfer Complete",
                            .body = {},
                            .launch_args = "show_transfers:" + id_str,
                            .silent = false,
                            .buttons = {},
                        };
                        if (t.direction == TransferDirection::Receive && t.is_text &&
                            !t.text_content.empty()) {
                            spec.title = "Received Text from " + t.peer_name;
                            spec.body = t.text_content.size() > 140U
                                            ? t.text_content.substr(0U, 137U) + "..."
                                            : t.text_content;
                            spec.buttons.push_back(
                                ToastButton{"Copy", "copy_text:" + id_str});
                            if (IsHttpUrl(t.text_content)) {
                                spec.buttons.push_back(
                                    ToastButton{"Open Link", "open_url:" + id_str});
                            }
                        } else if (t.direction == TransferDirection::Receive &&
                                   !t.saved_paths.empty()) {
                            spec.body = std::format("Received {} from {}",
                                                    FormatCount(t.file_count, "file", "files"),
                                                    t.peer_name);
                            spec.buttons.push_back(
                                ToastButton{"Open File", "open_file:" + id_str});
                            spec.buttons.push_back(
                                ToastButton{"Show in Folder", "open_folder:" + id_str});
                        } else {
                            spec.body = std::format("Completed with {}", t.peer_name);
                        }
                        window_.ShowToast(spec);
                    } else if (t.status == TransferStatus::Failed) {
                        ToastSpec spec{
                            .tag = "tx_" + id_str,
                            .title = "Transfer Failed",
                            .body = t.peer_name,
                            .launch_args = "show_transfers:" + id_str,
                            .silent = false,
                            .buttons = {},
                        };
                        if (t.can_retry) {
                            spec.buttons.push_back(ToastButton{"Retry", "retry_tx:" + id_str});
                        }
                        window_.ShowToast(spec);
                    }
                }
            }
        }
    }

    if (snapshot_ && snapshot_->auto_copy_seq > last_auto_copy_seq_) {
        last_auto_copy_seq_ = snapshot_->auto_copy_seq;
        if (!snapshot_->auto_copy_text.empty()) {
            window_.SetClipboardText(snapshot_->auto_copy_text);
            if (!window_.IsForeground() && settings_.stay_discoverable_in_tray) {
                ToastSpec spec{
                    .tag = "autocopy",
                    .title = "Copied to Clipboard",
                    .body = snapshot_->auto_copy_text.size() > 140U
                                ? snapshot_->auto_copy_text.substr(0U, 137U) + "..."
                                : snapshot_->auto_copy_text,
                    .launch_args = "show_transfers:0",
                    .silent = false,
                    .buttons = {},
                };
                if (IsHttpUrl(snapshot_->auto_copy_text)) {
                    spec.buttons.push_back(ToastButton{"Open Link", "open_autocopy_url:0"});
                }
                window_.ShowToast(spec);
            }
        }
    }

    if (snapshot_ && snapshot_->clipboard_sync_seq > last_clipboard_sync_seq_) {
        last_clipboard_sync_seq_ = snapshot_->clipboard_sync_seq;
        if (!snapshot_->clipboard_sync_text.empty()) {
            last_applied_clip_hash_ = ComputeSha256(std::span<const std::uint8_t>(
                reinterpret_cast<const std::uint8_t*>(snapshot_->clipboard_sync_text.data()),
                snapshot_->clipboard_sync_text.size()));
            window_.SetClipboardText(snapshot_->clipboard_sync_text);
        }
    }

    if (send_files_host_.active && snapshot_) {
        send_files_dialog_.UpdatePeers(snapshot_->peers);
        send_files_host_.window.RequestRedraw();
    }
    if (web_share_host_.active) {
        web_share_host_.window.RequestRedraw();
    }
    CheckPendingRequests();
    window_.RequestRedraw();
}

void PigeonApp::CheckPendingRequests() {
    if (!snapshot_) {
        return;
    }
    if (last_notified_request_id_ != 0U) {
        const bool still_pending = std::any_of(
            snapshot_->pending_requests.begin(), snapshot_->pending_requests.end(),
            [this](const PendingRequestSnapshot& r) {
                return r.request_id == last_notified_request_id_;
            });
        if (!still_pending) {
            window_.DismissToast("req_" + std::to_string(last_notified_request_id_));
            last_notified_request_id_ = 0;
        }
    }
    if (snapshot_->pending_requests.empty()) {
        active_prompt_request_id_ = 0;
        return;
    }
    const auto& req = snapshot_->pending_requests.front();
    if (!window_.IsForeground()) {
        if (settings_.stay_discoverable_in_tray && req.request_id != last_notified_request_id_) {
            last_notified_request_id_ = req.request_id;
            const std::string id_str = std::to_string(req.request_id);
            ToastSpec spec{
                .tag = "req_" + id_str,
                .title = {},
                .body = {},
                .launch_args = "show_request:" + id_str,
                .silent = false,
                .buttons = {},
            };
            if (req.is_pair_request) {
                spec.title = "Pair Request from " + req.peer_name;
                spec.body = req.pairing_code.empty()
                                ? std::string{}
                                : std::format("Code: {}", req.pairing_code);
                spec.buttons.push_back(ToastButton{"Accept", "accept_pair:" + id_str});
                spec.buttons.push_back(ToastButton{"Decline", "decline_pair:" + id_str});
            } else if (req.is_text_request) {
                spec.title = "Incoming Text from " + req.peer_name;
                spec.body = req.text_content.size() > 140U
                                ? req.text_content.substr(0U, 137U) + "..."
                                : req.text_content;
                if (IsHttpUrl(req.text_content)) {
                    spec.buttons.push_back(ToastButton{"Open Link", "open_text_url:" + id_str});
                }
                spec.buttons.push_back(ToastButton{"Copy", "accept_text:" + id_str});
                spec.buttons.push_back(ToastButton{"Decline", "decline_tx:" + id_str});
            } else {
                const std::size_t fc = req.manifest.FileCount();
                spec.title = std::format("{} wants to send {}", req.peer_name,
                                         FormatCount(fc, "file", "files"));
                spec.body = FormatBytes(req.manifest.TotalBytes());
                spec.buttons.push_back(ToastButton{"Accept", "accept_tx:" + id_str});
                spec.buttons.push_back(ToastButton{"Decline", "decline_tx:" + id_str});
            }
            window_.ShowToast(spec);
        }
        return;
    }

    if (req.request_id == active_prompt_request_id_) {
        return;
    }
    window_.DismissToast("req_" + std::to_string(req.request_id));
    active_prompt_request_id_ = req.request_id;
    if (req.is_pair_request) {
        OpenPairDialog(req);
    } else {
        OpenIncomingDialog(req);
    }
}

void PigeonApp::HandleToastAction(std::string_view raw_args) {
    const auto parsed = ParseToastArguments(raw_args);
    if (!parsed.has_value()) {
        window_.ShowAndRestore();
        return;
    }
    const std::string& verb = parsed->verb;
    const std::uint64_t id = parsed->id;

    if (verb == "accept_tx") {
        window_.DismissToast("req_" + std::to_string(id));
        session_.RespondTransfer(id, ReceiveDecision::Accept());
        return;
    }
    if (verb == "decline_tx") {
        window_.DismissToast("req_" + std::to_string(id));
        session_.RespondTransfer(id, ReceiveDecision::Decline("Declined by user"));
        return;
    }
    if (verb == "accept_text" || verb == "open_text_url") {
        window_.DismissToast("req_" + std::to_string(id));
        if (snapshot_) {
            for (const auto& req : snapshot_->pending_requests) {
                if (req.request_id == id && req.is_text_request) {
                    window_.SetClipboardText(req.text_content);
                    if (verb == "open_text_url" && IsHttpUrl(req.text_content)) {
                        window_.OpenUrlDefault(req.text_content);
                    }
                    break;
                }
            }
        }
        session_.RespondTransfer(id, ReceiveDecision::Accept());
        return;
    }
    if (verb == "accept_pair") {
        window_.DismissToast("req_" + std::to_string(id));
        session_.RespondPair(id, true);
        return;
    }
    if (verb == "decline_pair") {
        window_.DismissToast("req_" + std::to_string(id));
        session_.RespondPair(id, false);
        return;
    }
    if (verb == "show_request") {
        window_.ShowAndRestore();
        CheckPendingRequests();
        window_.RequestRedraw();
        return;
    }
    if (verb == "open_file" || verb == "open_folder") {
        std::optional<std::filesystem::path> target_path;
        if (snapshot_) {
            for (const auto& t : snapshot_->transfers) {
                if (t.id == id && !t.saved_paths.empty()) {
                    target_path = t.saved_paths.front();
                    break;
                }
            }
            if (!target_path.has_value()) {
                for (const auto& h : snapshot_->history) {
                    if (h.id == id && !h.primary_path.empty()) {
                        target_path = std::filesystem::path(
                            std::u8string(h.primary_path.begin(), h.primary_path.end()));
                        break;
                    }
                }
            }
        }
        if (target_path.has_value()) {
            if (verb == "open_file") {
                window_.OpenFileDefault(*target_path);
            } else {
                window_.RevealInFileManager(*target_path);
            }
        }
        return;
    }
    if (verb == "copy_text" || verb == "open_url") {
        if (snapshot_) {
            for (const auto& t : snapshot_->transfers) {
                if (t.id == id && t.is_text) {
                    if (verb == "open_url" && IsHttpUrl(t.text_content)) {
                        window_.OpenUrlDefault(t.text_content);
                    } else {
                        window_.SetClipboardText(t.text_content);
                    }
                    return;
                }
            }
        }
        return;
    }
    if (verb == "open_autocopy_url") {
        if (snapshot_ && IsHttpUrl(snapshot_->auto_copy_text)) {
            window_.OpenUrlDefault(snapshot_->auto_copy_text);
        }
        return;
    }
    if (verb == "retry_tx") {
        (void)session_.RetryTransfer(id);
        return;
    }
    if (verb == "show_transfers") {
        active_section_ = SidebarSection::Transfers;
        window_.ShowAndRestore();
        window_.RequestRedraw();
        return;
    }
    window_.ShowAndRestore();
    window_.RequestRedraw();
}

void PigeonApp::ApplyThemeMode(ThemeMode mode) {
    settings_.theme_mode = mode;
    const bool dark =
        (mode == ThemeMode::Dark) || (mode == ThemeMode::System && SystemPrefersDarkTheme());
    ApplyTheme(dark);
}

void PigeonApp::ApplyTheme(bool dark) {
    dark_theme_ = dark;
    palette_ = dark ? ThemePalette::Dark() : ThemePalette::Light();
    window_.SetDarkTitleBar(dark);
    for (SecondaryHost* host : AllSecondaryHosts()) {
        if (host->active) {
            host->window.SetDarkTitleBar(dark);
            host->window.RequestRedraw();
        }
    }
    window_.RequestRedraw();
}

std::array<PigeonApp::SecondaryHost*, 9> PigeonApp::AllSecondaryHosts() noexcept {
    return {&incoming_host_,   &pair_host_,      &add_device_host_,
            &qr_host_,         &send_files_host_, &send_text_host_,
            &settings_host_,   &about_host_,     &web_share_host_};
}

bool PigeonApp::AnyTextInputFocused() const noexcept {
    return search_input_.focused || add_device_host_.active || send_text_host_.active ||
           settings_host_.active;
}

void PigeonApp::UpdateCursorBlinkTimer() noexcept {
    const bool want = AnyTextInputFocused();
    if (want == cursor_timer_running_) {
        return;
    }
    cursor_timer_running_ = want;
    if (want) {
        cursor_visible_ = true;
        window_.ResetCursorTimer(530);
    } else {
        window_.StopCursorTimer();
    }
}

void PigeonApp::SaveUiStateNow() const noexcept {
    const auto pl = window_.GetPlacementState();
    UiState st{};
    st.has_window_rect = true;
    st.window_x = pl.x;
    st.window_y = pl.y;
    st.window_w = pl.width;
    st.window_h = pl.height;
    st.window_maximized = pl.maximized;
    st.split_bottom_height = split_.bottom_height;
    st.inspector_open = inspector_open_;
    st.sidebar_visible = sidebar_visible_;
    (void)SaveUiStateAtomic(settings_.data_dir / "ui_state.dat", st);
}

std::vector<const PeerSnapshot*> PigeonApp::FilteredPeers(const SessionSnapshot& snap) const {
    std::vector<const PeerSnapshot*> out;
    for (const auto& p : snap.peers) {
        if (!search_input_.text.empty()) {
            if (p.device_name.find(search_input_.text) == std::string::npos &&
                p.endpoint.ToString().find(search_input_.text) == std::string::npos) {
                continue;
            }
        }
        out.push_back(&p);
    }
    return out;
}

} // namespace pigeon

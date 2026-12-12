#include "ui/app.hpp"

#include "protocol/message_codec.hpp"

#include <algorithm>

namespace pigeon {

bool PigeonApp::EnsureSecondaryHost(SecondaryHost& host, std::string_view title, int width,
                                    int height, UiWindowCallbacks callbacks, bool resizable,
                                    bool owned_by_main) {
    if (host.active && host.window.IsCreated()) {
        host.window.ShowAndRestore();
        host.window.RequestRedraw();
        return true;
    }

    UiWindowOptions opts{};
    opts.is_main_window = false;
    opts.resizable = resizable;
    opts.owner = (owned_by_main && !window_.IsMinimized()) ? &window_ : nullptr;

    if (!host.window.Create(title, width, height, std::move(callbacks), opts)) {
        return false;
    }
    host.window.SetDarkTitleBar(dark_theme_);
    if (!host.backend.Initialize(host.window.NativeHandle(), host.window.ClientWidth(),
                                 host.window.ClientHeight(), backend_.SharedContext())) {
        host.window.Destroy();
        return false;
    }
    host.active = true;
    UpdateCursorBlinkTimer();
    host.window.RequestRedraw();
    return true;
}

void PigeonApp::CloseSecondaryHost(SecondaryHost& host) noexcept {
    if (!host.active) {
        return;
    }
    host.active = false;
    UpdateCursorBlinkTimer();
    host.backend.Shutdown();
    host.window.Destroy();
}

void PigeonApp::OpenIncomingDialog(const PendingRequestSnapshot& req) {
    const bool is_text = req.is_text_request;
    const std::string text_payload = req.text_content;
    incoming_dialog_.Open(
        req, [this, is_text, text_payload](std::uint64_t id, bool accepted, bool open_url) {
            if (accepted) {
                if (is_text) {
                    window_.SetClipboardText(text_payload);
                    if (open_url && IsHttpUrl(text_payload)) {
                        window_.OpenUrlDefault(text_payload);
                    }
                }
                session_.RespondTransfer(id, ReceiveDecision::Accept());
                active_section_ = SidebarSection::Transfers;
            } else {
                session_.RespondTransfer(id, ReceiveDecision::Decline("Declined by user"));
            }
        });

    UiWindowCallbacks cb{};
    cb.on_resize = [this](int w, int h, bool min) {
        if (!min && w > 0 && h > 0) {
            incoming_host_.backend.Resize(w, h);
            incoming_host_.window.RequestRedraw();
        }
    };
    cb.on_paint = [this]() {
        if (!incoming_host_.active || !incoming_host_.backend.IsReady()) {
            return;
        }
        SkCanvas* c = incoming_host_.backend.BeginFrame();
        if (c == nullptr) {
            return;
        }
        const float dpi = std::max(1.0F, incoming_host_.window.DpiScale());
        c->save();
        c->scale(dpi, dpi);
        incoming_dialog_.Render(c, static_cast<float>(incoming_host_.backend.Width()) / dpi,
                                static_cast<float>(incoming_host_.backend.Height()) / dpi,
                                font_body_, font_small_, font_header_, palette_);
        c->restore();
        incoming_host_.backend.EndFrame();
    };
    cb.on_mouse_move = [this](float x, float y) {
        const float dpi = std::max(1.0F, incoming_host_.window.DpiScale());
        incoming_dialog_.OnMouseMove(x / dpi, y / dpi);
        incoming_host_.window.RequestRedraw();
    };
    cb.on_mouse_button = [this](MouseButton, bool down, float x, float y, bool, bool) {
        const float dpi = std::max(1.0F, incoming_host_.window.DpiScale());
        incoming_dialog_.OnMouseButton(down, x / dpi, y / dpi);
        if (incoming_dialog_.ShouldClose()) {
            CloseSecondaryHost(incoming_host_);
        } else {
            incoming_host_.window.RequestRedraw();
        }
    };
    cb.on_key = [this](std::uint32_t vk, bool down, bool, bool, bool) {
        incoming_dialog_.OnKey(vk, down);
        if (incoming_dialog_.ShouldClose()) {
            CloseSecondaryHost(incoming_host_);
        }
    };
    cb.on_destroyed = [this]() {
        if (!incoming_dialog_.ShouldClose()) {
            session_.RespondTransfer(incoming_dialog_.RequestId(),
                                     ReceiveDecision::Decline("Closed"));
        }
        incoming_host_.active = false;
        incoming_host_.backend.Shutdown();
    };

    EnsureSecondaryHost(incoming_host_,
                        is_text ? "Incoming Text" : "Incoming Transfer", 460,
                        is_text ? 260 : 320, std::move(cb), false);
}

void PigeonApp::OpenPairDialog(const PendingRequestSnapshot& req) {
    pair_dialog_.Open(req, [this](std::uint64_t id, bool accepted) {
        session_.RespondPair(id, accepted);
    });

    UiWindowCallbacks cb{};
    cb.on_resize = [this](int w, int h, bool min) {
        if (!min && w > 0 && h > 0) {
            pair_host_.backend.Resize(w, h);
            pair_host_.window.RequestRedraw();
        }
    };
    cb.on_paint = [this]() {
        if (!pair_host_.active || !pair_host_.backend.IsReady()) {
            return;
        }
        SkCanvas* c = pair_host_.backend.BeginFrame();
        if (c == nullptr) {
            return;
        }
        const float dpi = std::max(1.0F, pair_host_.window.DpiScale());
        c->save();
        c->scale(dpi, dpi);
        pair_dialog_.Render(c, static_cast<float>(pair_host_.backend.Width()) / dpi,
                            static_cast<float>(pair_host_.backend.Height()) / dpi, font_body_,
                            font_small_, font_header_, palette_);
        c->restore();
        pair_host_.backend.EndFrame();
    };
    cb.on_mouse_move = [this](float x, float y) {
        const float dpi = std::max(1.0F, pair_host_.window.DpiScale());
        pair_dialog_.OnMouseMove(x / dpi, y / dpi);
        pair_host_.window.RequestRedraw();
    };
    cb.on_mouse_button = [this](MouseButton, bool down, float x, float y, bool, bool) {
        const float dpi = std::max(1.0F, pair_host_.window.DpiScale());
        pair_dialog_.OnMouseButton(down, x / dpi, y / dpi);
        if (pair_dialog_.ShouldClose()) {
            CloseSecondaryHost(pair_host_);
        } else {
            pair_host_.window.RequestRedraw();
        }
    };
    cb.on_key = [this](std::uint32_t vk, bool down, bool, bool, bool) {
        pair_dialog_.OnKey(vk, down);
        if (pair_dialog_.ShouldClose()) {
            CloseSecondaryHost(pair_host_);
        }
    };
    cb.on_destroyed = [this]() {
        if (!pair_dialog_.ShouldClose()) {
            session_.RespondPair(pair_dialog_.RequestId(), false);
        }
        pair_host_.active = false;
        pair_host_.backend.Shutdown();
    };

    EnsureSecondaryHost(pair_host_, "Pair Device", 400, 240, std::move(cb), false);
}

void PigeonApp::OpenAddDeviceWindow() {
    add_device_dialog_.Open([this](std::string_view ip, std::uint16_t port, std::string name,
                                   std::optional<Fingerprint> expected_fp) {
        auto res = session_.AddPeerByIp(ip, port, name, expected_fp);
        if (!res) {
            return res.error().message;
        }
        if (expected_fp.has_value()) {
            if (auto parsed_ip = IpAddress::Parse(ip); parsed_ip.has_value()) {
                (void)session_.RequestPair(Endpoint{*parsed_ip, port},
                                           name.empty() ? std::string(ip) : std::move(name),
                                           expected_fp);
            }
        }
        return std::string{};
    });

    UiWindowCallbacks cb{};
    cb.on_resize = [this](int w, int h, bool min) {
        if (!min && w > 0 && h > 0) {
            add_device_host_.backend.Resize(w, h);
            add_device_host_.window.RequestRedraw();
        }
    };
    cb.on_paint = [this]() {
        if (!add_device_host_.active || !add_device_host_.backend.IsReady()) {
            return;
        }
        SkCanvas* c = add_device_host_.backend.BeginFrame();
        if (c == nullptr) {
            return;
        }
        const float dpi = std::max(1.0F, add_device_host_.window.DpiScale());
        c->save();
        c->scale(dpi, dpi);
        add_device_dialog_.Render(c, static_cast<float>(add_device_host_.backend.Width()) / dpi,
                                  static_cast<float>(add_device_host_.backend.Height()) / dpi,
                                  font_body_, font_small_, palette_, cursor_visible_);
        c->restore();
        add_device_host_.backend.EndFrame();
    };
    cb.on_mouse_move = [this](float x, float y) {
        const float dpi = std::max(1.0F, add_device_host_.window.DpiScale());
        add_device_dialog_.OnMouseMove(x / dpi, y / dpi);
        add_device_host_.window.RequestRedraw();
    };
    cb.on_mouse_button = [this](MouseButton, bool down, float x, float y, bool, bool) {
        const float dpi = std::max(1.0F, add_device_host_.window.DpiScale());
        add_device_dialog_.OnMouseButton(down, x / dpi, y / dpi);
        if (add_device_dialog_.ShouldClose()) {
            CloseSecondaryHost(add_device_host_);
        } else {
            add_device_host_.window.RequestRedraw();
        }
    };
    cb.on_key = [this](std::uint32_t vk, bool down, bool ctrl, bool shift, bool) {
        if (ctrl && down && vk == 'V') {
            add_device_dialog_.InsertText(add_device_host_.window.GetClipboardText());
            add_device_host_.window.RequestRedraw();
            return;
        }
        add_device_dialog_.OnKey(vk, down, ctrl, shift);
        if (add_device_dialog_.ShouldClose()) {
            CloseSecondaryHost(add_device_host_);
        } else {
            add_device_host_.window.RequestRedraw();
        }
    };
    cb.on_char = [this](std::uint32_t cp) {
        add_device_dialog_.OnChar(cp);
        add_device_host_.window.RequestRedraw();
    };
    cb.on_destroyed = [this]() {
        add_device_host_.active = false;
        add_device_host_.backend.Shutdown();
    };

    EnsureSecondaryHost(add_device_host_, "Add Device by IP", 380, 250, std::move(cb), false);
}

void PigeonApp::OpenQrCodeWindow() {
    const auto ifaces = EnumerateNetworkInterfaces();
    const std::uint16_t port = snapshot_ ? snapshot_->tcp_port : settings_.listen_port;
    const auto id = session_.Identity();
    const std::string name = snapshot_ ? snapshot_->device_name : settings_.device_name;
    qr_dialog_.Open(ifaces, port, id.fingerprint, name, [this](std::string_view uri) {
        qr_host_.window.SetClipboardText(uri);
    });

    UiWindowCallbacks cb{};
    cb.on_resize = [this](int w, int h, bool min) {
        if (!min && w > 0 && h > 0) {
            qr_host_.backend.Resize(w, h);
            qr_host_.window.RequestRedraw();
        }
    };
    cb.on_paint = [this]() {
        if (!qr_host_.active || !qr_host_.backend.IsReady()) {
            return;
        }
        SkCanvas* c = qr_host_.backend.BeginFrame();
        if (c == nullptr) {
            return;
        }
        const float dpi = std::max(1.0F, qr_host_.window.DpiScale());
        c->save();
        c->scale(dpi, dpi);
        qr_dialog_.Render(c, static_cast<float>(qr_host_.backend.Width()) / dpi,
                          static_cast<float>(qr_host_.backend.Height()) / dpi, font_body_,
                          font_small_, font_header_, palette_);
        c->restore();
        qr_host_.backend.EndFrame();
    };
    cb.on_mouse_move = [this](float x, float y) {
        const float dpi = std::max(1.0F, qr_host_.window.DpiScale());
        qr_dialog_.OnMouseMove(x / dpi, y / dpi);
        qr_host_.window.RequestRedraw();
    };
    cb.on_mouse_button = [this](MouseButton, bool down, float x, float y, bool, bool) {
        const float dpi = std::max(1.0F, qr_host_.window.DpiScale());
        qr_dialog_.OnMouseButton(down, x / dpi, y / dpi);
        if (qr_dialog_.ShouldClose()) {
            CloseSecondaryHost(qr_host_);
        } else {
            qr_host_.window.RequestRedraw();
        }
    };
    cb.on_key = [this](std::uint32_t vk, bool down, bool, bool, bool) {
        if (qr_dialog_.OnKey(vk, down)) {
            if (qr_dialog_.ShouldClose()) {
                CloseSecondaryHost(qr_host_);
            } else {
                qr_host_.window.RequestRedraw();
            }
        }
    };
    cb.on_destroyed = [this]() {
        qr_host_.active = false;
        qr_host_.backend.Shutdown();
    };

    EnsureSecondaryHost(qr_host_, "My QR Code", 360, 440, std::move(cb), false);
}

void PigeonApp::OpenWebShareWindow() {
    const auto ifaces = EnumerateNetworkInterfaces();
    const std::string name = snapshot_ ? snapshot_->device_name : settings_.device_name;
    web_share_dialog_.Open(
        ifaces, name, settings_.download_dir, settings_.data_dir,
        [this](std::string_view url) { web_share_host_.window.SetClipboardText(url); },
        [this](std::function<void(std::vector<std::filesystem::path>)> on_done) {
            web_share_host_.window.PickFilesAsync(
                [this, on_done = std::move(on_done)](std::vector<std::filesystem::path> paths) {
                    on_done(std::move(paths));
                    web_share_host_.window.RequestRedraw();
                });
        },
        [this](std::function<void(std::optional<std::filesystem::path>)> on_done) {
            web_share_host_.window.PickFolderAsync(
                "Select Folder to Share",
                [this, on_done = std::move(on_done)](std::optional<std::filesystem::path> folder) {
                    on_done(std::move(folder));
                    web_share_host_.window.RequestRedraw();
                });
        },
        [this]() { window_.PostWake(); }, session_.SendLimiter(), session_.ReceiveLimiter());

    UiWindowCallbacks cb{};
    cb.on_resize = [this](int w, int h, bool min) {
        if (!min && w > 0 && h > 0) {
            web_share_host_.backend.Resize(w, h);
            web_share_host_.window.RequestRedraw();
        }
    };
    cb.on_paint = [this]() {
        if (!web_share_host_.active || !web_share_host_.backend.IsReady()) {
            return;
        }
        SkCanvas* c = web_share_host_.backend.BeginFrame();
        if (c == nullptr) {
            return;
        }
        const float dpi = std::max(1.0F, web_share_host_.window.DpiScale());
        c->save();
        c->scale(dpi, dpi);
        web_share_dialog_.Render(c, static_cast<float>(web_share_host_.backend.Width()) / dpi,
                                 static_cast<float>(web_share_host_.backend.Height()) / dpi,
                                 font_body_, font_small_, font_header_, palette_);
        c->restore();
        web_share_host_.backend.EndFrame();
    };
    cb.on_mouse_move = [this](float x, float y) {
        const float dpi = std::max(1.0F, web_share_host_.window.DpiScale());
        web_share_dialog_.OnMouseMove(x / dpi, y / dpi);
        web_share_host_.window.RequestRedraw();
    };
    cb.on_mouse_button = [this](MouseButton, bool down, float x, float y, bool, bool) {
        const float dpi = std::max(1.0F, web_share_host_.window.DpiScale());
        web_share_dialog_.OnMouseButton(down, x / dpi, y / dpi);
        if (web_share_dialog_.ShouldClose()) {
            CloseSecondaryHost(web_share_host_);
        } else {
            web_share_host_.window.RequestRedraw();
        }
    };
    cb.on_key = [this](std::uint32_t vk, bool down, bool, bool, bool) {
        if (web_share_dialog_.OnKey(vk, down)) {
            if (web_share_dialog_.ShouldClose()) {
                CloseSecondaryHost(web_share_host_);
            } else {
                web_share_host_.window.RequestRedraw();
            }
        }
    };
    cb.on_destroyed = [this]() {
        web_share_dialog_.Close();
        web_share_host_.active = false;
        web_share_host_.backend.Shutdown();
    };

    EnsureSecondaryHost(web_share_host_, "Web Share", 420, 616, std::move(cb), false);
}

void PigeonApp::OpenSendFilesWindow(std::vector<std::filesystem::path> paths) {
    if (paths.empty()) {
        return;
    }
    if (send_files_host_.active && send_files_host_.window.IsCreated()) {
        send_files_dialog_.AddPaths(paths);
        send_files_host_.window.ShowAndRestore();
        send_files_host_.window.RequestRedraw();
        return;
    }

    std::vector<PeerSnapshot> peers = snapshot_ ? snapshot_->peers : std::vector<PeerSnapshot>{};
    send_files_dialog_.Open(
        std::move(paths), std::move(peers),
        [this](std::vector<PeerSnapshot> target_peers, std::vector<std::filesystem::path> out_paths) {
            (void)session_.SendFilesToPeers(target_peers, out_paths);
        });

    UiWindowCallbacks cb{};
    cb.on_resize = [this](int w, int h, bool min) {
        if (!min && w > 0 && h > 0) {
            send_files_host_.backend.Resize(w, h);
            send_files_host_.window.RequestRedraw();
        }
    };
    cb.on_paint = [this]() {
        if (!send_files_host_.active || !send_files_host_.backend.IsReady()) {
            return;
        }
        SkCanvas* c = send_files_host_.backend.BeginFrame();
        if (c == nullptr) {
            return;
        }
        const float dpi = std::max(1.0F, send_files_host_.window.DpiScale());
        c->save();
        c->scale(dpi, dpi);
        send_files_dialog_.Render(c, static_cast<float>(send_files_host_.backend.Width()) / dpi,
                                  static_cast<float>(send_files_host_.backend.Height()) / dpi,
                                  font_body_, font_small_, font_header_, palette_);
        c->restore();
        send_files_host_.backend.EndFrame();
    };
    cb.on_mouse_move = [this](float x, float y) {
        const float dpi = std::max(1.0F, send_files_host_.window.DpiScale());
        send_files_dialog_.OnMouseMove(x / dpi, y / dpi);
        send_files_host_.window.RequestRedraw();
    };
    cb.on_mouse_button = [this](MouseButton, bool down, float x, float y, bool, bool) {
        const float dpi = std::max(1.0F, send_files_host_.window.DpiScale());
        send_files_dialog_.OnMouseButton(down, x / dpi, y / dpi);
        if (send_files_dialog_.ShouldClose()) {
            CloseSecondaryHost(send_files_host_);
        } else {
            send_files_host_.window.RequestRedraw();
        }
    };
    cb.on_mouse_wheel = [this](float dy, float, float, bool) {
        send_files_dialog_.OnMouseWheel(dy);
        send_files_host_.window.RequestRedraw();
    };
    cb.on_key = [this](std::uint32_t vk, bool down, bool, bool, bool) {
        if (send_files_dialog_.OnKey(vk, down)) {
            if (send_files_dialog_.ShouldClose()) {
                CloseSecondaryHost(send_files_host_);
            } else {
                send_files_host_.window.RequestRedraw();
            }
        }
    };
    cb.on_destroyed = [this]() {
        send_files_host_.active = false;
        send_files_host_.backend.Shutdown();
    };

    EnsureSecondaryHost(send_files_host_, "Send with Pigeon", 440, 340, std::move(cb), true,
                        false);
}

void PigeonApp::OpenSettingsWindow() {
    SettingsDialogPlatformConfig plat_cfg{};
    plat_cfg.startup_label = std::string(StartAtLoginLabel());
    plat_cfg.show_context_menu_option = SupportsContextMenuToggle();
#ifdef _WIN32
    plat_cfg.download_dir_placeholder = "Downloads\\Pigeon";
#else
    plat_cfg.download_dir_placeholder = "Downloads/Pigeon";
#endif
    settings_dialog_.Open(
        settings_, IsStartAtLoginEnabled(), IsContextMenuEnabled(),
        session_.PartialCacheStatsNow(), std::move(plat_cfg),
        [this](SessionSettings updated, bool start_at_login, bool context_menu) {
            settings_ = updated;
            ApplyThemeMode(settings_.theme_mode);
            window_.SetTrayDiscoverableChecked(settings_.stay_discoverable_in_tray);
            (void)session_.UpdateSettings(settings_);
            (void)SetStartAtLoginEnabled(start_at_login);
            (void)SetContextMenuEnabled(context_menu);
        },
        [this](std::function<void(std::optional<std::filesystem::path>)> on_done) {
            settings_host_.window.PickFolderAsync(
                "Select Download Folder",
                [this, on_done = std::move(on_done)](std::optional<std::filesystem::path> folder) {
                    on_done(std::move(folder));
                    settings_host_.window.RequestRedraw();
                });
        },
        [this]() { return session_.ClearPartialCache(); });

    UiWindowCallbacks cb{};
    cb.on_resize = [this](int w, int h, bool min) {
        if (!min && w > 0 && h > 0) {
            settings_host_.backend.Resize(w, h);
            settings_host_.window.RequestRedraw();
        }
    };
    cb.on_paint = [this]() {
        if (!settings_host_.active || !settings_host_.backend.IsReady()) {
            return;
        }
        SkCanvas* c = settings_host_.backend.BeginFrame();
        if (c == nullptr) {
            return;
        }
        const float dpi = std::max(1.0F, settings_host_.window.DpiScale());
        c->save();
        c->scale(dpi, dpi);
        settings_dialog_.Render(c, static_cast<float>(settings_host_.backend.Width()) / dpi,
                                static_cast<float>(settings_host_.backend.Height()) / dpi,
                                font_body_, font_small_, palette_, cursor_visible_);
        c->restore();
        settings_host_.backend.EndFrame();
    };
    cb.on_mouse_move = [this](float x, float y) {
        const float dpi = std::max(1.0F, settings_host_.window.DpiScale());
        settings_dialog_.OnMouseMove(x / dpi, y / dpi);
        settings_host_.window.RequestRedraw();
    };
    cb.on_mouse_button = [this](MouseButton, bool down, float x, float y, bool, bool) {
        const float dpi = std::max(1.0F, settings_host_.window.DpiScale());
        settings_dialog_.OnMouseButton(down, x / dpi, y / dpi);
        if (settings_dialog_.ShouldClose()) {
            CloseSecondaryHost(settings_host_);
        } else {
            settings_host_.window.RequestRedraw();
        }
    };
    cb.on_key = [this](std::uint32_t vk, bool down, bool ctrl, bool shift, bool) {
        settings_dialog_.OnKey(vk, down, ctrl, shift);
        if (settings_dialog_.ShouldClose()) {
            CloseSecondaryHost(settings_host_);
        } else {
            settings_host_.window.RequestRedraw();
        }
    };
    cb.on_char = [this](std::uint32_t cp) {
        settings_dialog_.OnChar(cp);
        settings_host_.window.RequestRedraw();
    };
    cb.on_destroyed = [this]() {
        settings_host_.active = false;
        settings_host_.backend.Shutdown();
    };

    EnsureSecondaryHost(settings_host_, "Pigeon Settings", 460, 532, std::move(cb), false);
}

void PigeonApp::OpenAboutWindow() {
    const std::string fp_hex =
        snapshot_ ? FingerprintToHex(snapshot_->self_fingerprint) : std::string{};
    about_dialog_.Open(fp_hex, [this](std::string_view text) {
        about_host_.window.SetClipboardText(text);
    });

    UiWindowCallbacks cb{};
    cb.on_resize = [this](int w, int h, bool min) {
        if (!min && w > 0 && h > 0) {
            about_host_.backend.Resize(w, h);
            about_host_.window.RequestRedraw();
        }
    };
    cb.on_paint = [this]() {
        if (!about_host_.active || !about_host_.backend.IsReady()) {
            return;
        }
        SkCanvas* c = about_host_.backend.BeginFrame();
        if (c == nullptr) {
            return;
        }
        const float dpi = std::max(1.0F, about_host_.window.DpiScale());
        c->save();
        c->scale(dpi, dpi);
        about_dialog_.Render(c, static_cast<float>(about_host_.backend.Width()) / dpi,
                             static_cast<float>(about_host_.backend.Height()) / dpi, font_body_,
                             font_small_, font_header_, palette_);
        c->restore();
        about_host_.backend.EndFrame();
    };
    cb.on_mouse_move = [this](float x, float y) {
        const float dpi = std::max(1.0F, about_host_.window.DpiScale());
        about_dialog_.OnMouseMove(x / dpi, y / dpi);
        about_host_.window.RequestRedraw();
    };
    cb.on_mouse_button = [this](MouseButton, bool down, float x, float y, bool, bool) {
        const float dpi = std::max(1.0F, about_host_.window.DpiScale());
        about_dialog_.OnMouseButton(down, x / dpi, y / dpi);
        if (about_dialog_.ShouldClose()) {
            CloseSecondaryHost(about_host_);
        } else {
            about_host_.window.RequestRedraw();
        }
    };
    cb.on_key = [this](std::uint32_t vk, bool down, bool, bool, bool) {
        about_dialog_.OnKey(vk, down);
        if (about_dialog_.ShouldClose()) {
            CloseSecondaryHost(about_host_);
        }
    };
    cb.on_destroyed = [this]() {
        about_host_.active = false;
        about_host_.backend.Shutdown();
    };

    EnsureSecondaryHost(about_host_, "About Pigeon", 460, 210, std::move(cb), false);
}

void PigeonApp::TriggerSendText(std::optional<std::size_t> peer_idx) {
    const auto targets = ResolveTargetPeers(peer_idx);
    if (targets.empty()) {
        return;
    }
    const std::string target_label =
        targets.size() == 1U ? targets.front().device_name
                             : std::format("{} devices", targets.size());
    const std::string initial_clip = window_.GetClipboardText();

    send_text_dialog_.Open(
        target_label, initial_clip,
        [this]() { return send_text_host_.window.GetClipboardText(); },
        [this, targets](std::string text) {
            (void)session_.SendTextToPeers(targets, text);
        });

    UiWindowCallbacks cb{};
    cb.on_resize = [this](int w, int h, bool min) {
        if (!min && w > 0 && h > 0) {
            send_text_host_.backend.Resize(w, h);
            send_text_host_.window.RequestRedraw();
        }
    };
    cb.on_paint = [this]() {
        if (!send_text_host_.active || !send_text_host_.backend.IsReady()) {
            return;
        }
        SkCanvas* c = send_text_host_.backend.BeginFrame();
        if (c == nullptr) {
            return;
        }
        const float dpi = std::max(1.0F, send_text_host_.window.DpiScale());
        c->save();
        c->scale(dpi, dpi);
        send_text_dialog_.Render(c, static_cast<float>(send_text_host_.backend.Width()) / dpi,
                                 static_cast<float>(send_text_host_.backend.Height()) / dpi,
                                 font_body_, font_small_, font_header_, palette_, cursor_visible_);
        c->restore();
        send_text_host_.backend.EndFrame();
    };
    cb.on_mouse_move = [this](float x, float y) {
        const float dpi = std::max(1.0F, send_text_host_.window.DpiScale());
        send_text_dialog_.OnMouseMove(x / dpi, y / dpi);
        send_text_host_.window.RequestRedraw();
    };
    cb.on_mouse_button = [this](MouseButton, bool down, float x, float y, bool, bool) {
        const float dpi = std::max(1.0F, send_text_host_.window.DpiScale());
        send_text_dialog_.OnMouseButton(down, x / dpi, y / dpi);
        if (send_text_dialog_.ShouldClose()) {
            CloseSecondaryHost(send_text_host_);
        } else {
            send_text_host_.window.RequestRedraw();
        }
    };
    cb.on_key = [this](std::uint32_t vk, bool down, bool ctrl, bool shift, bool) {
        send_text_dialog_.OnKey(vk, down, ctrl, shift);
        if (send_text_dialog_.ShouldClose()) {
            CloseSecondaryHost(send_text_host_);
        } else {
            send_text_host_.window.RequestRedraw();
        }
    };
    cb.on_char = [this](std::uint32_t cp) {
        send_text_dialog_.OnChar(cp);
        send_text_host_.window.RequestRedraw();
    };
    cb.on_destroyed = [this]() {
        send_text_host_.active = false;
        send_text_host_.backend.Shutdown();
    };

    EnsureSecondaryHost(send_text_host_, "Send Text", 440, 220, std::move(cb), false);
}

namespace {
[[nodiscard]] std::optional<std::filesystem::path> SelectedFilePath(
    const SessionSnapshot* snap, bool is_transfers, bool is_history,
    std::optional<std::size_t> row) {
    if (snap == nullptr || !row.has_value()) {
        return std::nullopt;
    }
    if (is_transfers && *row < snap->transfers.size()) {
        const auto& tx = snap->transfers[*row];
        if (!tx.saved_paths.empty()) {
            return tx.saved_paths.front();
        }
    } else if (is_history && *row < snap->history.size()) {
        const auto& h = snap->history[*row];
        if (!h.primary_path.empty()) {
            return Utf8ToPath(h.primary_path);
        }
    }
    return std::nullopt;
}
} // namespace

void PigeonApp::TriggerOpenSelectedFile() {
    if (const auto path = SelectedFilePath(
            snapshot_.get(), active_section_ == SidebarSection::Transfers,
            active_section_ == SidebarSection::History, selected_row_);
        path.has_value()) {
        window_.OpenFileDefault(*path);
    }
}

void PigeonApp::TriggerRevealSelectedFile() {
    if (const auto path = SelectedFilePath(
            snapshot_.get(), active_section_ == SidebarSection::Transfers,
            active_section_ == SidebarSection::History, selected_row_);
        path.has_value()) {
        window_.RevealInFileManager(*path);
    }
}

void PigeonApp::TriggerCopySelectedText(bool open_url) {
    if (!snapshot_ || !selected_row_.has_value()) {
        return;
    }
    std::string text;
    if (active_section_ == SidebarSection::Transfers &&
        *selected_row_ < snapshot_->transfers.size()) {
        const auto& tx = snapshot_->transfers[*selected_row_];
        if (tx.is_text) {
            text = tx.text_content;
        }
    } else if (active_section_ == SidebarSection::History &&
               *selected_row_ < snapshot_->history.size()) {
        const auto& h = snapshot_->history[*selected_row_];
        if (h.is_text) {
            text = h.text_content;
        }
    }
    if (text.empty()) {
        return;
    }
    window_.SetClipboardText(text);
    if (open_url && IsHttpUrl(text)) {
        window_.OpenUrlDefault(text);
    }
}

} // namespace pigeon

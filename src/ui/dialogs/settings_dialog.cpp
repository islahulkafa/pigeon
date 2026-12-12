#include "ui/dialogs/settings_dialog.hpp"

#include "ui/widgets/widgets.hpp"

#include <array>
#include <cstdlib>
#include <format>

namespace pigeon {

namespace {

constexpr std::array<std::uint64_t, 5> kSpeedLimitPresetsBps = {
    0ULL,
    5ULL * 1024ULL * 1024ULL,
    10ULL * 1024ULL * 1024ULL,
    25ULL * 1024ULL * 1024ULL,
    50ULL * 1024ULL * 1024ULL,
};

void InitSpeedLimitControl(std::uint64_t bps, DropdownState& dd, TextInputState& custom_in) {
    dd.Close();
    dd.options = {"Unlimited", "5 MB/s", "10 MB/s", "25 MB/s", "50 MB/s", "Custom..."};
    custom_in.placeholder = "MB/s";
    custom_in.Blur();
    for (std::size_t i = 0; i < kSpeedLimitPresetsBps.size(); ++i) {
        if (kSpeedLimitPresetsBps[i] == bps) {
            dd.selected_index = i;
            custom_in.SetText("");
            return;
        }
    }
    dd.selected_index = kSpeedLimitPresetsBps.size();
    const double mbps = static_cast<double>(bps) / (1024.0 * 1024.0);
    custom_in.SetText(std::format("{:.1f}", mbps));
}

[[nodiscard]] std::uint64_t ReadSpeedLimitControl(const DropdownState& dd,
                                                  const TextInputState& custom_in) noexcept {
    if (dd.selected_index < kSpeedLimitPresetsBps.size()) {
        return kSpeedLimitPresetsBps[dd.selected_index];
    }
    const double mbps = std::strtod(custom_in.text.c_str(), nullptr);
    if (mbps <= 0.0) {
        return 0ULL;
    }
    return static_cast<std::uint64_t>(mbps * 1024.0 * 1024.0);
}

} // namespace

void SettingsDialog::Open(
    const SessionSettings& current, bool start_with_windows, bool explorer_menu,
    PartialCacheStats partial_stats, SettingsDialogPlatformConfig platform_cfg,
    std::function<void(SessionSettings, bool, bool)> on_save,
    std::function<void(std::function<void(std::optional<std::filesystem::path>)>)>
        on_browse_folder,
    std::function<PartialCacheStats()> on_clear_partial_cache) {
    draft_ = current;
    partial_stats_ = partial_stats;
    platform_cfg_ = std::move(platform_cfg);
    start_with_windows_ = start_with_windows;
    explorer_menu_ = explorer_menu;
    on_save_ = std::move(on_save);
    on_browse_ = std::move(on_browse_folder);
    on_clear_partial_ = std::move(on_clear_partial_cache);
    name_input_.placeholder = "Device Name";
    name_input_.SetText(current.device_name);
    name_input_.Focus(false);
    dir_input_.placeholder = platform_cfg_.download_dir_placeholder;
    dir_input_.SetText(PathToUtf8(current.download_dir));
    dir_input_.Blur();

    theme_dropdown_.Close();
    theme_dropdown_.options = {"System", "Dark", "Light"};
    theme_dropdown_.selected_index = static_cast<std::size_t>(current.theme_mode);
    InitSpeedLimitControl(current.send_speed_limit_bps, send_limit_dropdown_, send_custom_input_);
    InitSpeedLimitControl(current.receive_speed_limit_bps, recv_limit_dropdown_, recv_custom_input_);
    close_requested_ = false;
}

TextInputState* SettingsDialog::FocusedInput() noexcept {
    if (name_input_.focused) {
        return &name_input_;
    }
    if (dir_input_.focused) {
        return &dir_input_;
    }
    if (send_custom_input_.focused) {
        return &send_custom_input_;
    }
    if (recv_custom_input_.focused) {
        return &recv_custom_input_;
    }
    return nullptr;
}

void SettingsDialog::Render(SkCanvas* canvas, float w, float h, const SkFont& font_body,
                            const SkFont& font_small, const ThemePalette& palette,
                            bool show_cursor) {
    canvas->clear(ToSkColor(palette.bg_surface));

    const UiRect body = ComputeDialogBodyRect(w, h);
    float y = body.y + 4.0F;

    DrawTextBox(canvas, "Device Name", font_small, palette.text_secondary,
                SkRect::MakeXYWH(body.x, y, body.w, 16.0F));
    y += 18.0F;
    name_rect_ = SkRect::MakeXYWH(body.x, y, body.w, DialogMetrics::kInputH);
    DrawTextInput(canvas, name_rect_, name_input_, font_body, palette, show_cursor);
    y += DialogMetrics::kInputH + 12.0F;

    DrawTextBox(canvas, "Save to", font_small, palette.text_secondary,
                SkRect::MakeXYWH(body.x, y, body.w, 16.0F));
    y += 18.0F;
    const float browse_w = 78.0F;
    dir_rect_ = SkRect::MakeXYWH(body.x, y, body.w - browse_w - 8.0F, DialogMetrics::kInputH);
    browse_rect_ = SkRect::MakeXYWH(dir_rect_.right() + 8.0F, y, browse_w, DialogMetrics::kInputH);
    DrawTextInput(canvas, dir_rect_, dir_input_, font_body, palette, show_cursor);
    DrawToolbarButton(canvas, browse_rect_, "Browse...", font_small, palette,
                      browse_rect_.contains(mouse_x_, mouse_y_), false, true);
    y += DialogMetrics::kInputH + 14.0F;

    tray_check_rect_ = SkRect::MakeXYWH(body.x, y, body.w, 22.0F);
    DrawCheckbox(canvas, tray_check_rect_, draft_.stay_discoverable_in_tray,
                 "Stay discoverable in tray", font_body, palette);
    y += 28.0F;

    auto_accept_rect_ = SkRect::MakeXYWH(body.x, y, body.w, 22.0F);
    DrawCheckbox(canvas, auto_accept_rect_, draft_.auto_accept_trusted,
                 "Auto-accept from paired devices", font_body, palette);
    y += 28.0F;

    clipboard_sync_rect_ = SkRect::MakeXYWH(body.x, y, body.w, 22.0F);
    DrawCheckbox(canvas, clipboard_sync_rect_, draft_.clipboard_sync_enabled,
                 "Sync clipboard with paired devices", font_body, palette);
    y += 28.0F;

    startup_check_rect_ = SkRect::MakeXYWH(body.x, y, body.w, 22.0F);
    DrawCheckbox(canvas, startup_check_rect_, start_with_windows_, platform_cfg_.startup_label,
                 font_body, palette);
    y += 28.0F;

    if (platform_cfg_.show_context_menu_option) {
        explorer_check_rect_ = SkRect::MakeXYWH(body.x, y, body.w, 22.0F);
        DrawCheckbox(canvas, explorer_check_rect_, explorer_menu_,
                     "Add to Explorer context menu", font_body, palette);
        y += 32.0F;
    } else {
        explorer_check_rect_ = SkRect::MakeEmpty();
        y += 4.0F;
    }

    DrawTextBox(canvas, "Theme", font_small, palette.text_secondary,
                SkRect::MakeXYWH(body.x, y, body.w, 16.0F));
    y += 18.0F;
    theme_rect_ = SkRect::MakeXYWH(body.x, y, 180.0F, DialogMetrics::kInputH);
    const std::string_view theme_label =
        theme_dropdown_.selected_index < theme_dropdown_.options.size()
            ? std::string_view(theme_dropdown_.options[theme_dropdown_.selected_index])
            : std::string_view("System");
    DrawDropdownTrigger(canvas, theme_rect_, theme_label, font_body, palette,
                        theme_rect_.contains(mouse_x_, mouse_y_), theme_dropdown_.open);
    y += DialogMetrics::kInputH + 12.0F;

    const float half_w = (body.w - 12.0F) * 0.5F;
    DrawTextBox(canvas, "Send Speed Limit", font_small, palette.text_secondary,
                SkRect::MakeXYWH(body.x, y, half_w, 16.0F));
    DrawTextBox(canvas, "Receive Speed Limit", font_small, palette.text_secondary,
                SkRect::MakeXYWH(body.x + half_w + 12.0F, y, half_w, 16.0F));
    y += 18.0F;

    const bool send_custom = send_limit_dropdown_.selected_index == kSpeedLimitPresetsBps.size();
    const bool recv_custom = recv_limit_dropdown_.selected_index == kSpeedLimitPresetsBps.size();
    const float custom_w = 66.0F;
    send_limit_rect_ =
        SkRect::MakeXYWH(body.x, y, send_custom ? (half_w - custom_w - 6.0F) : half_w,
                         DialogMetrics::kInputH);
    send_custom_rect_ = send_custom
                            ? SkRect::MakeXYWH(send_limit_rect_.right() + 6.0F, y, custom_w,
                                               DialogMetrics::kInputH)
                            : SkRect::MakeEmpty();
    const float recv_x = body.x + half_w + 12.0F;
    recv_limit_rect_ =
        SkRect::MakeXYWH(recv_x, y, recv_custom ? (half_w - custom_w - 6.0F) : half_w,
                         DialogMetrics::kInputH);
    recv_custom_rect_ = recv_custom
                            ? SkRect::MakeXYWH(recv_limit_rect_.right() + 6.0F, y, custom_w,
                                               DialogMetrics::kInputH)
                            : SkRect::MakeEmpty();

    const std::string_view send_label =
        send_limit_dropdown_.selected_index < send_limit_dropdown_.options.size()
            ? std::string_view(send_limit_dropdown_.options[send_limit_dropdown_.selected_index])
            : std::string_view("Unlimited");
    DrawDropdownTrigger(canvas, send_limit_rect_, send_label, font_body, palette,
                        send_limit_rect_.contains(mouse_x_, mouse_y_), send_limit_dropdown_.open);
    if (send_custom) {
        DrawTextInput(canvas, send_custom_rect_, send_custom_input_, font_body, palette, show_cursor);
    }

    const std::string_view recv_label =
        recv_limit_dropdown_.selected_index < recv_limit_dropdown_.options.size()
            ? std::string_view(recv_limit_dropdown_.options[recv_limit_dropdown_.selected_index])
            : std::string_view("Unlimited");
    DrawDropdownTrigger(canvas, recv_limit_rect_, recv_label, font_body, palette,
                        recv_limit_rect_.contains(mouse_x_, mouse_y_), recv_limit_dropdown_.open);
    if (recv_custom) {
        DrawTextInput(canvas, recv_custom_rect_, recv_custom_input_, font_body, palette, show_cursor);
    }
    y += DialogMetrics::kInputH + 14.0F;

    const float clear_w = 78.0F;
    const std::string partial_text =
        partial_stats_.file_count == 0U
            ? std::string("Partial downloads: None")
            : std::format("Partial downloads: {} ({})", FormatBytes(partial_stats_.total_bytes),
                          FormatCount(partial_stats_.file_count, "file", "files"));
    DrawTextBox(canvas, partial_text, font_small, palette.text_secondary,
                SkRect::MakeXYWH(body.x, y + 6.0F, body.w - clear_w - 8.0F, 18.0F));
    clear_partial_rect_ = SkRect::MakeXYWH(body.x + body.w - clear_w, y, clear_w, 28.0F);
    DrawToolbarButton(canvas, clear_partial_rect_, "Clear", font_small, palette,
                      clear_partial_rect_.contains(mouse_x_, mouse_y_), false,
                      partial_stats_.file_count > 0U || partial_stats_.total_bytes > 0U);

    DrawClassicDialogFooter(canvas, w, h, palette);
    const auto [primary_ui, cancel_ui] = ComputeDialogFooterButtons(w, h, 92.0F, 88.0F);
    save_rect_ = ToSkRect(primary_ui);
    cancel_rect_ = ToSkRect(cancel_ui);

    DrawToolbarButton(canvas, save_rect_, "Save", font_body, palette,
                      save_rect_.contains(mouse_x_, mouse_y_), false, true, true, false);
    DrawToolbarButton(canvas, cancel_rect_, "Cancel", font_body, palette,
                      cancel_rect_.contains(mouse_x_, mouse_y_), false, true, false, false);

    if (theme_dropdown_.open) {
        LayoutDropdownPopup(theme_dropdown_,
                            UiRect{theme_rect_.left(), theme_rect_.top(), theme_rect_.width(),
                                   theme_rect_.height()},
                            w, h);
        DrawDropdownPopup(canvas, theme_dropdown_, mouse_x_, mouse_y_, font_body, palette);
    }
    if (send_limit_dropdown_.open) {
        LayoutDropdownPopup(send_limit_dropdown_,
                            UiRect{send_limit_rect_.left(), send_limit_rect_.top(),
                                   send_limit_rect_.width(), send_limit_rect_.height()},
                            w, h);
        DrawDropdownPopup(canvas, send_limit_dropdown_, mouse_x_, mouse_y_, font_body, palette);
    }
    if (recv_limit_dropdown_.open) {
        LayoutDropdownPopup(recv_limit_dropdown_,
                            UiRect{recv_limit_rect_.left(), recv_limit_rect_.top(),
                                   recv_limit_rect_.width(), recv_limit_rect_.height()},
                            w, h);
        DrawDropdownPopup(canvas, recv_limit_dropdown_, mouse_x_, mouse_y_, font_body, palette);
    }
}

void SettingsDialog::OnMouseMove(float x, float y) {
    mouse_x_ = x;
    mouse_y_ = y;
}

void SettingsDialog::OnMouseButton(bool down, float x, float y) {
    mouse_x_ = x;
    mouse_y_ = y;
    if (down) {
        return;
    }

    if (theme_dropdown_.open) {
        if (auto hit = theme_dropdown_.HitTestItem(x, y); hit.has_value()) {
            theme_dropdown_.selected_index = *hit;
            draft_.theme_mode = static_cast<ThemeMode>(*hit);
        }
        theme_dropdown_.Close();
        return;
    }
    if (send_limit_dropdown_.open) {
        if (auto hit = send_limit_dropdown_.HitTestItem(x, y); hit.has_value()) {
            send_limit_dropdown_.selected_index = *hit;
            if (*hit == kSpeedLimitPresetsBps.size()) {
                send_custom_input_.Focus(false);
            }
        }
        send_limit_dropdown_.Close();
        return;
    }
    if (recv_limit_dropdown_.open) {
        if (auto hit = recv_limit_dropdown_.HitTestItem(x, y); hit.has_value()) {
            recv_limit_dropdown_.selected_index = *hit;
            if (*hit == kSpeedLimitPresetsBps.size()) {
                recv_custom_input_.Focus(false);
            }
        }
        recv_limit_dropdown_.Close();
        return;
    }

    name_input_.Blur();
    dir_input_.Blur();
    send_custom_input_.Blur();
    recv_custom_input_.Blur();
    if (name_rect_.contains(x, y)) {
        name_input_.Focus(false);
    } else if (dir_rect_.contains(x, y)) {
        dir_input_.Focus(false);
    } else if (!send_custom_rect_.isEmpty() && send_custom_rect_.contains(x, y)) {
        send_custom_input_.Focus(false);
    } else if (!recv_custom_rect_.isEmpty() && recv_custom_rect_.contains(x, y)) {
        recv_custom_input_.Focus(false);
    } else if (browse_rect_.contains(x, y)) {
        if (on_browse_) {
            on_browse_([this](std::optional<std::filesystem::path> picked) {
                if (picked.has_value()) {
                    dir_input_.SetText(PathToUtf8(*picked));
                }
            });
        }
    } else if (tray_check_rect_.contains(x, y)) {
        draft_.stay_discoverable_in_tray = !draft_.stay_discoverable_in_tray;
    } else if (auto_accept_rect_.contains(x, y)) {
        draft_.auto_accept_trusted = !draft_.auto_accept_trusted;
    } else if (clipboard_sync_rect_.contains(x, y)) {
        draft_.clipboard_sync_enabled = !draft_.clipboard_sync_enabled;
    } else if (startup_check_rect_.contains(x, y)) {
        start_with_windows_ = !start_with_windows_;
    } else if (platform_cfg_.show_context_menu_option && explorer_check_rect_.contains(x, y)) {
        explorer_menu_ = !explorer_menu_;
    } else if (theme_rect_.contains(x, y)) {
        theme_dropdown_.open = true;
    } else if (send_limit_rect_.contains(x, y)) {
        send_limit_dropdown_.open = true;
    } else if (recv_limit_rect_.contains(x, y)) {
        recv_limit_dropdown_.open = true;
    } else if (clear_partial_rect_.contains(x, y)) {
        if (on_clear_partial_) {
            partial_stats_ = on_clear_partial_();
        }
    } else if (save_rect_.contains(x, y)) {
        draft_.device_name = name_input_.text;
        draft_.download_dir = std::filesystem::path(
            std::u8string(dir_input_.text.begin(), dir_input_.text.end()));
        draft_.send_speed_limit_bps =
            ReadSpeedLimitControl(send_limit_dropdown_, send_custom_input_);
        draft_.receive_speed_limit_bps =
            ReadSpeedLimitControl(recv_limit_dropdown_, recv_custom_input_);
        close_requested_ = true;
        if (on_save_) {
            on_save_(draft_, start_with_windows_, explorer_menu_);
        }
    } else if (cancel_rect_.contains(x, y)) {
        close_requested_ = true;
    }
}

void SettingsDialog::OnKey(std::uint32_t vk, bool down, bool ctrl, bool shift) {
    if (!down) {
        return;
    }
    if (vk == 0x1B) {
        close_requested_ = true;
        return;
    }
    if (vk == 0x09) {
        TextInputState* list[] = {&name_input_, &dir_input_};
        CycleTextInputFocus(list, shift);
        return;
    }
    auto* inp = FocusedInput();
    if (inp == nullptr) {
        return;
    }
    if (vk == 0x08) {
        inp->Backspace();
    } else if (vk == 0x2E) {
        inp->DeleteForward();
    } else if (vk == 0x25) {
        inp->MoveLeft(shift);
    } else if (vk == 0x27) {
        inp->MoveRight(shift);
    } else if (ctrl && vk == 'A') {
        inp->SelectAll();
    }
}

void SettingsDialog::OnChar(std::uint32_t codepoint) {
    if (auto* inp = FocusedInput(); inp != nullptr) {
        inp->InsertChar(codepoint);
    }
}

} // namespace pigeon

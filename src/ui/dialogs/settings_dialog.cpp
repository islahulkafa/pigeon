#include "ui/dialogs/settings_dialog.hpp"

#include "ui/widgets/widgets.hpp"

namespace pigeon {

namespace {

std::string PathToUtf8(const std::filesystem::path& p) {
    const auto u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

} // namespace

void SettingsDialog::Open(const SessionSettings& current, bool start_with_windows,
                          bool explorer_menu,
                          std::function<void(SessionSettings, bool, bool)> on_save,
                          std::function<std::optional<std::filesystem::path>()> on_browse_folder) {
    draft_ = current;
    start_with_windows_ = start_with_windows;
    explorer_menu_ = explorer_menu;
    on_save_ = std::move(on_save);
    on_browse_ = std::move(on_browse_folder);
    name_input_.placeholder = "Device Name";
    name_input_.SetText(current.device_name);
    name_input_.Focus(false);
    dir_input_.placeholder = "Downloads\\Pigeon";
    dir_input_.SetText(PathToUtf8(current.download_dir));
    dir_input_.Blur();

    theme_dropdown_.Close();
    theme_dropdown_.options = {"System", "Dark", "Light"};
    theme_dropdown_.selected_index = static_cast<std::size_t>(current.theme_mode);
    close_requested_ = false;
}

TextInputState* SettingsDialog::FocusedInput() noexcept {
    if (name_input_.focused) {
        return &name_input_;
    }
    if (dir_input_.focused) {
        return &dir_input_;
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

    DrawTextBox(canvas, "Save Received Files To", font_small, palette.text_secondary,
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
                 "Stay discoverable in system tray when closed", font_body, palette);
    y += 28.0F;

    auto_accept_rect_ = SkRect::MakeXYWH(body.x, y, body.w, 22.0F);
    DrawCheckbox(canvas, auto_accept_rect_, draft_.auto_accept_trusted,
                 "Automatically accept transfers from paired devices", font_body, palette);
    y += 28.0F;

    startup_check_rect_ = SkRect::MakeXYWH(body.x, y, body.w, 22.0F);
    DrawCheckbox(canvas, startup_check_rect_, start_with_windows_,
                 "Start minimized in system tray when Windows starts", font_body, palette);
    y += 28.0F;

    explorer_check_rect_ = SkRect::MakeXYWH(body.x, y, body.w, 22.0F);
    DrawCheckbox(canvas, explorer_check_rect_, explorer_menu_,
                 "Add \"Send with Pigeon\" to Windows Explorer context menu", font_body, palette);
    y += 32.0F;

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

    name_input_.Blur();
    dir_input_.Blur();
    if (name_rect_.contains(x, y)) {
        name_input_.Focus(false);
    } else if (dir_rect_.contains(x, y)) {
        dir_input_.Focus(false);
    } else if (browse_rect_.contains(x, y)) {
        if (on_browse_) {
            if (auto picked = on_browse_(); picked.has_value()) {
                dir_input_.SetText(PathToUtf8(*picked));
            }
        }
    } else if (tray_check_rect_.contains(x, y)) {
        draft_.stay_discoverable_in_tray = !draft_.stay_discoverable_in_tray;
    } else if (auto_accept_rect_.contains(x, y)) {
        draft_.auto_accept_trusted = !draft_.auto_accept_trusted;
    } else if (startup_check_rect_.contains(x, y)) {
        start_with_windows_ = !start_with_windows_;
    } else if (explorer_check_rect_.contains(x, y)) {
        explorer_menu_ = !explorer_menu_;
    } else if (theme_rect_.contains(x, y)) {
        theme_dropdown_.open = true;
    } else if (save_rect_.contains(x, y)) {
        draft_.device_name = name_input_.text;
        draft_.download_dir = std::filesystem::path(
            std::u8string(dir_input_.text.begin(), dir_input_.text.end()));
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

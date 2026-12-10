#include "ui/dialogs/add_device_dialog.hpp"

#include "trust/connect_uri.hpp"
#include "ui/widgets/widgets.hpp"

#include <cstdlib>

namespace pigeon {

void AddDeviceDialog::Open(SubmitCallback on_submit) {
    on_submit_ = std::move(on_submit);
    ip_input_.placeholder = "IP address or pigeon:// link";
    ip_input_.SetText({});
    ip_input_.Focus(false);
    port_input_.placeholder = "TCP Port";
    port_input_.SetText("47821");
    port_input_.Blur();
    name_input_.placeholder = "Optional display name";
    name_input_.SetText({});
    name_input_.Blur();
    error_text_.clear();
    close_requested_ = false;
}

TextInputState* AddDeviceDialog::FocusedInput() noexcept {
    if (ip_input_.focused) {
        return &ip_input_;
    }
    if (port_input_.focused) {
        return &port_input_;
    }
    if (name_input_.focused) {
        return &name_input_;
    }
    return nullptr;
}

void AddDeviceDialog::TrySubmit() {
    if (ip_input_.text.empty()) {
        error_text_ = "Enter an IP address or pigeon:// link";
        return;
    }
    if (ip_input_.text.find("pigeon://") != std::string::npos) {
        auto parsed = ParseConnectUri(ip_input_.text);
        if (!parsed) {
            error_text_ = parsed.error().message;
            return;
        }
        std::string name =
            name_input_.text.empty() ? parsed->device_name : name_input_.text;
        if (on_submit_) {
            error_text_ = on_submit_(parsed->endpoint.ip.ToString(), parsed->endpoint.port,
                                     std::move(name), parsed->fingerprint);
            if (error_text_.empty()) {
                close_requested_ = true;
            }
        }
        return;
    }

    const unsigned long port = std::strtoul(port_input_.text.c_str(), nullptr, 10);
    if (port == 0UL || port > 65535UL) {
        error_text_ = "Port must be 1..65535";
        return;
    }
    if (on_submit_) {
        error_text_ = on_submit_(ip_input_.text, static_cast<std::uint16_t>(port),
                                 name_input_.text, std::nullopt);
        if (error_text_.empty()) {
            close_requested_ = true;
        }
    }
}

void AddDeviceDialog::Render(SkCanvas* canvas, float w, float h, const SkFont& font_body,
                             const SkFont& font_small, const ThemePalette& palette,
                             bool show_cursor) {
    canvas->clear(ToSkColor(palette.bg_surface));

    const UiRect body = ComputeDialogBodyRect(w, h);
    float y = body.y + 4.0F;

    DrawTextBox(canvas, "IP Address or Pigeon Link", font_small, palette.text_secondary,
                SkRect::MakeXYWH(body.x, y, body.w, 16.0F));
    y += 18.0F;
    ip_rect_ = SkRect::MakeXYWH(body.x, y, body.w, DialogMetrics::kInputH);
    DrawTextInput(canvas, ip_rect_, ip_input_, font_body, palette, show_cursor);
    y += DialogMetrics::kInputH + 10.0F;

    DrawTextBox(canvas, "Port", font_small, palette.text_secondary,
                SkRect::MakeXYWH(body.x, y, body.w, 16.0F));
    y += 18.0F;
    port_rect_ = SkRect::MakeXYWH(body.x, y, body.w, DialogMetrics::kInputH);
    DrawTextInput(canvas, port_rect_, port_input_, font_body, palette, show_cursor);
    y += DialogMetrics::kInputH + 10.0F;

    DrawTextBox(canvas, "Display Name (optional)", font_small, palette.text_secondary,
                SkRect::MakeXYWH(body.x, y, body.w, 16.0F));
    y += 18.0F;
    name_rect_ = SkRect::MakeXYWH(body.x, y, body.w, DialogMetrics::kInputH);
    DrawTextInput(canvas, name_rect_, name_input_, font_body, palette, show_cursor);

    const auto [primary_ui, cancel_ui] = ComputeDialogFooterButtons(w, h, 92.0F, 88.0F);
    add_rect_ = ToSkRect(primary_ui);
    cancel_rect_ = ToSkRect(cancel_ui);
    DrawClassicDialogFooter(canvas, w, h, palette, error_text_, &font_small,
                            add_rect_.left() - 8.0F);

    DrawToolbarButton(canvas, add_rect_, "Add", font_body, palette,
                      add_rect_.contains(mouse_x_, mouse_y_), false, true, true, false);
    DrawToolbarButton(canvas, cancel_rect_, "Cancel", font_body, palette,
                      cancel_rect_.contains(mouse_x_, mouse_y_), false, true, false, false);
}

void AddDeviceDialog::OnMouseMove(float x, float y) {
    mouse_x_ = x;
    mouse_y_ = y;
}

void AddDeviceDialog::OnMouseButton(bool down, float x, float y) {
    mouse_x_ = x;
    mouse_y_ = y;
    if (down) {
        ip_input_.Blur();
        port_input_.Blur();
        name_input_.Blur();
        if (ip_rect_.contains(x, y)) {
            ip_input_.Focus(false);
        } else if (port_rect_.contains(x, y)) {
            port_input_.Focus(false);
        } else if (name_rect_.contains(x, y)) {
            name_input_.Focus(false);
        }
        return;
    }
    if (add_rect_.contains(x, y)) {
        TrySubmit();
    } else if (cancel_rect_.contains(x, y)) {
        close_requested_ = true;
    }
}

void AddDeviceDialog::OnKey(std::uint32_t vk, bool down, bool ctrl, bool shift) {
    if (!down) {
        return;
    }
    if (vk == 0x1B) {
        close_requested_ = true;
        return;
    }
    if (vk == 0x0D) {
        TrySubmit();
        return;
    }
    if (vk == 0x09) { // VK_TAB
        TextInputState* list[] = {&ip_input_, &port_input_, &name_input_};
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
    } else if (vk == 0x24) {
        inp->MoveHome(shift);
    } else if (vk == 0x23) {
        inp->MoveEnd(shift);
    } else if (ctrl && vk == 'A') {
        inp->SelectAll();
    }
}

void AddDeviceDialog::OnChar(std::uint32_t codepoint) {
    if (auto* inp = FocusedInput(); inp != nullptr) {
        inp->InsertChar(codepoint);
        error_text_.clear();
    }
}

void AddDeviceDialog::InsertText(std::string_view utf8) {
    if (auto* inp = FocusedInput(); inp != nullptr && !utf8.empty()) {
        inp->InsertText(utf8);
        error_text_.clear();
    }
}

} // namespace pigeon

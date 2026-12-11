#pragma once

#include "core/device_info.hpp"
#include "platform/network_interface.hpp"
#include "ui/layout/theme.hpp"
#include "ui/layout/widget_state.hpp"
#include "ui/widgets/qr_widget.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkRect.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace pigeon {

class QrCodeDialog {
public:
    void Open(std::vector<NetworkInterfaceInfo> interfaces, std::uint16_t tcp_port,
              Fingerprint self_fp, std::string device_name,
              std::function<void(std::string_view)> on_copy);

    void Render(SkCanvas* canvas, float w, float h, const SkFont& font_body,
                const SkFont& font_small, const SkFont& font_header, const ThemePalette& palette);
    void OnMouseMove(float x, float y);
    void OnMouseButton(bool down, float x, float y);
    bool OnKey(std::uint32_t vk, bool down);

    [[nodiscard]] bool ShouldClose() const noexcept { return close_requested_; }

private:
    void RebuildQr();

    struct InterfaceEntry {
        std::string label;
        IpAddress ip{};
    };

    std::vector<InterfaceEntry> entries_;
    std::uint16_t tcp_port_{0};
    Fingerprint self_fp_{};
    std::string device_name_;
    std::string current_uri_;
    CachedQrCode qr_{};
    DropdownState iface_dropdown_;

    SkRect iface_rect_{};
    SkRect copy_rect_{};
    SkRect close_rect_{};

    std::function<void(std::string_view)> on_copy_;
    float mouse_x_{0.0F};
    float mouse_y_{0.0F};
    bool copied_feedback_{false};
    bool close_requested_{false};
};

} // namespace pigeon

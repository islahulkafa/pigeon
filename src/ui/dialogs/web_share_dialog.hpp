#pragma once

#include "platform/network_interface.hpp"
#include "ui/layout/theme.hpp"
#include "ui/layout/widget_state.hpp"
#include "ui/widgets/qr_widget.hpp"
#include "web/cloudflare_tunnel.hpp"
#include "web/web_share_server.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkRect.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace pigeon {

class WebShareDialog {
public:
    void Open(std::vector<NetworkInterfaceInfo> interfaces, std::string device_name,
              std::filesystem::path download_dir, std::filesystem::path data_dir,
              std::function<void(std::string_view)> on_copy,
              std::function<void(std::function<void(std::vector<std::filesystem::path>)>)>
                  on_pick_files,
              std::function<void(std::function<void(std::optional<std::filesystem::path>)>)>
                  on_pick_folder,
              std::function<void()> on_status_wake,
              std::shared_ptr<BandwidthLimiter> send_limiter = nullptr,
              std::shared_ptr<BandwidthLimiter> receive_limiter = nullptr);
    void Close() noexcept;

    void Render(SkCanvas* canvas, float w, float h, const SkFont& font_body,
                const SkFont& font_small, const SkFont& font_header, const ThemePalette& palette);
    void OnMouseMove(float x, float y);
    void OnMouseButton(bool down, float x, float y);
    bool OnKey(std::uint32_t vk, bool down);

    [[nodiscard]] bool ShouldClose() const noexcept { return close_requested_; }

private:
    void RestartServer();
    void RebuildQr();

    struct InterfaceEntry {
        std::string label;
        IpAddress ip{};
    };

    std::vector<InterfaceEntry> entries_;
    std::string device_name_;
    std::filesystem::path download_dir_;
    std::filesystem::path data_dir_;
    WebShareMode mode_{WebShareMode::Send};
    bool require_pin_{false};
    bool share_online_{false};
    std::vector<std::filesystem::path> shared_paths_;
    std::size_t shared_file_count_{0};
    std::uint64_t shared_total_bytes_{0};

    WebShareServer server_;
    CloudflareTunnel tunnel_;
    std::string current_url_;
    std::string lan_url_;
    std::string cached_public_origin_;
    CachedQrCode qr_{};
    DropdownState iface_dropdown_;

    SkRect tab_send_rect_{};
    SkRect tab_recv_rect_{};
    SkRect pick_files_rect_{};
    SkRect pick_folder_rect_{};
    SkRect iface_rect_{};
    SkRect pin_check_rect_{};
    SkRect online_check_rect_{};
    SkRect tunnel_action_rect_{};
    SkRect copy_rect_{};
    SkRect close_rect_{};

    std::function<void(std::string_view)> on_copy_;
    std::function<void(std::function<void(std::vector<std::filesystem::path>)>)> on_pick_files_;
    std::function<void(std::function<void(std::optional<std::filesystem::path>)>)> on_pick_folder_;
    std::function<void()> on_status_wake_;
    std::shared_ptr<BandwidthLimiter> send_limiter_;
    std::shared_ptr<BandwidthLimiter> receive_limiter_;

    float mouse_x_{0.0F};
    float mouse_y_{0.0F};
    bool copied_feedback_{false};
    bool close_requested_{false};
};

} // namespace pigeon

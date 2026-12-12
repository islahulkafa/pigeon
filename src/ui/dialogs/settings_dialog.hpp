#pragma once

#include "session/settings.hpp"
#include "transfer/file_sink.hpp"
#include "ui/layout/theme.hpp"
#include "ui/layout/widget_state.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkRect.h"

#include <functional>
#include <optional>
#include <string>

namespace pigeon {

struct SettingsDialogPlatformConfig {
    std::string startup_label{"Start minimized at login"};
    bool show_context_menu_option{false};
    std::string download_dir_placeholder{"Downloads/Pigeon"};
};

class SettingsDialog {
public:
    void Open(const SessionSettings& current, bool start_with_windows, bool explorer_menu,
              PartialCacheStats partial_stats, SettingsDialogPlatformConfig platform_cfg,
              std::function<void(SessionSettings, bool, bool)> on_save,
              std::function<void(std::function<void(std::optional<std::filesystem::path>)>)>
                  on_browse_folder,
              std::function<PartialCacheStats()> on_clear_partial_cache);

    void Render(SkCanvas* canvas, float w, float h, const SkFont& font_body,
                const SkFont& font_small, const ThemePalette& palette, bool show_cursor);
    void OnMouseMove(float x, float y);
    void OnMouseButton(bool down, float x, float y);
    void OnKey(std::uint32_t vk, bool down, bool ctrl, bool shift);
    void OnChar(std::uint32_t codepoint);

    [[nodiscard]] bool ShouldClose() const noexcept { return close_requested_; }

private:
    [[nodiscard]] TextInputState* FocusedInput() noexcept;

    SessionSettings draft_{};
    PartialCacheStats partial_stats_{};
    TextInputState name_input_;
    TextInputState dir_input_;
    TextInputState send_custom_input_;
    TextInputState recv_custom_input_;
    DropdownState theme_dropdown_;
    DropdownState send_limit_dropdown_;
    DropdownState recv_limit_dropdown_;

    SkRect name_rect_{};
    SkRect dir_rect_{};
    SkRect browse_rect_{};
    SkRect tray_check_rect_{};
    SkRect auto_accept_rect_{};
    SkRect clipboard_sync_rect_{};
    SkRect startup_check_rect_{};
    SkRect explorer_check_rect_{};
    SkRect theme_rect_{};
    SkRect send_limit_rect_{};
    SkRect send_custom_rect_{};
    SkRect recv_limit_rect_{};
    SkRect recv_custom_rect_{};
    SkRect clear_partial_rect_{};
    SkRect save_rect_{};
    SkRect cancel_rect_{};

    bool start_with_windows_{false};
    bool explorer_menu_{false};
    SettingsDialogPlatformConfig platform_cfg_{};
    std::function<void(SessionSettings, bool, bool)> on_save_;
    std::function<void(std::function<void(std::optional<std::filesystem::path>)>)> on_browse_;
    std::function<PartialCacheStats()> on_clear_partial_;
    float mouse_x_{0.0F};
    float mouse_y_{0.0F};
    bool close_requested_{false};
};

} // namespace pigeon

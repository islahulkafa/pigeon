#pragma once

#include "session/session.hpp"
#include "session/snapshot.hpp"
#include "ui/dialogs/about_dialog.hpp"
#include "ui/dialogs/add_device_dialog.hpp"
#include "ui/dialogs/incoming_request_dialog.hpp"
#include "ui/dialogs/pair_device_dialog.hpp"
#include "ui/dialogs/qr_code_dialog.hpp"
#include "ui/dialogs/web_share_dialog.hpp"
#include "ui/dialogs/send_files_dialog.hpp"
#include "ui/dialogs/send_text_dialog.hpp"
#include "ui/dialogs/settings_dialog.hpp"
#include "ui/layout/theme.hpp"
#include "ui/layout/ui_state.hpp"
#include "ui/layout/widget_state.hpp"
#include "ui/layout/window_layout.hpp"
#include "ui/platform/d3d12_skia_backend.hpp"
#include "ui/platform/win32_window.hpp"
#include "ui/platform/windows_integration.hpp"
#include "ui/widgets/icons.hpp"
#include "ui/widgets/widgets.hpp"

#include "include/core/SkFont.h"
#include "include/core/SkRect.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace pigeon {

class PigeonApp {
public:
    PigeonApp() = default;
    ~PigeonApp() noexcept;

    PigeonApp(const PigeonApp&) = delete;
    PigeonApp& operator=(const PigeonApp&) = delete;

    bool Initialize(const std::vector<std::string>& initial_args = {});
    int Run();
    void Shutdown() noexcept;

private:
    enum class SidebarSection { Nearby = 0, Transfers, History, Trusted };
    enum class InspectorTab { Details = 0, Files, Log };

    struct ToolbarButtonDef {
        IconId icon{IconId::Send};
        std::string tooltip;
        SkRect rect{};
        bool primary{false};
        bool enabled{true};
        ColorRgba icon_color{};
    };

    struct SecondaryHost {
        Win32Window window;
        D3D12SkiaBackend backend;
        bool active{false};
    };

    void InitFonts();
    void RebuildLayout();
    void OnWakeFromSession();
    void CheckPendingRequests();
    void RenderFrame();

    void DrawMenuBar(SkCanvas* canvas, SkRect area);
    void DrawToolbar(SkCanvas* canvas, SkRect area, const SessionSnapshot& snap);
    void DrawSidebar(SkCanvas* canvas, SkRect area, const SessionSnapshot& snap);
    void DrawMainTable(SkCanvas* canvas, SkRect area, const SessionSnapshot& snap);
    void DrawInspector(SkCanvas* canvas, SkRect area, const SessionSnapshot& snap);
    void DrawInspectorTabStrip(SkCanvas* canvas, SkRect area);
    void DrawStatusBar(SkCanvas* canvas, SkRect area, const SessionSnapshot& snap);

    void OnMouseMove(float phys_x, float phys_y);
    void OnMouseButton(MouseButton btn, bool down, float phys_x, float phys_y, bool ctrl,
                       bool shift);
    void OnMouseWheel(float delta_y, float phys_x, float phys_y);
    void OnKey(std::uint32_t vk, bool down, bool ctrl, bool shift, bool alt);
    void OnChar(std::uint32_t codepoint);
    void OnDropFiles(std::vector<std::filesystem::path> paths, float phys_x, float phys_y);
    void OnTrayCommand(std::uint32_t command_id);
    void HandleToastAction(std::string_view raw_args);

    void OpenMenuDropdown(std::size_t menu_idx);
    void ExecuteMenuCommand(int cmd_id);
    void TriggerSendFiles(std::optional<std::size_t> peer_idx = std::nullopt);
    void TriggerSendFolder(std::optional<std::size_t> peer_idx = std::nullopt);
    void TriggerSendText(std::optional<std::size_t> peer_idx = std::nullopt);
    void TriggerOpenSelectedFile();
    void TriggerRevealSelectedFile();
    void TriggerCopySelectedText(bool open_url = false);
    void TriggerPairSelected();
    void TriggerCancelSelected();
    [[nodiscard]] std::vector<PeerSnapshot> ResolveTargetPeers(
        std::optional<std::size_t> peer_idx = std::nullopt) const;
    [[nodiscard]] bool IsPeerSelected(const Fingerprint& fp) const noexcept;

    bool EnsureSecondaryHost(SecondaryHost& host, const std::wstring& title, int width, int height,
                             Win32Callbacks callbacks, bool resizable, bool owned_by_main = true);
    void CloseSecondaryHost(SecondaryHost& host) noexcept;
    void OpenIncomingDialog(const PendingRequestSnapshot& req);
    void OpenPairDialog(const PendingRequestSnapshot& req);
    void OpenAddDeviceWindow();
    void OpenQrCodeWindow();
    void OpenWebShareWindow();
    void OpenSendFilesWindow(std::vector<std::filesystem::path> paths);
    void OpenSettingsWindow();
    void OpenAboutWindow();

    void ApplyThemeMode(ThemeMode mode);
    void ApplyTheme(bool dark);
    void UpdateCursorBlinkTimer() noexcept;
    [[nodiscard]] bool AnyTextInputFocused() const noexcept;
    [[nodiscard]] std::array<SecondaryHost*, 9> AllSecondaryHosts() noexcept;
    void SaveUiStateNow() const noexcept;
    [[nodiscard]] std::optional<std::size_t> HitTestTableRow(float lx, float ly) const noexcept;
    [[nodiscard]] std::vector<const PeerSnapshot*> FilteredPeers(const SessionSnapshot& snap) const;

    Session session_;
    std::shared_ptr<const SessionSnapshot> snapshot_;
    SessionSettings settings_{};
    UiState ui_state_{};

    Win32Window window_;
    D3D12SkiaBackend backend_;
    ThemePalette palette_{ThemePalette::Dark()};
    bool dark_theme_{true};
    bool shutting_down_{false};
    bool force_exit_{false};

    SkFont font_body_;
    SkFont font_small_;
    SkFont font_header_;

    SidebarSection active_section_{SidebarSection::Nearby};
    InspectorTab active_inspector_tab_{InspectorTab::Details};
    bool sidebar_visible_{true};
    bool inspector_open_{true};
    SplitPaneState split_;
    ScrollState table_scroll_;
    TextInputState search_input_;

    std::optional<std::size_t> selected_row_;
    std::vector<Fingerprint> selected_peer_fps_;
    std::optional<std::size_t> last_click_row_;
    std::chrono::steady_clock::time_point last_click_time_{};
    std::optional<std::size_t> drop_hover_row_;
    bool drag_overlay_active_{false};
    std::string drag_overlay_hint_;
    float mouse_x_{0.0F};
    float mouse_y_{0.0F};
    bool cursor_visible_{true};
    bool cursor_timer_running_{false};
    TaskbarProgressMode last_taskbar_mode_{TaskbarProgressMode::None};
    std::uint64_t last_taskbar_done_{0};
    std::uint64_t last_taskbar_total_{0};

    SkRect menubar_rect_{};
    SkRect toolbar_rect_{};
    SkRect sidebar_rect_{};
    SkRect table_rect_{};
    SkRect split_rect_{};
    SkRect inspector_rect_{};
    SkRect inspector_tab_strip_rect_{};
    SkRect statusbar_rect_{};
    SkRect search_rect_{};
    SkRect discoverable_badge_rect_{};
    std::vector<SkRect> menu_item_rects_;
    std::vector<ToolbarButtonDef> toolbar_buttons_;
    std::vector<SkRect> sidebar_item_rects_;
    std::vector<SkRect> inspector_tab_rects_;
    std::vector<TooltipZone> tooltip_zones_;
    std::optional<TooltipZone> hovered_tooltip_;
    std::chrono::steady_clock::time_point tooltip_hover_since_{};

    bool context_menu_open_{false};
    std::optional<std::size_t> open_menu_idx_;
    SkRect context_menu_rect_{};
    std::vector<ContextMenuItem> context_menu_items_;

    std::uint64_t active_prompt_request_id_{0};
    std::uint64_t last_notified_request_id_{0};
    std::uint64_t last_auto_copy_seq_{0};
    std::uint64_t last_clipboard_sync_seq_{0};
    std::optional<Sha256Digest> last_applied_clip_hash_;
    std::unordered_map<std::uint64_t, TransferStatus> notified_transfer_states_;
    SecondaryHost incoming_host_;
    IncomingRequestDialog incoming_dialog_;
    SecondaryHost pair_host_;
    PairDeviceDialog pair_dialog_;
    SecondaryHost add_device_host_;
    AddDeviceDialog add_device_dialog_;
    SecondaryHost qr_host_;
    QrCodeDialog qr_dialog_;
    SecondaryHost web_share_host_;
    WebShareDialog web_share_dialog_;
    SecondaryHost send_files_host_;
    SendFilesDialog send_files_dialog_;
    SecondaryHost send_text_host_;
    SendTextDialog send_text_dialog_;
    SecondaryHost settings_host_;
    SettingsDialog settings_dialog_;
    SecondaryHost about_host_;
    AboutDialog about_dialog_;
};

} // namespace pigeon

#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "ui/layout/toast_codec.hpp"
#include "ui/layout/widget_state.hpp"

namespace pigeon {

enum class MouseButton { Left, Right, Middle };
enum class CursorShape { Arrow, IBeam, SizeNS };

struct WindowPlacementState {
    int x{0};
    int y{0};
    int width{1160};
    int height{720};
    bool maximized{false};
};

inline constexpr std::uint32_t kTrayCmdShow = 1001;
inline constexpr std::uint32_t kTrayCmdToggleDiscoverable = 1002;
inline constexpr std::uint32_t kTrayCmdExit = 1003;

struct UiWindowCallbacks {
    std::function<void(int width, int height, bool minimized)> on_resize;
    std::function<void(float dpi_scale)> on_dpi_changed;
    std::function<void()> on_paint;
    std::function<void()> on_wake;
    std::function<void()> on_cursor_tick;
    std::function<void()> on_system_settings_changed;
    std::function<void(float x, float y)> on_mouse_move;
    std::function<void(MouseButton btn, bool down, float x, float y, bool ctrl, bool shift)>
        on_mouse_button;
    std::function<void(float delta_y, float x, float y, bool ctrl)> on_mouse_wheel;
    std::function<void(std::uint32_t vk, bool down, bool ctrl, bool shift, bool alt)> on_key;
    std::function<void(std::uint32_t codepoint)> on_char;
    std::function<void(std::vector<std::filesystem::path>, float phys_x, float phys_y)>
        on_drop_files;
    std::function<void(bool active, std::string hint, float phys_x, float phys_y)> on_drag_state;
    std::function<void(std::vector<std::string>)> on_ipc_args;
    std::function<void(std::string arguments)> on_toast_action;
    std::function<void()> on_clipboard_update;
    std::function<void()> on_tray_activate;
    std::function<void(std::uint32_t command_id)> on_tray_command;
    std::function<bool()> on_close_requested;
    std::function<void()> on_destroyed;
};

class UiWindow;

struct UiWindowOptions {
    bool is_main_window{true};
    bool resizable{true};
    bool initially_visible{true};
    UiWindow* owner{nullptr};
};

class UiWindow {
public:
    UiWindow();
    ~UiWindow() noexcept;

    UiWindow(const UiWindow&) = delete;
    UiWindow& operator=(const UiWindow&) = delete;

    bool Create(std::string_view title, int width, int height, UiWindowCallbacks callbacks,
                UiWindowOptions options = {});
    void Destroy() noexcept;

    int RunMessageLoop();

    void RequestRedraw() noexcept;
    void PostWake() noexcept;
    void ScheduleHoverTimer(std::uint32_t delay_ms) noexcept;
    void CancelHoverTimer() noexcept;
    void ResetCursorTimer(std::uint32_t interval_ms) noexcept;
    void StopCursorTimer() noexcept;
    void SetDarkTitleBar(bool dark) noexcept;
    void SetCursorShape(CursorShape shape) noexcept;
    [[nodiscard]] WindowPlacementState GetPlacementState() const noexcept;
    void RestorePlacementState(const WindowPlacementState& state) noexcept;
    void MinimizeToTray() noexcept;
    void ShowAndRestore() noexcept;
    void ShowToast(const ToastSpec& spec) noexcept;
    void DismissToast(std::string_view tag) noexcept;
    void ShowTrayBalloon(std::string_view title, std::string_view message) noexcept;
    void SetTrayDiscoverableChecked(bool checked) noexcept;
    void SetTaskbarProgress(TaskbarProgressMode mode, std::uint64_t completed,
                            std::uint64_t total) noexcept;
    void SetPreventSleep(bool active) noexcept;
    void RequestQuit() noexcept;

    [[nodiscard]] bool IsCreated() const noexcept;
    [[nodiscard]] void* NativeHandle() const noexcept;
    [[nodiscard]] int ClientWidth() const noexcept;
    [[nodiscard]] int ClientHeight() const noexcept;
    [[nodiscard]] float DpiScale() const noexcept;
    [[nodiscard]] bool IsMinimized() const noexcept;
    [[nodiscard]] bool IsForeground() const noexcept;

    void PickFilesAsync(std::function<void(std::vector<std::filesystem::path>)> on_done);
    void PickFolderAsync(std::string_view title,
                         std::function<void(std::optional<std::filesystem::path>)> on_done);

    [[nodiscard]] std::string GetClipboardText() const;
    [[nodiscard]] bool IsClipboardSensitive() const noexcept;
    void SetClipboardText(std::string_view utf8) const;
    void OpenFileDefault(const std::filesystem::path& path) const;
    void RevealInFileManager(const std::filesystem::path& path) const;
    void OpenUrlDefault(std::string_view url) const;

    struct Impl;

private:
    std::unique_ptr<Impl> impl_;
};

} // namespace pigeon

#pragma once

#include <atomic>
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
#include "ui/platform/windows_toast.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

struct ITaskbarList3;
struct IDropTarget;

namespace pigeon {

enum class MouseButton { Left, Right, Middle };
enum class CursorShape { Arrow, Hand, IBeam, SizeWE, SizeNS };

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

struct Win32Callbacks {
    std::function<void(int width, int height, bool minimized)> on_resize;
    std::function<void(float dpi_scale)> on_dpi_changed;
    std::function<void()> on_paint;
    std::function<void()> on_wake;
    std::function<void()> on_cursor_tick;
    std::function<void()> on_animation_tick;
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
    std::function<void()> on_tray_activate;
    std::function<void(std::uint32_t command_id)> on_tray_command;
    std::function<bool()> on_close_requested;
    std::function<void()> on_destroyed;
};

struct Win32WindowOptions {
    bool is_main_window{true};
    bool resizable{true};
    bool initially_visible{true};
    HWND owner{nullptr};
};

class Win32Window {
public:
    Win32Window() = default;
    ~Win32Window() noexcept;

    Win32Window(const Win32Window&) = delete;
    Win32Window& operator=(const Win32Window&) = delete;

    bool Create(const std::wstring& title, int width, int height, Win32Callbacks callbacks,
                Win32WindowOptions options = {});
    void Destroy() noexcept;

    int RunMessageLoop();

    void RequestRedraw() noexcept;
    void PostWake() noexcept;
    void ScheduleHoverTimer(std::uint32_t delay_ms) noexcept;
    void CancelHoverTimer() noexcept;
    void ResetCursorTimer(std::uint32_t interval_ms) noexcept;
    void SetAnimationActive(bool active) noexcept;
    [[nodiscard]] bool IsAnimationActive() const noexcept { return anim_timer_active_; }
    [[nodiscard]] static bool SystemAnimationsEnabled() noexcept;
    void SetDarkTitleBar(bool dark) noexcept;
    void SetWindowTitle(const std::wstring& title) noexcept;
    void SetCursorShape(CursorShape shape) noexcept;
    [[nodiscard]] WindowPlacementState GetPlacementState() const noexcept;
    void RestorePlacementState(const WindowPlacementState& state) noexcept;
    void MinimizeToTray() noexcept;
    void ShowAndRestore() noexcept;
    void ShowToast(const ToastSpec& spec) noexcept;
    void DismissToast(std::string_view tag) noexcept;
    void ShowTrayBalloon(const std::wstring& title, const std::wstring& message) noexcept;
    void SetTrayDiscoverableChecked(bool checked) noexcept { tray_discoverable_ = checked; }
    void SetTaskbarProgress(TaskbarProgressMode mode, std::uint64_t completed,
                            std::uint64_t total) noexcept;
    void SetPreventSleep(bool active) noexcept;
    void RequestQuit() noexcept;

    [[nodiscard]] HWND Hwnd() const noexcept { return hwnd_; }
    [[nodiscard]] int ClientWidth() const noexcept { return client_width_; }
    [[nodiscard]] int ClientHeight() const noexcept { return client_height_; }
    [[nodiscard]] float DpiScale() const noexcept { return dpi_scale_; }
    [[nodiscard]] bool IsMinimized() const noexcept { return minimized_; }
    [[nodiscard]] bool IsForeground() const noexcept {
        return hwnd_ != nullptr && !minimized_ && IsWindowVisible(hwnd_) != FALSE &&
               GetForegroundWindow() == hwnd_;
    }

    [[nodiscard]] static std::vector<std::filesystem::path> OpenFilesDialog(HWND owner);
    [[nodiscard]] static std::optional<std::filesystem::path>
    BrowseFolderDialog(HWND owner, const wchar_t* title = L"Select Folder");
    [[nodiscard]] static std::string GetClipboardText(HWND owner);
    static void SetClipboardText(HWND owner, std::string_view utf8);
    static void OpenFileDefault(HWND owner, const std::filesystem::path& path);
    static void RevealInExplorer(HWND owner, const std::filesystem::path& path);
    static void OpenUrlDefault(HWND owner, std::string_view url);

private:
    static LRESULT CALLBACK WindowProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
    LRESULT HandleMessage(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);

    void AddTrayIcon() noexcept;
    void RemoveTrayIcon() noexcept;
    void ShowTrayContextMenu() noexcept;

    HWND hwnd_{nullptr};
    Win32Callbacks callbacks_{};
    int client_width_{0};
    int client_height_{0};
    float dpi_scale_{1.0F};
    CursorShape cursor_shape_{CursorShape::Arrow};
    bool minimized_{false};
    bool is_main_window_{true};
    bool anim_timer_active_{false};
    bool tray_added_{false};
    bool tray_discoverable_{true};
    bool com_initialized_{false};
    bool sleep_inhibited_{false};
    std::atomic<bool> wake_pending_{false};
    mutable WindowPlacementState last_placement_{};
    mutable bool has_last_placement_{false};
    UINT taskbar_btn_created_msg_{0};
    ITaskbarList3* taskbar_list_{nullptr};
    IDropTarget* drop_target_{nullptr};
    std::unique_ptr<WindowsToastManager> toast_manager_;
};

} // namespace pigeon

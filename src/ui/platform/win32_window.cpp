#include "ui/platform/win32_window.hpp"

#include "ui/layout/ipc_codec.hpp"
#include "ui/platform/win32_utf.hpp"
#include "ui/platform/windows_integration.hpp"

#include <algorithm>
#include <dwmapi.h>
#include <ole2.h>
#include <shellapi.h>
#include <shobjidl.h>

namespace pigeon {

void RegisterNotificationIdentity() noexcept;
std::vector<std::filesystem::path> ExtractDropPaths(HDROP hdrop);
IDropTarget* CreatePigeonDropTarget(
    HWND hwnd,
    std::function<void(std::vector<std::filesystem::path>, float, float)>& on_files,
    std::function<void(bool, std::string, float, float)>& on_drag_state);

namespace {

constexpr UINT kWmAppWake = WM_APP + 1;
constexpr UINT kWmTrayCallback = WM_APP + 2;
constexpr UINT kWmToastAction = WM_APP + 3;
constexpr UINT_PTR kHoverTimerId = 1;
constexpr UINT_PTR kCursorTimerId = 2;
constexpr DWORD kDwmUseImmersiveDarkMode = 20;

[[nodiscard]] float ExtractX(LPARAM lparam) noexcept {
    return static_cast<float>(static_cast<std::int16_t>(LOWORD(lparam)));
}

[[nodiscard]] float ExtractY(LPARAM lparam) noexcept {
    return static_cast<float>(static_cast<std::int16_t>(HIWORD(lparam)));
}

[[nodiscard]] bool IsKeyDown(int vk) noexcept { return (GetKeyState(vk) & 0x8000) != 0; }

[[nodiscard]] HICON CreatePigeonHicon(int size) noexcept {
    return static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1),
                                         IMAGE_ICON, size, size, LR_DEFAULTCOLOR));
}

static const wchar_t* CursorResourceFor(CursorShape shape) noexcept {
    switch (shape) {
    case CursorShape::IBeam:
        return IDC_IBEAM;
    case CursorShape::SizeNS:
        return IDC_SIZENS;
    case CursorShape::Arrow:
    default:
        return IDC_ARROW;
    }
}

} // namespace

Win32Window::~Win32Window() noexcept { Destroy(); }

bool Win32Window::Create(const std::wstring& title, int width, int height, Win32Callbacks callbacks,
                         Win32WindowOptions options) {
    callbacks_ = std::move(callbacks);
    is_main_window_ = options.is_main_window;

    if (is_main_window_) {
        if (SUCCEEDED(OleInitialize(nullptr))) {
            com_initialized_ = true;
        }
        RegisterNotificationIdentity();
        EnsureStartMenuShortcut(kPigeonAumid);
        (void)SetCurrentProcessExplicitAppUserModelID(kPigeonAumid);
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    }

    const HINSTANCE instance = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_OWNDC;
    wc.lpfnWndProc = &Win32Window::WindowProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    const UINT init_dpi = GetDpiForSystem();
    const int lg_sz = std::max(64, static_cast<int>(GetSystemMetricsForDpi(SM_CXICON, init_dpi)));
    const int sm_sz = std::max(16, static_cast<int>(GetSystemMetricsForDpi(SM_CXSMICON, init_dpi)));
    static HICON app_icon_lg = CreatePigeonHicon(lg_sz);
    static HICON app_icon_sm = CreatePigeonHicon(sm_sz);
    wc.hIcon = app_icon_lg != nullptr ? app_icon_lg : LoadIconW(nullptr, IDI_APPLICATION);
    wc.hIconSm = app_icon_sm != nullptr ? app_icon_sm : LoadIconW(nullptr, IDI_APPLICATION);
    wc.lpszClassName = kPigeonWindowClassName;
    RegisterClassExW(&wc);

    if (is_main_window_ && taskbar_btn_created_msg_ == 0U) {
        taskbar_btn_created_msg_ = RegisterWindowMessageW(L"TaskbarButtonCreated");
    }

    UINT sys_dpi = GetDpiForSystem();
    if (options.owner != nullptr) {
        sys_dpi = GetDpiForWindow(options.owner);
    }
    dpi_scale_ = static_cast<float>(sys_dpi) / 96.0F;
    const int phys_w = static_cast<int>(static_cast<float>(width) * dpi_scale_);
    const int phys_h = static_cast<int>(static_cast<float>(height) * dpi_scale_);

    DWORD style = WS_OVERLAPPEDWINDOW;
    if (!options.resizable) {
        style &= ~(WS_THICKFRAME | WS_MAXIMIZEBOX);
    }

    RECT rect{0, 0, phys_w, phys_h};
    AdjustWindowRectExForDpi(&rect, style, FALSE, 0, sys_dpi);
    const int win_w = rect.right - rect.left;
    const int win_h = rect.bottom - rect.top;

    int pos_x = CW_USEDEFAULT;
    int pos_y = CW_USEDEFAULT;
    if (options.owner != nullptr) {
        RECT owner_rect{};
        if (GetWindowRect(options.owner, &owner_rect)) {
            pos_x = owner_rect.left + ((owner_rect.right - owner_rect.left) - win_w) / 2;
            pos_y = owner_rect.top + ((owner_rect.bottom - owner_rect.top) - win_h) / 2;
        }
    }

    hwnd_ = CreateWindowExW(0, kPigeonWindowClassName, title.c_str(), style, pos_x, pos_y, win_w,
                            win_h, options.owner, nullptr, instance, this);
    if (hwnd_ == nullptr) {
        return false;
    }

    dpi_scale_ = static_cast<float>(GetDpiForWindow(hwnd_)) / 96.0F;
    RECT client_rect{};
    GetClientRect(hwnd_, &client_rect);
    client_width_ = std::max(1L, client_rect.right - client_rect.left);
    client_height_ = std::max(1L, client_rect.bottom - client_rect.top);

    if (is_main_window_) {
        auto* dt = CreatePigeonDropTarget(hwnd_, callbacks_.on_drop_files, callbacks_.on_drag_state);
        if (SUCCEEDED(RegisterDragDrop(hwnd_, dt))) {
            drop_target_ = dt;
        } else {
            dt->Release();
            DragAcceptFiles(hwnd_, TRUE);
        }
        AddTrayIcon();
        AddClipboardFormatListener(hwnd_);
        toast_manager_ = std::make_unique<WindowsToastManager>(hwnd_, kWmToastAction,
                                                               std::wstring(kPigeonAumid));
    }
    SetDarkTitleBar(true);

    if (options.initially_visible) {
        ShowWindow(hwnd_, SW_SHOW);
        UpdateWindow(hwnd_);
    } else {
        minimized_ = true;
    }
    return true;
}

void Win32Window::Destroy() noexcept {
    toast_manager_.reset();
    SetPreventSleep(false);
    RemoveTrayIcon();
    if (drop_target_ != nullptr) {
        if (hwnd_ != nullptr) {
            RevokeDragDrop(hwnd_);
        }
        drop_target_->Release();
        drop_target_ = nullptr;
    }
    if (taskbar_list_ != nullptr) {
        taskbar_list_->Release();
        taskbar_list_ = nullptr;
    }
    if (hwnd_ != nullptr) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    if (com_initialized_) {
        OleUninitialize();
        com_initialized_ = false;
    }
}

int Win32Window::RunMessageLoop() {
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return static_cast<int>(msg.wParam);
}

void Win32Window::RequestRedraw() noexcept {
    if (hwnd_ != nullptr) {
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void Win32Window::PostWake() noexcept {
    if (hwnd_ == nullptr) {
        return;
    }
    if (!wake_pending_.exchange(true, std::memory_order_acq_rel)) {
        PostMessageW(hwnd_, kWmAppWake, 0, 0);
    }
}

void Win32Window::ScheduleHoverTimer(std::uint32_t delay_ms) noexcept {
    if (hwnd_ != nullptr) {
        SetTimer(hwnd_, kHoverTimerId, delay_ms, nullptr);
    }
}

void Win32Window::CancelHoverTimer() noexcept {
    if (hwnd_ != nullptr) {
        KillTimer(hwnd_, kHoverTimerId);
    }
}

void Win32Window::ResetCursorTimer(std::uint32_t interval_ms) noexcept {
    if (hwnd_ != nullptr) {
        KillTimer(hwnd_, kCursorTimerId);
        SetTimer(hwnd_, kCursorTimerId, interval_ms, nullptr);
    }
}

void Win32Window::StopCursorTimer() noexcept {
    if (hwnd_ != nullptr) {
        KillTimer(hwnd_, kCursorTimerId);
    }
}

void Win32Window::SetDarkTitleBar(bool dark) noexcept {
    if (hwnd_ == nullptr) {
        return;
    }
    const BOOL value = dark ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd_, kDwmUseImmersiveDarkMode, &value, sizeof(value));
    SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
}

void Win32Window::SetCursorShape(CursorShape shape) noexcept {
    if (cursor_shape_ == shape) {
        return;
    }
    cursor_shape_ = shape;
    if (hwnd_ != nullptr) {
        SetCursor(LoadCursorW(nullptr, CursorResourceFor(shape)));
    }
}

WindowPlacementState Win32Window::GetPlacementState() const noexcept {
    WindowPlacementState out;
    if (hwnd_ == nullptr) {
        return has_last_placement_ ? last_placement_ : out;
    }
    WINDOWPLACEMENT wp{};
    wp.length = sizeof(wp);
    if (!GetWindowPlacement(hwnd_, &wp)) {
        return has_last_placement_ ? last_placement_ : out;
    }
    out.x = wp.rcNormalPosition.left;
    out.y = wp.rcNormalPosition.top;
    out.width = std::max(640L, wp.rcNormalPosition.right - wp.rcNormalPosition.left);
    out.height = std::max(420L, wp.rcNormalPosition.bottom - wp.rcNormalPosition.top);
    out.maximized = (wp.showCmd == SW_SHOWMAXIMIZED) ||
                    (wp.showCmd == SW_SHOWMINIMIZED && (wp.flags & WPF_RESTORETOMAXIMIZED) != 0);
    last_placement_ = out;
    has_last_placement_ = true;
    return out;
}

void Win32Window::RestorePlacementState(const WindowPlacementState& state) noexcept {
    if (hwnd_ == nullptr) {
        return;
    }
    RECT target{state.x, state.y, state.x + std::max(640, state.width),
                state.y + std::max(420, state.height)};
    HMONITOR mon = MonitorFromRect(&target, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(mon, &mi)) {
        const LONG work_w = std::max(640L, mi.rcWork.right - mi.rcWork.left);
        const LONG work_h = std::max(420L, mi.rcWork.bottom - mi.rcWork.top);
        const LONG w = std::min(target.right - target.left, work_w);
        const LONG h = std::min(target.bottom - target.top, work_h);
        const LONG x = std::clamp(target.left, mi.rcWork.left, mi.rcWork.right - w);
        const LONG y = std::clamp(target.top, mi.rcWork.top, mi.rcWork.bottom - h);
        target = RECT{x, y, x + w, y + h};
    }
    SetWindowPos(hwnd_, nullptr, target.left, target.top, target.right - target.left,
                 target.bottom - target.top, SWP_NOZORDER | SWP_NOACTIVATE);
    last_placement_ = state;
    has_last_placement_ = true;
    if (state.maximized && !minimized_) {
        ShowWindow(hwnd_, SW_SHOWMAXIMIZED);
    }
}

void Win32Window::MinimizeToTray() noexcept {
    if (hwnd_ != nullptr) {
        ShowWindow(hwnd_, SW_HIDE);
        minimized_ = true;
    }
}

void Win32Window::ShowAndRestore() noexcept {
    if (hwnd_ != nullptr) {
        ShowWindow(hwnd_, SW_SHOW);
        if (IsIconic(hwnd_)) {
            ShowWindow(hwnd_, SW_RESTORE);
        }
        BringWindowToTop(hwnd_);
        SetForegroundWindow(hwnd_);
        minimized_ = false;
        RequestRedraw();
    }
}

void Win32Window::RequestQuit() noexcept {
    if (hwnd_ != nullptr) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
}

LRESULT CALLBACK Win32Window::WindowProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    if (msg == WM_NCCREATE) {
        const auto* cs = reinterpret_cast<const CREATESTRUCTW*>(lparam);
        auto* self = static_cast<Win32Window*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
        return DefWindowProcW(hwnd, msg, wparam, lparam);
    }
    auto* self = reinterpret_cast<Win32Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self == nullptr) {
        return DefWindowProcW(hwnd, msg, wparam, lparam);
    }
    return self->HandleMessage(hwnd, msg, wparam, lparam);
}

LRESULT Win32Window::HandleMessage(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    switch (msg) {
    case WM_SIZE: {
        client_width_ = static_cast<int>(LOWORD(lparam));
        client_height_ = static_cast<int>(HIWORD(lparam));
        minimized_ = (wparam == SIZE_MINIMIZED) || client_width_ == 0 || client_height_ == 0;
        if (is_main_window_) {
            (void)GetPlacementState();
        }
        if (callbacks_.on_resize) {
            callbacks_.on_resize(client_width_, client_height_, minimized_);
        }
        return 0;
    }
    case WM_DPICHANGED: {
        dpi_scale_ = static_cast<float>(HIWORD(wparam)) / 96.0F;
        if (callbacks_.on_dpi_changed) {
            callbacks_.on_dpi_changed(dpi_scale_);
        }
        const auto* suggested = reinterpret_cast<const RECT*>(lparam);
        SetWindowPos(hwnd, nullptr, suggested->left, suggested->top,
                     suggested->right - suggested->left, suggested->bottom - suggested->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_PAINT: {
        if (callbacks_.on_paint) {
            callbacks_.on_paint();
        }
        ValidateRect(hwnd, nullptr);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case kWmAppWake: {
        wake_pending_.store(false, std::memory_order_release);
        if (callbacks_.on_wake) {
            callbacks_.on_wake();
        }
        return 0;
    }
    case kWmToastAction: {
        if (toast_manager_) {
            for (auto& act : toast_manager_->DrainPendingActions()) {
                if (callbacks_.on_toast_action) {
                    callbacks_.on_toast_action(std::move(act));
                }
            }
        }
        return 0;
    }
    case WM_TIMER: {
        if (wparam == kHoverTimerId) {
            KillTimer(hwnd, kHoverTimerId);
            RequestRedraw();
            return 0;
        }
        if (wparam == kCursorTimerId && callbacks_.on_cursor_tick) {
            callbacks_.on_cursor_tick();
            return 0;
        }
        break;
    }
    case WM_SETTINGCHANGE: {
        if (callbacks_.on_system_settings_changed) {
            callbacks_.on_system_settings_changed();
        }
        break;
    }
    case WM_SETCURSOR: {
        if (LOWORD(lparam) == HTCLIENT) {
            SetCursor(LoadCursorW(nullptr, CursorResourceFor(cursor_shape_)));
            return TRUE;
        }
        break;
    }
    case WM_MOUSEMOVE: {
        if (callbacks_.on_mouse_move) {
            callbacks_.on_mouse_move(ExtractX(lparam), ExtractY(lparam));
        }
        return 0;
    }
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
    case WM_RBUTTONDOWN:
    case WM_RBUTTONUP:
    case WM_MBUTTONDOWN:
    case WM_MBUTTONUP: {
        const bool down = (msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN || msg == WM_MBUTTONDOWN);
        if (down) {
            SetCapture(hwnd);
        } else {
            ReleaseCapture();
        }
        MouseButton btn = MouseButton::Left;
        if (msg == WM_RBUTTONDOWN || msg == WM_RBUTTONUP) {
            btn = MouseButton::Right;
        } else if (msg == WM_MBUTTONDOWN || msg == WM_MBUTTONUP) {
            btn = MouseButton::Middle;
        }
        if (callbacks_.on_mouse_button) {
            callbacks_.on_mouse_button(btn, down, ExtractX(lparam), ExtractY(lparam),
                                       IsKeyDown(VK_CONTROL), IsKeyDown(VK_SHIFT));
        }
        return 0;
    }
    case WM_MOUSEWHEEL: {
        POINT pt{static_cast<LONG>(ExtractX(lparam)), static_cast<LONG>(ExtractY(lparam))};
        ScreenToClient(hwnd, &pt);
        const float delta =
            static_cast<float>(GET_WHEEL_DELTA_WPARAM(wparam)) / static_cast<float>(WHEEL_DELTA);
        if (callbacks_.on_mouse_wheel) {
            callbacks_.on_mouse_wheel(delta, static_cast<float>(pt.x), static_cast<float>(pt.y),
                                      IsKeyDown(VK_CONTROL));
        }
        return 0;
    }
    case WM_KEYDOWN:
    case WM_KEYUP: {
        if (callbacks_.on_key) {
            callbacks_.on_key(static_cast<std::uint32_t>(wparam), msg == WM_KEYDOWN,
                              IsKeyDown(VK_CONTROL), IsKeyDown(VK_SHIFT), IsKeyDown(VK_MENU));
        }
        return 0;
    }
    case WM_CHAR: {
        if (callbacks_.on_char) {
            callbacks_.on_char(static_cast<std::uint32_t>(wparam));
        }
        return 0;
    }
    case WM_DROPFILES: {
        const auto hdrop = reinterpret_cast<HDROP>(wparam);
        POINT pt{};
        DragQueryPoint(hdrop, &pt);
        auto paths = ExtractDropPaths(hdrop);
        DragFinish(hdrop);
        if (callbacks_.on_drop_files && !paths.empty()) {
            callbacks_.on_drop_files(std::move(paths), static_cast<float>(pt.x),
                                     static_cast<float>(pt.y));
        }
        return 0;
    }
    case WM_COPYDATA: {
        if (!is_main_window_) {
            return FALSE;
        }
        const auto* cds = reinterpret_cast<const COPYDATASTRUCT*>(lparam);
        if (cds == nullptr || cds->dwData != kPigeonIpcCopyDataMagic ||
            cds->cbData > kMaxIpcPayloadBytes) {
            return FALSE;
        }
        std::vector<std::string> args;
        if (cds->cbData > 0 && cds->lpData != nullptr) {
            args =
                DecodeIpcArgs(std::string_view(static_cast<const char*>(cds->lpData), cds->cbData));
        }
        if (callbacks_.on_ipc_args) {
            callbacks_.on_ipc_args(std::move(args));
        } else {
            ShowAndRestore();
            SetForegroundWindow(hwnd);
        }
        return TRUE;
    }
    case kWmTrayCallback: {
        const UINT tray_ev = LOWORD(lparam);
        if (tray_ev == WM_LBUTTONUP || tray_ev == WM_LBUTTONDBLCLK || tray_ev == NIN_SELECT) {
            ShowAndRestore();
            if (callbacks_.on_tray_activate) {
                callbacks_.on_tray_activate();
            }
        } else if (tray_ev == WM_RBUTTONUP || tray_ev == WM_CONTEXTMENU) {
            ShowTrayContextMenu();
        }
        return 0;
    }
    case WM_COMMAND: {
        const auto cmd = static_cast<std::uint32_t>(LOWORD(wparam));
        if (cmd == kTrayCmdShow) {
            ShowAndRestore();
        } else if (callbacks_.on_tray_command) {
            callbacks_.on_tray_command(cmd);
        }
        return 0;
    }
    case WM_CLOSE: {
        if (callbacks_.on_close_requested && callbacks_.on_close_requested()) {
            if (is_main_window_) {
                MinimizeToTray();
            }
            return 0;
        }
        DestroyWindow(hwnd);
        return 0;
    }
    case WM_CLIPBOARDUPDATE: {
        if (is_main_window_ && callbacks_.on_clipboard_update) {
            callbacks_.on_clipboard_update();
        }
        return 0;
    }
    case WM_DESTROY: {
        if (is_main_window_) {
            RemoveClipboardFormatListener(hwnd_);
            (void)GetPlacementState();
        }
        RemoveTrayIcon();
        hwnd_ = nullptr;
        auto on_destroyed = std::move(callbacks_.on_destroyed);
        if (on_destroyed) {
            on_destroyed();
        }
        if (is_main_window_) {
            PostQuitMessage(0);
        }
        return 0;
    }
    default:
        if (is_main_window_ && taskbar_btn_created_msg_ != 0U && msg == taskbar_btn_created_msg_) {
            if (taskbar_list_ == nullptr) {
                ITaskbarList3* tbl = nullptr;
                if (SUCCEEDED(CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER,
                                               IID_ITaskbarList3,
                                               reinterpret_cast<void**>(&tbl))) &&
                    tbl != nullptr) {
                    if (SUCCEEDED(tbl->HrInit())) {
                        taskbar_list_ = tbl;
                    } else {
                        tbl->Release();
                    }
                }
            }
            return 0;
        }
        break;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

void Win32Window::SetPreventSleep(bool active) noexcept {
    if (active == sleep_inhibited_) {
        return;
    }
    sleep_inhibited_ = active;
    if (active) {
        (void)SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED);
    } else {
        (void)SetThreadExecutionState(ES_CONTINUOUS);
    }
}

} // namespace pigeon

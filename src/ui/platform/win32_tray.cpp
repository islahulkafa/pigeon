#include "ui/platform/win32_window.hpp"

#include "ui/platform/win32_utf.hpp"

#include <algorithm>
#include <shellapi.h>

namespace pigeon {

namespace {

constexpr UINT kWmTrayCallback = WM_APP + 2;
constexpr UINT kTrayIconId = 1;

[[nodiscard]] HICON LoadPigeonHicon(int size) noexcept {
    return static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1),
                                         IMAGE_ICON, size, size, LR_DEFAULTCOLOR));
}

} // namespace

void RegisterNotificationIdentity() noexcept {
    std::wstring icon_uri;
    wchar_t local_app[MAX_PATH]{};
    const DWORD app_len = GetEnvironmentVariableW(L"LOCALAPPDATA", local_app, MAX_PATH);
    if (app_len > 0U && app_len < MAX_PATH) {
        std::wstring dir = std::wstring(local_app, app_len) + L"\\Pigeon";
        (void)CreateDirectoryW(dir.c_str(), nullptr);
        std::wstring png_path = dir + L"\\pigeon_icon.png";
        HRSRC res = FindResourceW(nullptr, MAKEINTRESOURCEW(2), RT_RCDATA);
        if (res != nullptr) {
            HGLOBAL loaded = LoadResource(nullptr, res);
            const DWORD sz = SizeofResource(nullptr, res);
            const void* ptr = loaded != nullptr ? LockResource(loaded) : nullptr;
            if (ptr != nullptr && sz > 0U) {
                WIN32_FILE_ATTRIBUTE_DATA fad{};
                const bool up_to_date =
                    GetFileAttributesExW(png_path.c_str(), GetFileExInfoStandard, &fad) != FALSE &&
                    fad.nFileSizeLow == sz && fad.nFileSizeHigh == 0U;
                if (up_to_date) {
                    icon_uri = std::move(png_path);
                } else {
                    HANDLE hf = CreateFileW(png_path.c_str(), GENERIC_WRITE, 0, nullptr,
                                            CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
                    if (hf != INVALID_HANDLE_VALUE) {
                        DWORD written = 0;
                        if (WriteFile(hf, ptr, sz, &written, nullptr) && written == sz) {
                            icon_uri = std::move(png_path);
                        }
                        CloseHandle(hf);
                    }
                }
            }
        }
    }
    if (icon_uri.empty()) {
        wchar_t exe_path[MAX_PATH]{};
        const DWORD len = GetModuleFileNameW(nullptr, exe_path, MAX_PATH);
        if (len > 0U && len < MAX_PATH) {
            icon_uri.assign(exe_path, len);
        }
    }
    if (icon_uri.empty()) {
        return;
    }

    HKEY aumid_key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Classes\\AppUserModelId\\Pigeon.Desktop",
                        0, nullptr, REG_OPTION_NON_VOLATILE, KEY_QUERY_VALUE | KEY_SET_VALUE,
                        nullptr, &aumid_key, nullptr) == ERROR_SUCCESS) {
        wchar_t existing_uri[MAX_PATH]{};
        DWORD uri_bytes = sizeof(existing_uri);
        if (RegQueryValueExW(aumid_key, L"IconUri", nullptr, nullptr,
                             reinterpret_cast<LPBYTE>(existing_uri), &uri_bytes) != ERROR_SUCCESS ||
            icon_uri != existing_uri) {
            const wchar_t display_name[] = L"Pigeon";
            (void)RegSetValueExW(aumid_key, L"DisplayName", 0, REG_SZ,
                                 reinterpret_cast<const BYTE*>(display_name), sizeof(display_name));
            (void)RegSetValueExW(aumid_key, L"IconUri", 0, REG_SZ,
                                 reinterpret_cast<const BYTE*>(icon_uri.c_str()),
                                 static_cast<DWORD>((icon_uri.size() + 1U) * sizeof(wchar_t)));
        }
        RegCloseKey(aumid_key);
    }

    HKEY notif_key = nullptr;
    DWORD disp = 0;
    if (RegCreateKeyExW(
            HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Notifications\\Settings\\Pigeon.Desktop",
            0, nullptr, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, nullptr, &notif_key, &disp) ==
        ERROR_SUCCESS) {
        if (disp == REG_CREATED_NEW_KEY) {
            const DWORD enabled = 1;
            (void)RegSetValueExW(notif_key, L"Enabled", 0, REG_DWORD,
                                 reinterpret_cast<const BYTE*>(&enabled), sizeof(enabled));
            (void)RegSetValueExW(notif_key, L"ShowInActionCenter", 0, REG_DWORD,
                                 reinterpret_cast<const BYTE*>(&enabled), sizeof(enabled));
        }
        RegCloseKey(notif_key);
    }
}

void Win32Window::ShowToast(const ToastSpec& spec) noexcept {
    if (toast_manager_ && toast_manager_->Show(spec)) {
        return;
    }
    ShowTrayBalloon(Utf8ToWide(spec.title), Utf8ToWide(spec.body));
}

void Win32Window::DismissToast(std::string_view tag) noexcept {
    if (toast_manager_) {
        toast_manager_->Dismiss(tag);
    }
}

void Win32Window::ShowTrayBalloon(const std::wstring& title, const std::wstring& message) noexcept {
    if (!tray_added_ || hwnd_ == nullptr) {
        return;
    }
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd_;
    nid.uID = kTrayIconId;
    nid.uFlags = NIF_INFO | NIF_ICON;
    nid.hIcon = tray_icon_ != nullptr ? tray_icon_ : LoadIconW(nullptr, IDI_APPLICATION);
    nid.dwInfoFlags = NIIF_NONE;
    wcsncpy_s(nid.szInfoTitle, title.c_str(), _TRUNCATE);
    wcsncpy_s(nid.szInfo, message.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

void Win32Window::AddTrayIcon() noexcept {
    if (tray_added_ || hwnd_ == nullptr) {
        return;
    }
    if (tray_icon_ == nullptr) {
        const UINT tray_dpi = GetDpiForWindow(hwnd_);
        const int tray_sz =
            std::max(16, static_cast<int>(GetSystemMetricsForDpi(SM_CXSMICON, tray_dpi)));
        tray_icon_ = LoadPigeonHicon(tray_sz);
    }
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd_;
    nid.uID = kTrayIconId;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = kWmTrayCallback;
    nid.hIcon = tray_icon_ != nullptr ? tray_icon_ : LoadIconW(nullptr, IDI_APPLICATION);
    wcsncpy_s(nid.szTip, L"Pigeon", _TRUNCATE);
    if (Shell_NotifyIconW(NIM_ADD, &nid)) {
        tray_added_ = true;
        nid.uVersion = NOTIFYICON_VERSION_4;
        (void)Shell_NotifyIconW(NIM_SETVERSION, &nid);
    }
}

void Win32Window::RemoveTrayIcon() noexcept {
    if (tray_added_ && hwnd_ != nullptr) {
        NOTIFYICONDATAW nid{};
        nid.cbSize = sizeof(nid);
        nid.hWnd = hwnd_;
        nid.uID = kTrayIconId;
        Shell_NotifyIconW(NIM_DELETE, &nid);
        tray_added_ = false;
    }
    if (tray_icon_ != nullptr) {
        DestroyIcon(tray_icon_);
        tray_icon_ = nullptr;
    }
}

void Win32Window::ShowTrayContextMenu() noexcept {
    HMENU menu = CreatePopupMenu();
    if (menu == nullptr) {
        return;
    }
    AppendMenuW(menu, MF_STRING, kTrayCmdShow, L"Show Pigeon");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (tray_discoverable_ ? MF_CHECKED : MF_UNCHECKED),
                kTrayCmdToggleDiscoverable, L"Discoverable");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kTrayCmdExit, L"Exit");

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd_);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, hwnd_, nullptr);
    DestroyMenu(menu);
}

} // namespace pigeon

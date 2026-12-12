#include "ui/platform/windows_integration.hpp"

#include "ui/layout/ipc_codec.hpp"
#include "ui/platform/platform_integration.hpp"

namespace pigeon {
namespace {

constexpr wchar_t kSingleInstanceMutexName[] = L"Local\\PigeonLanShareSingleInstance";
constexpr wchar_t kPersonalizeSubkey[] =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";
constexpr wchar_t kRunSubkey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kRunValueName[] = L"Pigeon";
constexpr wchar_t kFileShellSubkey[] = L"Software\\Classes\\*\\shell\\SendWithPigeon";
constexpr wchar_t kDirShellSubkey[] = L"Software\\Classes\\Directory\\shell\\SendWithPigeon";

[[nodiscard]] std::wstring CurrentExePathW() noexcept {
    std::wstring buf(MAX_PATH, L'\0');
    for (;;) {
        const DWORD len = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (len == 0) {
            return {};
        }
        if (len < buf.size() - 1) {
            buf.resize(len);
            return buf;
        }
        buf.resize(buf.size() * 2);
    }
}

[[nodiscard]] bool WriteRegString(HKEY root, const wchar_t* subkey, const wchar_t* value_name,
                                  const std::wstring& value) noexcept {
    HKEY hkey = nullptr;
    if (RegCreateKeyExW(root, subkey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &hkey, nullptr) !=
        ERROR_SUCCESS) {
        return false;
    }
    const DWORD bytes = static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t));
    const LSTATUS st = RegSetValueExW(hkey, value_name, 0, REG_SZ,
                                      reinterpret_cast<const BYTE*>(value.c_str()), bytes);
    RegCloseKey(hkey);
    return st == ERROR_SUCCESS;
}

[[nodiscard]] bool RegisterVerb(const wchar_t* subkey, const std::wstring& exe_path) noexcept {
    const std::wstring cmd_subkey = std::wstring(subkey) + L"\\command";
    const std::wstring icon_val = L"\"" + exe_path + L"\",0";
    const std::wstring cmd_val = L"\"" + exe_path + L"\" \"%1\"";
    return WriteRegString(HKEY_CURRENT_USER, subkey, nullptr, L"Send with Pigeon") &&
           WriteRegString(HKEY_CURRENT_USER, subkey, L"Icon", icon_val) &&
           WriteRegString(HKEY_CURRENT_USER, cmd_subkey.c_str(), nullptr, cmd_val);
}

} // namespace

Win32SingleInstanceGuard::~Win32SingleInstanceGuard() noexcept {
    if (mutex_ != nullptr) {
        CloseHandle(mutex_);
        mutex_ = nullptr;
    }
}

bool Win32SingleInstanceGuard::AcquireOrForward(std::span<const std::string> args) noexcept {
    mutex_ = CreateMutexW(nullptr, FALSE, kSingleInstanceMutexName);
    if (mutex_ == nullptr) {
        return true;
    }
    if (GetLastError() != ERROR_ALREADY_EXISTS) {
        return true;
    }

    HWND target = nullptr;
    for (int attempt = 0; attempt < 10; ++attempt) {
        target = FindWindowW(kPigeonWindowClassName, nullptr);
        if (target != nullptr) {
            break;
        }
        Sleep(50);
    }
    if (target != nullptr) {
        DWORD target_pid = 0;
        GetWindowThreadProcessId(target, &target_pid);
        if (target_pid != 0) {
            AllowSetForegroundWindow(target_pid);
        }
        const std::string payload = EncodeIpcArgs(args);
        COPYDATASTRUCT cds{};
        cds.dwData = kPigeonIpcCopyDataMagic;
        cds.cbData = static_cast<DWORD>(payload.size());
        cds.lpData = payload.empty() ? nullptr : const_cast<char*>(payload.data());
        DWORD_PTR result = 0;
        SendMessageTimeoutW(target, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&cds),
                            SMTO_ABORTIFHUNG, 2000, &result);
    }

    CloseHandle(mutex_);
    mutex_ = nullptr;
    return false;
}

struct SingleInstanceGuard::Impl {
    Win32SingleInstanceGuard guard;
};

SingleInstanceGuard::SingleInstanceGuard() : impl_(std::make_unique<Impl>()) {}
SingleInstanceGuard::~SingleInstanceGuard() noexcept = default;

bool SingleInstanceGuard::AcquireOrForward(std::span<const std::string> args) noexcept {
    return impl_->guard.AcquireOrForward(args);
}

bool SystemPrefersDarkTheme() noexcept {
    DWORD value = 0;
    DWORD bytes = sizeof(value);
    const LSTATUS st = RegGetValueW(HKEY_CURRENT_USER, kPersonalizeSubkey, L"AppsUseLightTheme",
                                    RRF_RT_REG_DWORD, nullptr, &value, &bytes);
    if (st != ERROR_SUCCESS) {
        return true;
    }
    return value == 0;
}

bool IsStartWithWindowsEnabled() noexcept {
    DWORD type = 0;
    DWORD bytes = 0;
    const LSTATUS st = RegGetValueW(HKEY_CURRENT_USER, kRunSubkey, kRunValueName, RRF_RT_REG_SZ,
                                    &type, nullptr, &bytes);
    return st == ERROR_SUCCESS && bytes > sizeof(wchar_t);
}

bool SetStartWithWindowsEnabled(bool enabled) noexcept {
    if (!enabled) {
        const LSTATUS st = RegDeleteKeyValueW(HKEY_CURRENT_USER, kRunSubkey, kRunValueName);
        return st == ERROR_SUCCESS || st == ERROR_FILE_NOT_FOUND;
    }
    const std::wstring exe = CurrentExePathW();
    if (exe.empty()) {
        return false;
    }
    return WriteRegString(HKEY_CURRENT_USER, kRunSubkey, kRunValueName,
                          L"\"" + exe + L"\" --minimized");
}

bool IsExplorerContextMenuEnabled() noexcept {
    const std::wstring file_cmd = std::wstring(kFileShellSubkey) + L"\\command";
    DWORD bytes = 0;
    const LSTATUS st =
        RegGetValueW(HKEY_CURRENT_USER, file_cmd.c_str(), nullptr, RRF_RT_REG_SZ, nullptr, nullptr,
                     &bytes);
    return st == ERROR_SUCCESS && bytes > sizeof(wchar_t);
}

bool SetExplorerContextMenuEnabled(bool enabled) noexcept {
    if (!enabled) {
        const LSTATUS st1 = RegDeleteTreeW(HKEY_CURRENT_USER, kFileShellSubkey);
        const LSTATUS st2 = RegDeleteTreeW(HKEY_CURRENT_USER, kDirShellSubkey);
        const bool ok1 = (st1 == ERROR_SUCCESS || st1 == ERROR_FILE_NOT_FOUND);
        const bool ok2 = (st2 == ERROR_SUCCESS || st2 == ERROR_FILE_NOT_FOUND);
        return ok1 && ok2;
    }
    const std::wstring exe = CurrentExePathW();
    if (exe.empty()) {
        return false;
    }
    return RegisterVerb(kFileShellSubkey, exe) && RegisterVerb(kDirShellSubkey, exe);
}

} // namespace pigeon

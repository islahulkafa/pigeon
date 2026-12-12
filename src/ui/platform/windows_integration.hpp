#pragma once

#include <cstdint>
#include <span>
#include <string>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace pigeon {

inline constexpr ULONG_PTR kPigeonIpcCopyDataMagic = 0x5049474EULL;
inline constexpr wchar_t kPigeonWindowClassName[] = L"PigeonMainWindowClass";

class Win32SingleInstanceGuard {
public:
    Win32SingleInstanceGuard() = default;
    ~Win32SingleInstanceGuard() noexcept;

    Win32SingleInstanceGuard(const Win32SingleInstanceGuard&) = delete;
    Win32SingleInstanceGuard& operator=(const Win32SingleInstanceGuard&) = delete;

    [[nodiscard]] bool AcquireOrForward(std::span<const std::string> args) noexcept;

private:
    HANDLE mutex_{nullptr};
};

[[nodiscard]] bool SystemPrefersDarkTheme() noexcept;

[[nodiscard]] bool IsStartWithWindowsEnabled() noexcept;
[[nodiscard]] bool SetStartWithWindowsEnabled(bool enabled) noexcept;
[[nodiscard]] bool IsExplorerContextMenuEnabled() noexcept;
[[nodiscard]] bool SetExplorerContextMenuEnabled(bool enabled) noexcept;

} // namespace pigeon

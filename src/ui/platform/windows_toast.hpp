#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "ui/layout/toast_codec.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace pigeon {

inline constexpr wchar_t kPigeonAumid[] = L"Pigeon.Desktop";

void EnsureStartMenuShortcut(std::wstring_view aumid) noexcept;

class WindowsToastManager {
public:
    WindowsToastManager(HWND hwnd, UINT wake_msg, std::wstring aumid);
    ~WindowsToastManager() noexcept;

    WindowsToastManager(const WindowsToastManager&) = delete;
    WindowsToastManager& operator=(const WindowsToastManager&) = delete;

    [[nodiscard]] bool Initialize() noexcept;
    [[nodiscard]] bool Show(const ToastSpec& spec) noexcept;
    void Dismiss(std::string_view tag) noexcept;
    [[nodiscard]] std::vector<std::string> DrainPendingActions();

    void EnqueueActionFromCallback(std::string args);
    void OnToastClosedFromCallback(const std::string& tag);

private:
    struct Impl;
    HWND hwnd_{nullptr};
    UINT wake_msg_{0};
    std::wstring aumid_;
    std::mutex action_mu_;
    std::vector<std::string> pending_actions_;
    std::unique_ptr<Impl> impl_;
};

} // namespace pigeon

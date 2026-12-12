#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

#include "ui/layout/toast_codec.hpp"

namespace pigeon {

struct LinuxDbusCallbacks {
    std::function<void(std::string action_args)> on_toast_action;
    std::function<void()> on_tray_activate;
    std::function<void(std::uint32_t command_id)> on_tray_command;
    std::function<void()> on_theme_changed;
};

class LinuxDbusService {
public:
    LinuxDbusService();
    ~LinuxDbusService() noexcept;

    LinuxDbusService(const LinuxDbusService&) = delete;
    LinuxDbusService& operator=(const LinuxDbusService&) = delete;

    bool Start(LinuxDbusCallbacks callbacks);
    void Stop() noexcept;

    void ShowToast(const ToastSpec& spec) noexcept;
    void DismissToast(std::string_view tag) noexcept;
    void SetTrayDiscoverableChecked(bool checked) noexcept;
    void SetPreventSleep(bool active) noexcept;

    [[nodiscard]] static bool QueryPrefersDarkTheme() noexcept;
    [[nodiscard]] static bool RevealInFileManager(const std::filesystem::path& path) noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace pigeon

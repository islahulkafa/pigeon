#pragma once

#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace pigeon {

class SingleInstanceGuard {
public:
    SingleInstanceGuard();
    ~SingleInstanceGuard() noexcept;

    SingleInstanceGuard(const SingleInstanceGuard&) = delete;
    SingleInstanceGuard& operator=(const SingleInstanceGuard&) = delete;

    [[nodiscard]] bool AcquireOrForward(std::span<const std::string> args) noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

[[nodiscard]] bool SystemPrefersDarkTheme() noexcept;
void SetPlatformIpcHandler(std::function<void(std::vector<std::string>)> handler);

[[nodiscard]] std::string_view StartAtLoginLabel() noexcept;
[[nodiscard]] bool IsStartAtLoginEnabled() noexcept;
[[nodiscard]] bool SetStartAtLoginEnabled(bool enabled) noexcept;

[[nodiscard]] bool SupportsContextMenuToggle() noexcept;
[[nodiscard]] bool IsContextMenuEnabled() noexcept;
[[nodiscard]] bool SetContextMenuEnabled(bool enabled) noexcept;

} // namespace pigeon

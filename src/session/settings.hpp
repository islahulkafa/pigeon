#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

#include "core/device_info.hpp"
#include "core/result.hpp"
#include "discovery/discovery_codec.hpp"

namespace pigeon {

enum class ThemeMode : std::uint8_t { System = 0, Dark = 1, Light = 2 };

struct SessionSettings {
    std::string device_name;
    std::filesystem::path download_dir;
    std::filesystem::path data_dir;
    std::uint16_t listen_port{0};
    std::uint16_t discovery_port{kDiscoveryPort};
    DevicePlatform platform{DevicePlatform::Windows};
    bool stay_discoverable_in_tray{true};
    bool auto_accept_trusted{true};
    bool clipboard_sync_enabled{false};
    bool require_external_sinks{false};
    bool loopback_only{false};
    ThemeMode theme_mode{ThemeMode::System};
    std::uint64_t send_speed_limit_bps{0};
    std::uint64_t receive_speed_limit_bps{0};

    [[nodiscard]] static SessionSettings Default();
    [[nodiscard]] static std::filesystem::path DefaultDataDir();
    [[nodiscard]] static std::filesystem::path DefaultDownloadDir();
    [[nodiscard]] static std::string DefaultDeviceName();
};

[[nodiscard]] Result<SessionSettings> LoadSettings(const std::filesystem::path& path);
[[nodiscard]] Result<void> SaveSettingsAtomic(const std::filesystem::path& path,
                                              const SessionSettings& settings);

} // namespace pigeon

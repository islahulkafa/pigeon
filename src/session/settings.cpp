#include "session/settings.hpp"

#include "core/encoding.hpp"
#include "platform/file_io.hpp"

#include <cstdlib>
#include <format>
#include <optional>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shlobj.h>
#else
#include <unistd.h>
#endif

namespace pigeon {

namespace {

#if defined(__linux__) && !defined(__ANDROID__)
[[nodiscard]] std::optional<std::filesystem::path> ReadEnvAbsolutePath(const char* name) {
    const char* raw = std::getenv(name);
    if (raw == nullptr || raw[0] == '\0') {
        return std::nullopt;
    }
    std::filesystem::path p(raw);
    if (!p.is_absolute()) {
        return std::nullopt;
    }
    return p;
}

[[nodiscard]] std::string_view TrimAscii(std::string_view sv) noexcept {
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t')) {
        sv.remove_prefix(1U);
    }
    while (!sv.empty() &&
           (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r')) {
        sv.remove_suffix(1U);
    }
    return sv;
}

[[nodiscard]] std::optional<std::filesystem::path>
ResolveXdgDownloadDirFromFile(const std::filesystem::path& home) {
    const std::filesystem::path config_home =
        ReadEnvAbsolutePath("XDG_CONFIG_HOME").value_or(home / ".config");
    const std::filesystem::path dirs_file = config_home / "user-dirs.dirs";
    std::error_code ec;
    if (!std::filesystem::exists(dirs_file, ec)) {
        return std::nullopt;
    }
    auto raw = ReadWholeFile(dirs_file, 65536U);
    if (!raw) {
        return std::nullopt;
    }
    const std::string text(reinterpret_cast<const char*>(raw->data()), raw->size());
    std::istringstream iss(text);
    std::string line;
    constexpr std::string_view kKey = "XDG_DOWNLOAD_DIR=";
    while (std::getline(iss, line)) {
        std::string_view sv = TrimAscii(line);
        if (sv.empty() || sv.front() == '#' || !sv.starts_with(kKey)) {
            continue;
        }
        sv.remove_prefix(kKey.size());
        sv = TrimAscii(sv);
        if (sv.size() >= 2U &&
            ((sv.front() == '"' && sv.back() == '"') || (sv.front() == '\'' && sv.back() == '\''))) {
            sv = sv.substr(1U, sv.size() - 2U);
        }
        if (sv == "$HOME" || sv == "${HOME}") {
            return home;
        }
        if (sv.starts_with("$HOME/")) {
            return home / std::filesystem::path(sv.substr(6U));
        }
        if (sv.starts_with("${HOME}/")) {
            return home / std::filesystem::path(sv.substr(8U));
        }
        std::filesystem::path p(sv);
        if (p.is_absolute()) {
            return p;
        }
    }
    return std::nullopt;
}
#endif

} // namespace

std::filesystem::path SessionSettings::DefaultDataDir() {
#ifdef _WIN32
    PWSTR raw = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &raw)) && raw != nullptr) {
        std::filesystem::path p(raw);
        CoTaskMemFree(raw);
        return p / "Pigeon";
    }
    return std::filesystem::temp_directory_path() / "Pigeon";
#elif defined(__linux__) && !defined(__ANDROID__)
    if (auto xdg_data = ReadEnvAbsolutePath("XDG_DATA_HOME")) {
        return *xdg_data / "pigeon";
    }
    if (auto home = ReadEnvAbsolutePath("HOME")) {
        return *home / ".local" / "share" / "pigeon";
    }
    return std::filesystem::temp_directory_path() / "pigeon";
#else
    return std::filesystem::temp_directory_path() / "pigeon";
#endif
}

std::filesystem::path SessionSettings::DefaultDownloadDir() {
#ifdef _WIN32
    PWSTR raw = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, 0, nullptr, &raw)) && raw != nullptr) {
        std::filesystem::path p(raw);
        CoTaskMemFree(raw);
        return p / "Pigeon";
    }
    return DefaultDataDir() / "Downloads";
#elif defined(__linux__) && !defined(__ANDROID__)
    if (auto xdg_dl = ReadEnvAbsolutePath("XDG_DOWNLOAD_DIR")) {
        return *xdg_dl / "Pigeon";
    }
    if (auto home = ReadEnvAbsolutePath("HOME")) {
        if (auto configured = ResolveXdgDownloadDirFromFile(*home)) {
            return *configured / "Pigeon";
        }
        return *home / "Downloads" / "Pigeon";
    }
    return DefaultDataDir() / "Downloads";
#else
    return DefaultDataDir() / "Downloads";
#endif
}

std::string SessionSettings::DefaultDeviceName() {
#ifdef _WIN32
    wchar_t buf[MAX_COMPUTERNAME_LENGTH + 1]{};
    DWORD len = MAX_COMPUTERNAME_LENGTH + 1;
    if (GetComputerNameW(buf, &len) != FALSE && len > 0) {
        const int needed = WideCharToMultiByte(CP_UTF8, 0, buf, static_cast<int>(len), nullptr, 0,
                                               nullptr, nullptr);
        if (needed > 0) {
            std::string out(static_cast<std::size_t>(needed), '\0');
            WideCharToMultiByte(CP_UTF8, 0, buf, static_cast<int>(len), out.data(), needed, nullptr,
                                nullptr);
            return SanitizeDeviceName(out);
        }
    }
    return "Windows PC";
#else
    char buf[128]{};
    if (::gethostname(buf, sizeof(buf) - 1U) == 0 && buf[0] != '\0') {
        return SanitizeDeviceName(buf);
    }
    return "Pigeon Device";
#endif
}

SessionSettings SessionSettings::Default() {
    SessionSettings s;
    s.device_name = DefaultDeviceName();
    s.data_dir = DefaultDataDir();
    s.download_dir = DefaultDownloadDir();
#ifdef __ANDROID__
    s.platform = DevicePlatform::Android;
    s.stay_discoverable_in_tray = false;
    s.require_external_sinks = true;
#elif defined(_WIN32)
    s.platform = DevicePlatform::Windows;
    s.stay_discoverable_in_tray = true;
    s.require_external_sinks = false;
#elif defined(__linux__)
    s.platform = DevicePlatform::Linux;
    s.stay_discoverable_in_tray = true;
    s.require_external_sinks = false;
#else
    s.platform = DevicePlatform::Unknown;
    s.stay_discoverable_in_tray = false;
    s.require_external_sinks = false;
#endif
    return s;
}

Result<SessionSettings> LoadSettings(const std::filesystem::path& path) {
    SessionSettings s = SessionSettings::Default();
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        return s;
    }

    auto raw = ReadWholeFile(path, 65536U);
    if (!raw) {
        return std::unexpected(raw.error());
    }
    const std::string text(reinterpret_cast<const char*>(raw->data()), raw->size());

    std::istringstream iss(text);
    std::string line;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const auto eq = line.find('=');
        if (eq == std::string::npos) {
            continue;
        }
        const std::string_view key(line.data(), eq);
        const std::string_view val(line.data() + eq + 1U, line.size() - eq - 1U);
        if (key == "device_name" && !val.empty()) {
            s.device_name = SanitizeDeviceName(val);
        } else if (key == "download_dir" && !val.empty()) {
            s.download_dir = Utf8ToPath(val);
        } else if (key == "listen_port") {
            s.listen_port = static_cast<std::uint16_t>(std::strtoul(std::string(val).c_str(), nullptr, 10));
        } else if (key == "stay_discoverable") {
            s.stay_discoverable_in_tray = (val == "1" || val == "true");
        } else if (key == "auto_accept_trusted") {
            s.auto_accept_trusted = (val == "1" || val == "true");
        } else if (key == "theme_mode") {
            const auto m = std::strtoul(std::string(val).c_str(), nullptr, 10);
            if (m <= 2UL) {
                s.theme_mode = static_cast<ThemeMode>(m);
            }
        } else if (key == "send_speed_limit_bps") {
            s.send_speed_limit_bps = std::strtoull(std::string(val).c_str(), nullptr, 10);
        } else if (key == "receive_speed_limit_bps") {
            s.receive_speed_limit_bps = std::strtoull(std::string(val).c_str(), nullptr, 10);
        } else if (key == "clipboard_sync_enabled") {
            s.clipboard_sync_enabled = (val == "1" || val == "true");
        }
    }
    return s;
}

Result<void> SaveSettingsAtomic(const std::filesystem::path& path,
                                const SessionSettings& settings) {
    const std::string body = std::format(
        "device_name={}\n"
        "download_dir={}\n"
        "listen_port={}\n"
        "stay_discoverable={}\n"
        "auto_accept_trusted={}\n"
        "theme_mode={}\n"
        "send_speed_limit_bps={}\n"
        "receive_speed_limit_bps={}\n"
        "clipboard_sync_enabled={}\n",
        SanitizeDeviceName(settings.device_name), PathToUtf8(settings.download_dir),
        settings.listen_port, settings.stay_discoverable_in_tray ? 1 : 0,
        settings.auto_accept_trusted ? 1 : 0, static_cast<int>(settings.theme_mode),
        settings.send_speed_limit_bps, settings.receive_speed_limit_bps,
        settings.clipboard_sync_enabled ? 1 : 0);

    return AtomicWriteFile(
        path, std::span<const std::byte>(reinterpret_cast<const std::byte*>(body.data()),
                                         body.size()));
}

} // namespace pigeon

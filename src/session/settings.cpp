#include "session/settings.hpp"

#include "platform/file.hpp"

#include <cstdlib>
#include <format>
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

[[nodiscard]] std::string PathToUtf8(const std::filesystem::path& p) {
    const auto u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

[[nodiscard]] std::filesystem::path Utf8ToPath(std::string_view s) {
    return std::filesystem::path(std::u8string(s.begin(), s.end()));
}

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
#else
    s.platform = DevicePlatform::Windows;
    s.stay_discoverable_in_tray = true;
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

    auto f = NativeFile::OpenReadOnly(path);
    if (!f) {
        return std::unexpected(f.error());
    }
    auto sz = f->Size();
    if (!sz || *sz > 65536U) {
        return MakeError(ErrorCode::ParseError, "Settings file invalid size");
    }
    std::string text(static_cast<std::size_t>(*sz), '\0');
    std::size_t pos = 0;
    while (pos < text.size()) {
        auto n = f->ReadAt(pos, std::span<std::byte>(reinterpret_cast<std::byte*>(text.data() + pos),
                                                     text.size() - pos));
        if (!n || *n == 0U) {
            break;
        }
        pos += *n;
    }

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
        "theme_mode={}\n",
        SanitizeDeviceName(settings.device_name), PathToUtf8(settings.download_dir),
        settings.listen_port, settings.stay_discoverable_in_tray ? 1 : 0,
        settings.auto_accept_trusted ? 1 : 0, static_cast<int>(settings.theme_mode));

    auto tmp = path;
    tmp += ".tmp";
    {
        auto f = NativeFile::CreateTruncated(tmp, true);
        if (!f) {
            return std::unexpected(f.error());
        }
        const auto bytes = std::span<const std::byte>(
            reinterpret_cast<const std::byte*>(body.data()), body.size());
        std::size_t written = 0;
        while (written < bytes.size()) {
            auto n = f->WriteAt(written, bytes.subspan(written));
            if (!n) {
                return std::unexpected(n.error());
            }
            written += *n;
        }
        if (auto fl = f->Flush(); !fl) {
            return std::unexpected(fl.error());
        }
    }
    std::error_code ec;
    std::filesystem::rename(tmp, path, ec);
    if (ec) {
        std::filesystem::remove(tmp, ec);
        return MakeError(ErrorCode::IoError,
                         std::format("Atomic rename of settings failed: {}", ec.message()));
    }
    return {};
}

} // namespace pigeon

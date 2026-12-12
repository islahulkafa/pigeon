#include <gtest/gtest.h>

#include "session/settings.hpp"
#include "trust/identity_store.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <sys/stat.h>

namespace {

class ScopedEnvVar {
public:
    ScopedEnvVar(const char* name, std::optional<std::string> value) : name_(name) {
        if (const char* cur = std::getenv(name_)) {
            had_prev_ = true;
            prev_ = cur;
        }
        if (value.has_value()) {
            ::setenv(name_, value->c_str(), 1);
        } else {
            ::unsetenv(name_);
        }
    }
    ~ScopedEnvVar() {
        if (had_prev_) {
            ::setenv(name_, prev_.c_str(), 1);
        } else {
            ::unsetenv(name_);
        }
    }

    ScopedEnvVar(const ScopedEnvVar&) = delete;
    ScopedEnvVar& operator=(const ScopedEnvVar&) = delete;

private:
    const char* name_;
    bool had_prev_{false};
    std::string prev_;
};

class TempDirGuard {
public:
    explicit TempDirGuard(const std::string& name) {
        path_ = std::filesystem::temp_directory_path() / name;
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
        std::filesystem::create_directories(path_, ec);
    }
    ~TempDirGuard() {
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
    }
    const std::filesystem::path& Path() const noexcept { return path_; }

private:
    std::filesystem::path path_;
};

mode_t ModeOf(const std::filesystem::path& p) {
    struct stat st{};
    if (::stat(p.c_str(), &st) != 0) {
        return 0;
    }
    return st.st_mode & 0777;
}

TEST(LinuxPlatformTest, DefaultSettingsReflectLinux) {
    const auto s = pigeon::SessionSettings::Default();
    EXPECT_EQ(s.platform, pigeon::DevicePlatform::Linux);
    EXPECT_TRUE(s.stay_discoverable_in_tray);
    EXPECT_FALSE(s.require_external_sinks);
}

TEST(LinuxPlatformTest, XdgDataAndDownloadPathsResolveCorrectly) {
    TempDirGuard root("pigeon_test_xdg_paths");
    const auto fake_home = root.Path() / "home";
    const auto xdg_data = root.Path() / "xdg_data";
    const auto xdg_cfg = root.Path() / "xdg_config";
    const auto xdg_dl = root.Path() / "xdg_dl";
    std::filesystem::create_directories(fake_home);
    std::filesystem::create_directories(xdg_cfg);

    ScopedEnvVar env_home("HOME", fake_home.string());
    ScopedEnvVar env_data("XDG_DATA_HOME", xdg_data.string());
    ScopedEnvVar env_cfg("XDG_CONFIG_HOME", xdg_cfg.string());
    ScopedEnvVar env_dl("XDG_DOWNLOAD_DIR", std::nullopt);

    EXPECT_EQ(pigeon::SessionSettings::DefaultDataDir(), xdg_data / "pigeon");

    {
        ScopedEnvVar no_xdg_data("XDG_DATA_HOME", std::nullopt);
        EXPECT_EQ(pigeon::SessionSettings::DefaultDataDir(), fake_home / ".local" / "share" / "pigeon");
    }

    EXPECT_EQ(pigeon::SessionSettings::DefaultDownloadDir(), fake_home / "Downloads" / "Pigeon");

    {
        std::ofstream ofs(xdg_cfg / "user-dirs.dirs");
        ofs << "# user dirs\n"
            << "XDG_DOWNLOAD_DIR=\"$HOME/MyDrop\"\n";
    }
    EXPECT_EQ(pigeon::SessionSettings::DefaultDownloadDir(), fake_home / "MyDrop" / "Pigeon");

    {
        ScopedEnvVar direct_dl("XDG_DOWNLOAD_DIR", xdg_dl.string());
        EXPECT_EQ(pigeon::SessionSettings::DefaultDownloadDir(), xdg_dl / "Pigeon");
    }
}

TEST(LinuxPlatformTest, IdentityStoreEnforcesRestrictivePermissions) {
    TempDirGuard root("pigeon_test_identity_perms");
    const auto data_dir = root.Path() / "nested_data";

    auto id1 = pigeon::IdentityStore::LoadOrCreate(data_dir);
    ASSERT_TRUE(id1.has_value()) << id1.error().ToString();
    EXPECT_EQ(ModeOf(data_dir), 0700U);
    EXPECT_EQ(ModeOf(data_dir / "identity.dat"), 0600U);

    // Loosen permissions and verify reload tightens them back to 0700 / 0600
    ASSERT_EQ(::chmod(data_dir.c_str(), 0755), 0);
    ASSERT_EQ(::chmod((data_dir / "identity.dat").c_str(), 0644), 0);

    auto id2 = pigeon::IdentityStore::LoadOrCreate(data_dir);
    ASSERT_TRUE(id2.has_value()) << id2.error().ToString();
    EXPECT_EQ(id1->fingerprint, id2->fingerprint);
    EXPECT_EQ(ModeOf(data_dir), 0700U);
    EXPECT_EQ(ModeOf(data_dir / "identity.dat"), 0600U);
}

} // namespace

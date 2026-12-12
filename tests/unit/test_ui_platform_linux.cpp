#include <gtest/gtest.h>

#include "ui/platform/platform_integration.hpp"
#include "ui/platform/ui_keys.hpp"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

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

TEST(LinuxUiPlatformTest, SingleInstanceGuardForwardsArgsOverUnixSocket) {
    TempDirGuard runtime_dir("pigeon_test_single_instance");
    ScopedEnvVar env_rt("XDG_RUNTIME_DIR", runtime_dir.Path().string());

    std::mutex mu;
    std::vector<std::string> received;
    bool got = false;
    pigeon::SetPlatformIpcHandler([&](std::vector<std::string> args) {
        std::scoped_lock lock(mu);
        received = std::move(args);
        got = true;
    });

    pigeon::SingleInstanceGuard primary;
    ASSERT_TRUE(primary.AcquireOrForward({}));

    pigeon::SingleInstanceGuard secondary;
    const std::vector<std::string> fwd{"/tmp/sample.txt", "--minimized"};
    EXPECT_FALSE(secondary.AcquireOrForward(fwd));

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (std::chrono::steady_clock::now() < deadline) {
        {
            std::scoped_lock lock(mu);
            if (got) {
                break;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    pigeon::SetPlatformIpcHandler({});

    std::scoped_lock lock(mu);
    ASSERT_TRUE(got);
    EXPECT_EQ(received, fwd);
}

TEST(LinuxUiPlatformTest, XdgAutostartWritesAndRemovesDesktopEntry) {
    TempDirGuard cfg_dir("pigeon_test_autostart");
    ScopedEnvVar env_cfg("XDG_CONFIG_HOME", cfg_dir.Path().string());

    EXPECT_EQ(pigeon::StartAtLoginLabel(), "Start minimized at login");
    EXPECT_FALSE(pigeon::SupportsContextMenuToggle());
    EXPECT_FALSE(pigeon::IsStartAtLoginEnabled());

    ASSERT_TRUE(pigeon::SetStartAtLoginEnabled(true));
    EXPECT_TRUE(pigeon::IsStartAtLoginEnabled());
    const auto desktop_file = cfg_dir.Path() / "autostart" / "pigeon.desktop";
    ASSERT_TRUE(std::filesystem::exists(desktop_file));

    std::ifstream ifs(desktop_file);
    std::string contents((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    EXPECT_NE(contents.find("--minimized"), std::string::npos);

    ASSERT_TRUE(pigeon::SetStartAtLoginEnabled(false));
    EXPECT_FALSE(pigeon::IsStartAtLoginEnabled());
    EXPECT_FALSE(std::filesystem::exists(desktop_file));
}

TEST(LinuxUiPlatformTest, KeyConstantsMatchDialogExpectations) {
    EXPECT_EQ(pigeon::kKeyEscape, 0x1BU);
    EXPECT_EQ(pigeon::kKeyReturn, 0x0DU);
    EXPECT_EQ(pigeon::kKeyTab, 0x09U);
    EXPECT_EQ(pigeon::kKeyBackspace, 0x08U);
    EXPECT_EQ(pigeon::kKeyDelete, 0x2EU);
    EXPECT_EQ(pigeon::kKeyF5, 0x74U);
}

} // namespace

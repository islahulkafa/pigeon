#include "ui/platform/platform_integration.hpp"

#include "platform/file_io.hpp"
#include "ui/layout/ipc_codec.hpp"
#include "ui/platform/linux_dbus.hpp"

#include <atomic>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <format>
#include <mutex>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <thread>
#include <unistd.h>

namespace pigeon {
namespace {

std::mutex g_ipc_mu;
std::function<void(std::vector<std::string>)> g_ipc_handler;

[[nodiscard]] std::filesystem::path SingleInstanceSocketPath() {
    if (const char* xdg = std::getenv("XDG_RUNTIME_DIR"); xdg != nullptr && xdg[0] != '\0') {
        return std::filesystem::path(xdg) / "pigeon.sock";
    }
    return std::filesystem::temp_directory_path() / std::format("pigeon-{}.sock", ::getuid());
}

[[nodiscard]] std::filesystem::path AutostartDesktopPath() {
    if (const char* cfg = std::getenv("XDG_CONFIG_HOME"); cfg != nullptr && cfg[0] != '\0') {
        return std::filesystem::path(cfg) / "autostart" / "pigeon.desktop";
    }
    if (const char* home = std::getenv("HOME"); home != nullptr && home[0] != '\0') {
        return std::filesystem::path(home) / ".config" / "autostart" / "pigeon.desktop";
    }
    return {};
}

[[nodiscard]] std::string CurrentExePath() noexcept {
    std::error_code ec;
    const auto p = std::filesystem::read_symlink("/proc/self/exe", ec);
    if (ec || p.empty()) {
        return {};
    }
    return p.string();
}

} // namespace

struct SingleInstanceGuard::Impl {
    int listen_fd{-1};
    std::filesystem::path sock_path;
    std::atomic<bool> stop_requested{false};
    std::jthread accept_thread;

    ~Impl() noexcept { Shutdown(); }

    void Shutdown() noexcept {
        stop_requested.store(true, std::memory_order_release);
        if (listen_fd >= 0) {
            ::shutdown(listen_fd, SHUT_RDWR);
            ::close(listen_fd);
            listen_fd = -1;
        }
        if (accept_thread.joinable()) {
            accept_thread.request_stop();
            accept_thread.join();
        }
        if (!sock_path.empty()) {
            std::error_code ec;
            std::filesystem::remove(sock_path, ec);
            sock_path.clear();
        }
    }

    void AcceptLoop() {
        while (!stop_requested.load(std::memory_order_acquire) && listen_fd >= 0) {
            pollfd pfd{};
            pfd.fd = listen_fd;
            pfd.events = POLLIN;
            const int pr = ::poll(&pfd, 1, 100);
            if (pr <= 0) {
                continue;
            }
            const int client = ::accept(listen_fd, nullptr, nullptr);
            if (client < 0) {
                continue;
            }
            std::string payload;
            char buf[1024]{};
            for (;;) {
                const ssize_t n = ::recv(client, buf, sizeof(buf), 0);
                if (n <= 0) {
                    break;
                }
                payload.append(buf, static_cast<std::size_t>(n));
                if (payload.size() >= 65536U) {
                    break;
                }
            }
            ::close(client);

            auto args = DecodeIpcArgs(payload);
            std::function<void(std::vector<std::string>)> handler;
            {
                std::scoped_lock lock(g_ipc_mu);
                handler = g_ipc_handler;
            }
            if (handler) {
                handler(std::move(args));
            }
        }
    }
};

SingleInstanceGuard::SingleInstanceGuard() : impl_(std::make_unique<Impl>()) {}
SingleInstanceGuard::~SingleInstanceGuard() noexcept = default;

bool SingleInstanceGuard::AcquireOrForward(std::span<const std::string> args) noexcept {
    const std::filesystem::path sock_path = SingleInstanceSocketPath();
    const std::string sock_str = sock_path.string();
    if (sock_str.size() >= sizeof(sockaddr_un::sun_path)) {
        return true;
    }

    std::error_code ec;
    std::filesystem::create_directories(sock_path.parent_path(), ec);

    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::memcpy(addr.sun_path, sock_str.data(), sock_str.size() + 1U);

    const int probe = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (probe >= 0) {
        if (::connect(probe, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) == 0) {
            const std::string payload = EncodeIpcArgs(args);
            std::size_t off = 0;
            while (off < payload.size()) {
                const ssize_t n = ::send(probe, payload.data() + off, payload.size() - off,
                                         MSG_NOSIGNAL);
                if (n <= 0) {
                    break;
                }
                off += static_cast<std::size_t>(n);
            }
            ::close(probe);
            return false;
        }
        ::close(probe);
    }

    std::filesystem::remove(sock_path, ec);

    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        return true;
    }
    if (::bind(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0 ||
        ::listen(fd, 8) != 0) {
        ::close(fd);
        return true;
    }

    impl_->listen_fd = fd;
    impl_->sock_path = sock_path;
    impl_->stop_requested.store(false, std::memory_order_release);
    impl_->accept_thread = std::jthread([this](std::stop_token) { impl_->AcceptLoop(); });
    return true;
}

void SetPlatformIpcHandler(std::function<void(std::vector<std::string>)> handler) {
    std::scoped_lock lock(g_ipc_mu);
    g_ipc_handler = std::move(handler);
}

bool SystemPrefersDarkTheme() noexcept { return LinuxDbusService::QueryPrefersDarkTheme(); }

std::string_view StartAtLoginLabel() noexcept { return "Start minimized at login"; }

bool IsStartAtLoginEnabled() noexcept {
    const auto path = AutostartDesktopPath();
    if (path.empty()) {
        return false;
    }
    std::error_code ec;
    return std::filesystem::exists(path, ec);
}

bool SetStartAtLoginEnabled(bool enabled) noexcept {
    const auto path = AutostartDesktopPath();
    if (path.empty()) {
        return false;
    }
    std::error_code ec;
    if (!enabled) {
        std::filesystem::remove(path, ec);
        return !ec;
    }
    const std::string exe = CurrentExePath();
    if (exe.empty()) {
        return false;
    }
    std::filesystem::create_directories(path.parent_path(), ec);
    const std::string desktop = std::format(
        "[Desktop Entry]\n"
        "Type=Application\n"
        "Name=Pigeon\n"
        "Comment=Offline LAN file sharing\n"
        "Exec=\"{}\" --minimized\n"
        "Icon=network-transmit-receive\n"
        "Terminal=false\n"
        "Categories=Network;FileTransfer;\n"
        "X-GNOME-Autostart-enabled=true\n",
        exe);
    return AtomicWriteFile(
               path, std::span<const std::byte>(reinterpret_cast<const std::byte*>(desktop.data()),
                                                desktop.size()))
        .has_value();
}

bool SupportsContextMenuToggle() noexcept { return false; }
bool IsContextMenuEnabled() noexcept { return false; }
bool SetContextMenuEnabled(bool) noexcept { return true; }

} // namespace pigeon

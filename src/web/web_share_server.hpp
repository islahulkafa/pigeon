#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "core/result.hpp"
#include "platform/poller.hpp"
#include "platform/socket.hpp"
#include "platform/thread_pool.hpp"
#include "transfer/file_sink.hpp"
#include "transfer/file_source.hpp"
#include "transfer/rate_limiter.hpp"

namespace pigeon {

enum class WebShareMode : std::uint8_t { Send = 0, Receive = 1 };

struct WebShareItem {
    std::string relative_path;
    std::uint64_t size{0};
    std::unique_ptr<FileSource> source;
};

using WebUploadSinkFactory =
    std::function<Result<std::unique_ptr<FileSink>>(const std::string& filename)>;

inline constexpr std::uint64_t kOnlineMaxUploadBytes = 2ULL * 1024ULL * 1024ULL * 1024ULL;

struct WebShareConfig {
    WebShareMode mode{WebShareMode::Send};
    std::string device_name;
    std::filesystem::path download_dir;
    bool require_pin{false};
    bool loopback_only{false};
    std::uint64_t max_upload_bytes{0};
    std::chrono::seconds idle_timeout{std::chrono::minutes(30)};
    std::vector<WebShareItem> items;
    WebUploadSinkFactory custom_sink_factory;
    std::function<void()> on_status_changed;
    std::shared_ptr<BandwidthLimiter> send_limiter;
    std::shared_ptr<BandwidthLimiter> receive_limiter;
};

struct WebShareStatus {
    bool running{false};
    WebShareMode mode{WebShareMode::Send};
    std::uint16_t port{0};
    std::string token;
    std::string pin;
    bool require_pin{false};
    std::size_t file_count{0};
    std::uint64_t total_bytes{0};
    std::uint64_t files_served{0};
    std::uint64_t files_received{0};
    std::uint64_t bytes_transferred{0};
};

class WebShareServer {
public:
    WebShareServer() = default;
    ~WebShareServer() noexcept;

    WebShareServer(const WebShareServer&) = delete;
    WebShareServer& operator=(const WebShareServer&) = delete;

    [[nodiscard]] Result<void> Start(WebShareConfig config);
    void Stop() noexcept;

    [[nodiscard]] WebShareStatus Status() const;
    [[nodiscard]] std::string BuildUrl(std::string_view host_ip) const;
    [[nodiscard]] std::string BuildPublicUrl(std::string_view public_origin) const;

private:
    void AcceptLoop(std::stop_token stop_token);
    void HandleClient(NativeSocket sock);
    [[nodiscard]] bool IsAuthorized(std::string_view cookie_hdr) const noexcept;
    void TouchActivity() noexcept;
    void NotifyChanged() noexcept;

    mutable std::mutex mu_;
    WebShareConfig config_{};
    std::string token_;
    std::string pin_;
    std::string cookie_secret_;
    std::uint16_t port_{0};
    NativeSocket listener_;
    Poller poller_;
    std::unique_ptr<ThreadPool> workers_;
    std::jthread accept_thread_;

    std::atomic<bool> running_{false};
    std::atomic<bool> stop_flag_{true};
    std::atomic<std::int64_t> last_activity_ms_{0};
    std::atomic<std::uint32_t> failed_pin_attempts_{0};
    std::atomic<std::uint64_t> files_served_{0};
    std::atomic<std::uint64_t> files_received_{0};
    std::atomic<std::uint64_t> bytes_transferred_{0};
};

} // namespace pigeon

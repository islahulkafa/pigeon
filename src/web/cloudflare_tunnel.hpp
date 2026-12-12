#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

namespace pigeon {

enum class TunnelState : std::uint8_t {
    Stopped = 0,
    MissingBinary = 1,
    Downloading = 2,
    Starting = 3,
    Ready = 4,
    Error = 5,
};

struct TunnelStatus {
    TunnelState state{TunnelState::Stopped};
    std::string public_origin;
    std::string error_message;
    std::uint64_t download_bytes{0};
    std::uint64_t download_total_bytes{0};
};

[[nodiscard]] std::optional<std::string> ExtractTryCloudflareUrl(std::string_view line);

class CloudflareTunnel {
public:
    CloudflareTunnel() = default;
    ~CloudflareTunnel() noexcept;

    CloudflareTunnel(const CloudflareTunnel&) = delete;
    CloudflareTunnel& operator=(const CloudflareTunnel&) = delete;

    [[nodiscard]] static std::filesystem::path
    ManagedBinaryPath(const std::filesystem::path& data_dir);

    [[nodiscard]] static std::optional<std::filesystem::path>
    FindBinary(const std::filesystem::path& data_dir);

    void Start(std::uint16_t local_port, const std::filesystem::path& data_dir,
               std::function<void()> on_changed);

    void DownloadBinaryAndStart(std::uint16_t local_port, const std::filesystem::path& data_dir,
                                std::function<void()> on_changed);

    void Stop() noexcept;

    [[nodiscard]] TunnelStatus Status() const;

private:
    void RunTunnelProcess(std::uint16_t local_port, const std::filesystem::path& bin_path);
    void SetStatus(TunnelState state, std::string public_origin = {},
                   std::string error_message = {}, std::uint64_t dl_bytes = 0,
                   std::uint64_t dl_total = 0);
    void NotifyChanged() noexcept;

    mutable std::mutex mu_;
    TunnelStatus status_{};
    std::function<void()> on_changed_;
    std::atomic<bool> stop_requested_{false};
    std::jthread worker_;

#ifdef _WIN32
    mutable std::mutex handle_mu_;
    void* job_handle_{nullptr};
    void* read_pipe_{nullptr};
#else
    mutable std::mutex handle_mu_;
    std::int64_t child_pid_{-1};
#endif
};

} // namespace pigeon

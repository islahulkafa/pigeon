#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

namespace pigeon {

struct TransferProgress {
    std::size_t current_file_index{0};
    std::size_t total_files{0};
    std::string current_file_name;
    std::uint64_t bytes_transferred{0};
    std::uint64_t total_bytes{0};
    double bytes_per_second{0.0};
    std::int64_t eta_seconds{-1};
};

class SpeedEstimator {
public:
    SpeedEstimator() noexcept : last_sample_(std::chrono::steady_clock::now()) {}

    void AddBytes(std::uint64_t delta) noexcept {
        window_bytes_ += delta;
        const auto now = std::chrono::steady_clock::now();
        const double dt = std::chrono::duration<double>(now - last_sample_).count();
        if (dt >= 0.25) {
            const double inst = static_cast<double>(window_bytes_) / dt;
            ema_bps_ = (ema_bps_ <= 0.0) ? inst : (0.25 * inst + 0.75 * ema_bps_);
            window_bytes_ = 0;
            last_sample_ = now;
        }
    }

    [[nodiscard]] double BytesPerSecond() const noexcept {
        if (ema_bps_ > 0.0) {
            return ema_bps_;
        }
        if (window_bytes_ == 0U) {
            return 0.0;
        }
        const double dt =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - last_sample_).count();
        return dt >= 0.001 ? static_cast<double>(window_bytes_) / dt : 0.0;
    }

    [[nodiscard]] std::int64_t EtaSeconds(std::uint64_t remaining_bytes) const noexcept {
        if (remaining_bytes == 0U) {
            return 0;
        }
        const double bps = BytesPerSecond();
        if (bps < 1.0) {
            return -1;
        }
        return static_cast<std::int64_t>(static_cast<double>(remaining_bytes) / bps);
    }

private:
    std::chrono::steady_clock::time_point last_sample_;
    std::uint64_t window_bytes_{0};
    double ema_bps_{0.0};
};

using ProgressCallback = std::function<void(const TransferProgress&)>;

} // namespace pigeon

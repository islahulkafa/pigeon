#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <thread>

namespace pigeon {

class BandwidthLimiter {
public:
    explicit BandwidthLimiter(std::uint64_t bytes_per_second = 0) noexcept
        : bytes_per_second_(bytes_per_second) {}

    void SetLimitBytesPerSecond(std::uint64_t bps) noexcept {
        std::scoped_lock lock(mu_);
        bytes_per_second_.store(bps, std::memory_order_release);
        tokens_ = 0.0;
        last_refill_ = std::chrono::steady_clock::now();
    }

    [[nodiscard]] std::uint64_t LimitBytesPerSecond() const noexcept {
        return bytes_per_second_.load(std::memory_order_acquire);
    }

    void Throttle(std::size_t bytes, const std::atomic<bool>& cancel_flag,
                  const std::atomic<bool>* pause_flag = nullptr) noexcept {
        if (bytes == 0U) {
            return;
        }
        std::size_t remaining = bytes;
        while (remaining > 0U) {
            if (cancel_flag.load(std::memory_order_acquire) ||
                (pause_flag != nullptr && pause_flag->load(std::memory_order_acquire))) {
                return;
            }
            const std::uint64_t bps = bytes_per_second_.load(std::memory_order_acquire);
            if (bps == 0U) {
                return;
            }

            std::chrono::milliseconds wait_ms{0};
            {
                std::scoped_lock lock(mu_);
                const auto now = std::chrono::steady_clock::now();
                if (last_refill_.time_since_epoch().count() == 0) {
                    last_refill_ = now;
                }
                const double elapsed =
                    std::chrono::duration<double>(now - last_refill_).count();
                last_refill_ = now;

                const double rate = static_cast<double>(bps);
                const double max_burst =
                    std::max(65536.0, std::min(rate * 0.25, 262144.0));
                tokens_ = std::min(max_burst, tokens_ + elapsed * rate);

                const std::size_t chunk =
                    std::min(remaining, static_cast<std::size_t>(max_burst));
                if (tokens_ >= 1.0) {
                    const double take =
                        std::min(static_cast<double>(chunk), tokens_);
                    tokens_ -= take;
                    const std::size_t consumed =
                        std::max<std::size_t>(1U, static_cast<std::size_t>(take));
                    remaining -= std::min(remaining, consumed);
                    continue;
                }

                const double deficit =
                    std::min(static_cast<double>(chunk), max_burst) - tokens_;
                const double secs = std::max(0.001, deficit / rate);
                const auto raw_ms = static_cast<std::int64_t>(secs * 1000.0);
                wait_ms = std::chrono::milliseconds(
                    std::clamp<std::int64_t>(raw_ms, 1, 25));
            }
            std::this_thread::sleep_for(wait_ms);
        }
    }

private:
    std::atomic<std::uint64_t> bytes_per_second_{0};
    std::mutex mu_;
    double tokens_{0.0};
    std::chrono::steady_clock::time_point last_refill_{};
};

} // namespace pigeon

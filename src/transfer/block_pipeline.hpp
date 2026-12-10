#pragma once

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <utility>
#include <vector>

namespace pigeon {

template <typename T> class BoundedQueue {
public:
    explicit BoundedQueue(std::size_t max_size) noexcept : max_size_(max_size) {}

    [[nodiscard]] bool Push(T item) {
        std::unique_lock lock(mu_);
        cv_not_full_.wait(lock, [&] { return aborted_ || closed_ || queue_.size() < max_size_; });
        if (aborted_ || closed_) {
            return false;
        }
        queue_.push_back(std::move(item));
        cv_not_empty_.notify_one();
        return true;
    }

    [[nodiscard]] bool Pop(T& out) {
        std::unique_lock lock(mu_);
        cv_not_empty_.wait(lock, [&] { return aborted_ || closed_ || !queue_.empty(); });
        if (aborted_ || queue_.empty()) {
            return false;
        }
        out = std::move(queue_.front());
        queue_.pop_front();
        cv_not_full_.notify_one();
        return true;
    }

    void Close() noexcept {
        {
            std::scoped_lock lock(mu_);
            closed_ = true;
        }
        cv_not_empty_.notify_all();
        cv_not_full_.notify_all();
    }

    void Abort() noexcept {
        {
            std::scoped_lock lock(mu_);
            aborted_ = true;
            queue_.clear();
        }
        cv_not_empty_.notify_all();
        cv_not_full_.notify_all();
    }

private:
    std::size_t max_size_;
    std::mutex mu_;
    std::condition_variable cv_not_empty_;
    std::condition_variable cv_not_full_;
    std::deque<T> queue_;
    bool closed_{false};
    bool aborted_{false};
};

} // namespace pigeon

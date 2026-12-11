#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <vector>

#include "core/result.hpp"
#include "platform/socket.hpp"

namespace pigeon {

enum class PollEvents : std::uint8_t {
    None = 0,
    Read = 1U << 0U,
    Write = 1U << 1U,
    Error = 1U << 2U,
    HangUp = 1U << 3U
};

[[nodiscard]] constexpr PollEvents operator|(PollEvents a, PollEvents b) noexcept {
    return static_cast<PollEvents>(static_cast<std::uint8_t>(a) | static_cast<std::uint8_t>(b));
}

[[nodiscard]] constexpr PollEvents operator&(PollEvents a, PollEvents b) noexcept {
    return static_cast<PollEvents>(static_cast<std::uint8_t>(a) & static_cast<std::uint8_t>(b));
}

[[nodiscard]] constexpr bool HasEvent(PollEvents mask, PollEvents flag) noexcept {
    return (mask & flag) != PollEvents::None;
}

struct ReadyEvent {
    NativeSocketHandle handle{kInvalidSocket};
    PollEvents events{PollEvents::None};
};

class Poller {
public:
    Poller() noexcept;
    ~Poller() noexcept;

    Poller(const Poller&) = delete;
    Poller& operator=(const Poller&) = delete;
    Poller(Poller&& other) noexcept;
    Poller& operator=(Poller&& other) noexcept;

    [[nodiscard]] static Result<Poller> Create();

    [[nodiscard]] Result<void> Add(NativeSocketHandle handle, PollEvents interest);
    [[nodiscard]] Result<void> Update(NativeSocketHandle handle, PollEvents interest);

    [[nodiscard]] Result<std::vector<ReadyEvent>> Poll(std::chrono::milliseconds timeout);
    void WakeUp() noexcept;

private:
#ifdef _WIN32
    struct Entry {
        NativeSocketHandle handle{kInvalidSocket};
        PollEvents interest{PollEvents::None};
    };
    struct WinScratch;
    NativeSocket wakeup_rx_;
    NativeSocket wakeup_tx_;
    Endpoint wakeup_ep_;
    std::vector<Entry> entries_;
    std::unique_ptr<WinScratch> scratch_;
#else
    int epoll_fd_{-1};
    int event_fd_{-1};
#endif
    std::unique_ptr<std::atomic<bool>> wake_pending_{std::make_unique<std::atomic<bool>>(false)};
};

} // namespace pigeon

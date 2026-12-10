#include "platform/poller.hpp"

#include <cerrno>
#include <format>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <unistd.h>
#include <utility>

namespace pigeon {

namespace {

[[nodiscard]] std::uint32_t ToEpollEvents(PollEvents interest) noexcept {
    std::uint32_t ev = 0;
    if (HasEvent(interest, PollEvents::Read)) {
        ev |= EPOLLIN;
    }
    if (HasEvent(interest, PollEvents::Write)) {
        ev |= EPOLLOUT;
    }
    return ev;
}

} // namespace

Poller::~Poller() noexcept {
    if (event_fd_ >= 0) {
        ::close(event_fd_);
    }
    if (epoll_fd_ >= 0) {
        ::close(epoll_fd_);
    }
}

Poller::Poller(Poller&& other) noexcept
    : epoll_fd_(std::exchange(other.epoll_fd_, -1)), event_fd_(std::exchange(other.event_fd_, -1)),
      wakeup_rx_(std::move(other.wakeup_rx_)), wakeup_tx_(std::move(other.wakeup_tx_)),
      wakeup_ep_(other.wakeup_ep_), entries_(std::move(other.entries_)),
      wake_pending_(std::move(other.wake_pending_)) {}

Poller& Poller::operator=(Poller&& other) noexcept {
    if (this != &other) {
        if (event_fd_ >= 0) {
            ::close(event_fd_);
        }
        if (epoll_fd_ >= 0) {
            ::close(epoll_fd_);
        }
        epoll_fd_ = std::exchange(other.epoll_fd_, -1);
        event_fd_ = std::exchange(other.event_fd_, -1);
        wakeup_rx_ = std::move(other.wakeup_rx_);
        wakeup_tx_ = std::move(other.wakeup_tx_);
        wakeup_ep_ = other.wakeup_ep_;
        entries_ = std::move(other.entries_);
        wake_pending_ = std::move(other.wake_pending_);
    }
    return *this;
}

Result<Poller> Poller::Create() {
    const int epfd = ::epoll_create1(EPOLL_CLOEXEC);
    if (epfd < 0) {
        return MakeError(ErrorCode::NetworkError,
                         std::format("epoll_create1 failed (errno {})", errno));
    }
    const int evfd = ::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    if (evfd < 0) {
        ::close(epfd);
        return MakeError(ErrorCode::NetworkError, std::format("eventfd failed (errno {})", errno));
    }

    epoll_event ev{};
    ev.events = EPOLLIN;
    ev.data.fd = evfd;
    if (::epoll_ctl(epfd, EPOLL_CTL_ADD, evfd, &ev) < 0) {
        ::close(evfd);
        ::close(epfd);
        return MakeError(ErrorCode::NetworkError,
                         std::format("epoll_ctl(ADD eventfd) failed (errno {})", errno));
    }

    Poller poller;
    poller.epoll_fd_ = epfd;
    poller.event_fd_ = evfd;
    return poller;
}

Result<void> Poller::Add(NativeSocketHandle handle, PollEvents interest) {
    if (handle == kInvalidSocket) {
        return MakeError(ErrorCode::InvalidArgument, "Cannot add invalid socket to Poller");
    }
    epoll_event ev{};
    ev.events = ToEpollEvents(interest);
    ev.data.fd = static_cast<int>(handle);
    if (::epoll_ctl(epoll_fd_, EPOLL_CTL_ADD, ev.data.fd, &ev) < 0) {
        if (errno == EEXIST) {
            return Update(handle, interest);
        }
        return MakeError(ErrorCode::NetworkError,
                         std::format("epoll_ctl(ADD) failed (errno {})", errno));
    }
    return {};
}

Result<void> Poller::Update(NativeSocketHandle handle, PollEvents interest) {
    epoll_event ev{};
    ev.events = ToEpollEvents(interest);
    ev.data.fd = static_cast<int>(handle);
    if (::epoll_ctl(epoll_fd_, EPOLL_CTL_MOD, ev.data.fd, &ev) < 0) {
        return MakeError(ErrorCode::NotFound,
                         std::format("epoll_ctl(MOD) failed (errno {})", errno));
    }
    return {};
}

Result<void> Poller::Remove(NativeSocketHandle handle) {
    if (handle != kInvalidSocket && epoll_fd_ >= 0) {
        (void)::epoll_ctl(epoll_fd_, EPOLL_CTL_DEL, static_cast<int>(handle), nullptr);
    }
    return {};
}

Result<std::vector<ReadyEvent>> Poller::Poll(std::chrono::milliseconds timeout) {
    std::array<epoll_event, 64> events{};
    const int n = ::epoll_wait(epoll_fd_, events.data(), static_cast<int>(events.size()),
                               static_cast<int>(timeout.count()));
    if (n < 0) {
        if (errno == EINTR) {
            return std::vector<ReadyEvent>{};
        }
        return MakeError(ErrorCode::NetworkError,
                         std::format("epoll_wait failed (errno {})", errno));
    }

    std::vector<ReadyEvent> ready;
    ready.reserve(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) {
        if (events[static_cast<std::size_t>(i)].data.fd == event_fd_) {
            std::uint64_t val = 0;
            while (::read(event_fd_, &val, sizeof(val)) > 0) {
            }
            wake_pending_->store(false, std::memory_order_release);
            continue;
        }
        const std::uint32_t rev = events[static_cast<std::size_t>(i)].events;
        PollEvents mask = PollEvents::None;
        if ((rev & EPOLLIN) != 0) {
            mask = mask | PollEvents::Read;
        }
        if ((rev & EPOLLOUT) != 0) {
            mask = mask | PollEvents::Write;
        }
        if ((rev & EPOLLERR) != 0) {
            mask = mask | PollEvents::Error;
        }
        if ((rev & (EPOLLHUP | EPOLLRDHUP)) != 0) {
            mask = mask | PollEvents::HangUp;
        }
        if (mask != PollEvents::None) {
            ready.push_back(ReadyEvent{
                static_cast<NativeSocketHandle>(events[static_cast<std::size_t>(i)].data.fd),
                mask});
        }
    }
    return ready;
}

void Poller::WakeUp() noexcept {
    if (event_fd_ < 0 || !wake_pending_ || wake_pending_->exchange(true, std::memory_order_acq_rel)) {
        return;
    }
    const std::uint64_t one = 1;
    (void)::write(event_fd_, &one, sizeof(one));
}

} // namespace pigeon

#include "platform/socket.hpp"

#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <format>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include <utility>

namespace pigeon {

namespace {

[[nodiscard]] socklen_t FillSockAddr(const Endpoint& ep, sockaddr_storage& ss) noexcept {
    std::memset(&ss, 0, sizeof(ss));
    if (ep.ip.IsV4()) {
        auto* sa = reinterpret_cast<sockaddr_in*>(&ss);
        sa->sin_family = AF_INET;
        sa->sin_port = htons(ep.port);
        std::memcpy(&sa->sin_addr, ep.ip.AsV4().data(), 4);
        return sizeof(sockaddr_in);
    }
    auto* sa6 = reinterpret_cast<sockaddr_in6*>(&ss);
    sa6->sin6_family = AF_INET6;
    sa6->sin6_port = htons(ep.port);
    std::memcpy(&sa6->sin6_addr, ep.ip.AsV6().data(), 16);
    return sizeof(sockaddr_in6);
}

[[nodiscard]] std::optional<Endpoint> FromSockAddr(const sockaddr_storage& ss) noexcept {
    if (ss.ss_family == AF_INET) {
        const auto* sa = reinterpret_cast<const sockaddr_in*>(&ss);
        IpAddress::V4Bytes bytes{};
        std::memcpy(bytes.data(), &sa->sin_addr, 4);
        return Endpoint{IpAddress(bytes), ntohs(sa->sin_port)};
    }
    if (ss.ss_family == AF_INET6) {
        const auto* sa6 = reinterpret_cast<const sockaddr_in6*>(&ss);
        IpAddress::V6Bytes bytes{};
        std::memcpy(bytes.data(), &sa6->sin6_addr, 16);
        return Endpoint{IpAddress(bytes), ntohs(sa6->sin6_port)};
    }
    return std::nullopt;
}

[[nodiscard]] int ToFd(NativeSocketHandle h) noexcept { return static_cast<int>(h); }

} // namespace

NativeSocket::~NativeSocket() noexcept { Close(); }

NativeSocket::NativeSocket(NativeSocket&& other) noexcept
    : handle_(std::exchange(other.handle_, kInvalidSocket)) {}

NativeSocket& NativeSocket::operator=(NativeSocket&& other) noexcept {
    if (this != &other) {
        Close();
        handle_ = std::exchange(other.handle_, kInvalidSocket);
    }
    return *this;
}

void NativeSocket::Close() noexcept {
    if (handle_ != kInvalidSocket) {
        ::close(ToFd(handle_));
        handle_ = kInvalidSocket;
    }
}

Result<NativeSocket> NativeSocket::CreateTcp(bool ipv6) {
    const int fd = ::socket(ipv6 ? AF_INET6 : AF_INET, SOCK_STREAM | SOCK_CLOEXEC, IPPROTO_TCP);
    if (fd < 0) {
        return MakeError(ErrorCode::NetworkError,
                         std::format("socket(TCP) failed (errno {})", errno));
    }
    if (ipv6) {
        int v6_only = 1;
        ::setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY, &v6_only, sizeof(v6_only));
    }
    return NativeSocket(static_cast<NativeSocketHandle>(fd));
}

Result<NativeSocket> NativeSocket::CreateUdp(bool ipv6) {
    const int fd = ::socket(ipv6 ? AF_INET6 : AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, IPPROTO_UDP);
    if (fd < 0) {
        return MakeError(ErrorCode::NetworkError,
                         std::format("socket(UDP) failed (errno {})", errno));
    }
    if (ipv6) {
        int v6_only = 1;
        ::setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY, &v6_only, sizeof(v6_only));
    }
    return NativeSocket(static_cast<NativeSocketHandle>(fd));
}

Result<void> NativeSocket::SetNonBlocking(bool enabled) {
    const int flags = ::fcntl(ToFd(handle_), F_GETFL, 0);
    if (flags < 0) {
        return MakeError(ErrorCode::NetworkError,
                         std::format("fcntl(F_GETFL) failed (errno {})", errno));
    }
    const int updated = enabled ? (flags | O_NONBLOCK) : (flags & ~O_NONBLOCK);
    if (::fcntl(ToFd(handle_), F_SETFL, updated) < 0) {
        return MakeError(ErrorCode::NetworkError,
                         std::format("fcntl(F_SETFL) failed (errno {})", errno));
    }
    return {};
}

Result<void> NativeSocket::SetReuseAddr(bool enabled) {
    int val = enabled ? 1 : 0;
    if (::setsockopt(ToFd(handle_), SOL_SOCKET, SO_REUSEADDR, &val, sizeof(val)) < 0) {
        return MakeError(ErrorCode::NetworkError,
                         std::format("SO_REUSEADDR failed (errno {})", errno));
    }
    return {};
}

Result<void> NativeSocket::SetBroadcast(bool enabled) {
    int val = enabled ? 1 : 0;
    if (::setsockopt(ToFd(handle_), SOL_SOCKET, SO_BROADCAST, &val, sizeof(val)) < 0) {
        return MakeError(ErrorCode::NetworkError,
                         std::format("SO_BROADCAST failed (errno {})", errno));
    }
    return {};
}

Result<void> NativeSocket::SetIpv6Only(bool enabled) {
    int val = enabled ? 1 : 0;
    if (::setsockopt(ToFd(handle_), IPPROTO_IPV6, IPV6_V6ONLY, &val, sizeof(val)) < 0) {
        return MakeError(ErrorCode::NetworkError,
                         std::format("IPV6_V6ONLY failed (errno {})", errno));
    }
    return {};
}

Result<void> NativeSocket::SetNoDelay(bool enabled) {
    int val = enabled ? 1 : 0;
    if (::setsockopt(ToFd(handle_), IPPROTO_TCP, TCP_NODELAY, &val, sizeof(val)) < 0) {
        return MakeError(ErrorCode::NetworkError,
                         std::format("TCP_NODELAY failed (errno {})", errno));
    }
    return {};
}

Result<void> NativeSocket::SetRecvTimeout(std::chrono::milliseconds timeout) {
    timeval tv{};
    if (timeout.count() > 0) {
        tv.tv_sec = static_cast<time_t>(timeout.count() / 1000);
        tv.tv_usec = static_cast<suseconds_t>((timeout.count() % 1000) * 1000);
    }
    if (::setsockopt(ToFd(handle_), SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) < 0) {
        return MakeError(ErrorCode::NetworkError,
                         std::format("SO_RCVTIMEO failed (errno {})", errno));
    }
    return {};
}

Result<void> NativeSocket::SetSendTimeout(std::chrono::milliseconds timeout) {
    timeval tv{};
    if (timeout.count() > 0) {
        tv.tv_sec = static_cast<time_t>(timeout.count() / 1000);
        tv.tv_usec = static_cast<suseconds_t>((timeout.count() % 1000) * 1000);
    }
    if (::setsockopt(ToFd(handle_), SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv)) < 0) {
        return MakeError(ErrorCode::NetworkError,
                         std::format("SO_SNDTIMEO failed (errno {})", errno));
    }
    return {};
}

Result<void> NativeSocket::SetBufferSizes(int send_bytes, int recv_bytes) {
    if (send_bytes > 0 &&
        ::setsockopt(ToFd(handle_), SOL_SOCKET, SO_SNDBUF, &send_bytes, sizeof(send_bytes)) < 0) {
        return MakeError(ErrorCode::NetworkError,
                         std::format("SO_SNDBUF failed (errno {})", errno));
    }
    if (recv_bytes > 0 &&
        ::setsockopt(ToFd(handle_), SOL_SOCKET, SO_RCVBUF, &recv_bytes, sizeof(recv_bytes)) < 0) {
        return MakeError(ErrorCode::NetworkError,
                         std::format("SO_RCVBUF failed (errno {})", errno));
    }
    return {};
}

Result<void> NativeSocket::SetKeepAlive(bool enabled) {
    int val = enabled ? 1 : 0;
    if (::setsockopt(ToFd(handle_), SOL_SOCKET, SO_KEEPALIVE, &val, sizeof(val)) < 0) {
        return MakeError(ErrorCode::NetworkError,
                         std::format("SO_KEEPALIVE failed (errno {})", errno));
    }
    if (enabled) {
#ifdef TCP_KEEPIDLE
        int idle = 15;
        (void)::setsockopt(ToFd(handle_), IPPROTO_TCP, TCP_KEEPIDLE, &idle, sizeof(idle));
#endif
#ifdef TCP_KEEPINTVL
        int intvl = 5;
        (void)::setsockopt(ToFd(handle_), IPPROTO_TCP, TCP_KEEPINTVL, &intvl, sizeof(intvl));
#endif
#ifdef TCP_KEEPCNT
        int cnt = 3;
        (void)::setsockopt(ToFd(handle_), IPPROTO_TCP, TCP_KEEPCNT, &cnt, sizeof(cnt));
#endif
    }
    return {};
}

Result<void> NativeSocket::JoinMulticastV4(const IpAddress& group, const IpAddress& iface) {
    if (!group.IsV4() || !iface.IsV4()) {
        return MakeError(ErrorCode::InvalidArgument, "Multicast group and interface must be IPv4");
    }
    ip_mreq mreq{};
    std::memcpy(&mreq.imr_multiaddr, group.AsV4().data(), 4);
    std::memcpy(&mreq.imr_interface, iface.AsV4().data(), 4);
    if (::setsockopt(ToFd(handle_), IPPROTO_IP, IP_ADD_MEMBERSHIP, &mreq, sizeof(mreq)) < 0) {
        return MakeError(ErrorCode::NetworkError,
                         std::format("IP_ADD_MEMBERSHIP failed (errno {})", errno));
    }
    return {};
}

Result<void> NativeSocket::SetMulticastInterfaceV4(const IpAddress& iface) {
    if (!iface.IsV4()) {
        return MakeError(ErrorCode::InvalidArgument, "Multicast interface must be IPv4");
    }
    in_addr addr{};
    std::memcpy(&addr, iface.AsV4().data(), 4);
    if (::setsockopt(ToFd(handle_), IPPROTO_IP, IP_MULTICAST_IF, &addr, sizeof(addr)) < 0) {
        return MakeError(ErrorCode::NetworkError,
                         std::format("IP_MULTICAST_IF failed (errno {})", errno));
    }
    return {};
}

Result<void> NativeSocket::SetMulticastLoopV4(bool enabled) {
    unsigned char val = enabled ? 1U : 0U;
    if (::setsockopt(ToFd(handle_), IPPROTO_IP, IP_MULTICAST_LOOP, &val, sizeof(val)) < 0) {
        return MakeError(ErrorCode::NetworkError,
                         std::format("IP_MULTICAST_LOOP failed (errno {})", errno));
    }
    return {};
}

Result<void> NativeSocket::JoinMulticastV6(const IpAddress& group) {
    if (!group.IsV6()) {
        return MakeError(ErrorCode::InvalidArgument, "Multicast group must be IPv6");
    }
    ipv6_mreq mreq{};
    std::memcpy(&mreq.ipv6mr_multiaddr, group.AsV6().data(), 16);
    mreq.ipv6mr_interface = 0;
    if (::setsockopt(ToFd(handle_), IPPROTO_IPV6, IPV6_ADD_MEMBERSHIP, &mreq, sizeof(mreq)) < 0) {
        return MakeError(ErrorCode::NetworkError,
                         std::format("IPV6_ADD_MEMBERSHIP failed (errno {})", errno));
    }
    return {};
}

Result<void> NativeSocket::Bind(const Endpoint& endpoint) {
    sockaddr_storage ss{};
    const socklen_t len = FillSockAddr(endpoint, ss);
    if (::bind(ToFd(handle_), reinterpret_cast<const sockaddr*>(&ss), len) < 0) {
        return MakeError(ErrorCode::NetworkError,
                         std::format("bind({}) failed (errno {})", endpoint.ToString(), errno));
    }
    return {};
}

Result<void> NativeSocket::Listen(int backlog) {
    if (::listen(ToFd(handle_), backlog) < 0) {
        return MakeError(ErrorCode::NetworkError, std::format("listen failed (errno {})", errno));
    }
    return {};
}

Result<std::optional<std::pair<NativeSocket, Endpoint>>> NativeSocket::Accept() {
    sockaddr_storage ss{};
    socklen_t len = sizeof(ss);
    const int client = ::accept(ToFd(handle_), reinterpret_cast<sockaddr*>(&ss), &len);
    if (client < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
            return std::optional<std::pair<NativeSocket, Endpoint>>{std::nullopt};
        }
        return MakeError(ErrorCode::NetworkError, std::format("accept failed (errno {})", errno));
    }
    const auto ep = FromSockAddr(ss);
    if (!ep) {
        ::close(client);
        return MakeError(ErrorCode::NetworkError, "Accepted unknown address family");
    }
    return std::optional<std::pair<NativeSocket, Endpoint>>{
        std::pair<NativeSocket, Endpoint>{NativeSocket(static_cast<NativeSocketHandle>(client)),
                                          *ep}};
}

Result<bool> NativeSocket::Connect(const Endpoint& endpoint) {
    sockaddr_storage ss{};
    const socklen_t len = FillSockAddr(endpoint, ss);
    if (::connect(ToFd(handle_), reinterpret_cast<const sockaddr*>(&ss), len) == 0) {
        return true;
    }
    if (errno == EINPROGRESS || errno == EALREADY || errno == EWOULDBLOCK) {
        return false;
    }
    return MakeError(ErrorCode::NetworkError,
                     std::format("connect({}) failed (errno {})", endpoint.ToString(), errno));
}

Result<IoTransfer> NativeSocket::Send(std::span<const std::byte> data) {
    if (data.empty()) {
        return IoTransfer{};
    }
    const ssize_t sent = ::send(ToFd(handle_), data.data(), data.size(), MSG_NOSIGNAL);
    if (sent < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            return IoTransfer{.bytes = 0, .would_block = true, .closed = false};
        }
        if (errno == ETIMEDOUT) {
            return MakeError(ErrorCode::Timeout, "send timed out");
        }
        return MakeError(ErrorCode::NetworkError, std::format("send failed (errno {})", errno));
    }
    return IoTransfer{
        .bytes = static_cast<std::size_t>(sent), .would_block = false, .closed = false};
}

Result<IoTransfer> NativeSocket::Recv(std::span<std::byte> buffer) {
    if (buffer.empty()) {
        return IoTransfer{};
    }
    const ssize_t rec = ::recv(ToFd(handle_), buffer.data(), buffer.size(), 0);
    if (rec == 0) {
        return IoTransfer{.bytes = 0, .would_block = false, .closed = true};
    }
    if (rec < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            return IoTransfer{.bytes = 0, .would_block = true, .closed = false};
        }
        if (errno == ETIMEDOUT) {
            return MakeError(ErrorCode::Timeout, "recv timed out");
        }
        return MakeError(ErrorCode::NetworkError, std::format("recv failed (errno {})", errno));
    }
    return IoTransfer{
        .bytes = static_cast<std::size_t>(rec), .would_block = false, .closed = false};
}

Result<std::size_t> NativeSocket::SendTo(std::span<const std::byte> data,
                                         const Endpoint& destination) {
    sockaddr_storage ss{};
    const socklen_t len = FillSockAddr(destination, ss);
    const ssize_t sent = ::sendto(ToFd(handle_), data.data(), data.size(), MSG_NOSIGNAL,
                                  reinterpret_cast<const sockaddr*>(&ss), len);
    if (sent < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            return std::size_t{0};
        }
        return MakeError(ErrorCode::NetworkError, std::format("sendto failed (errno {})", errno));
    }
    return static_cast<std::size_t>(sent);
}

Result<std::optional<std::pair<std::size_t, Endpoint>>>
NativeSocket::RecvFrom(std::span<std::byte> buffer) {
    sockaddr_storage ss{};
    socklen_t len = sizeof(ss);
    const ssize_t rec = ::recvfrom(ToFd(handle_), buffer.data(), buffer.size(), 0,
                                   reinterpret_cast<sockaddr*>(&ss), &len);
    if (rec < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            return std::optional<std::pair<std::size_t, Endpoint>>{std::nullopt};
        }
        return MakeError(ErrorCode::NetworkError, std::format("recvfrom failed (errno {})", errno));
    }
    const auto ep = FromSockAddr(ss);
    if (!ep) {
        return MakeError(ErrorCode::NetworkError, "recvfrom returned unsupported address family");
    }
    return std::optional<std::pair<std::size_t, Endpoint>>{
        std::pair<std::size_t, Endpoint>{static_cast<std::size_t>(rec), *ep}};
}

Result<Endpoint> NativeSocket::LocalEndpoint() const {
    sockaddr_storage ss{};
    socklen_t len = sizeof(ss);
    if (::getsockname(ToFd(handle_), reinterpret_cast<sockaddr*>(&ss), &len) < 0) {
        return MakeError(ErrorCode::NetworkError,
                         std::format("getsockname failed (errno {})", errno));
    }
    const auto ep = FromSockAddr(ss);
    if (!ep) {
        return MakeError(ErrorCode::NetworkError, "Unsupported socket family");
    }
    return *ep;
}

Result<Endpoint> NativeSocket::RemoteEndpoint() const {
    sockaddr_storage ss{};
    socklen_t len = sizeof(ss);
    if (::getpeername(ToFd(handle_), reinterpret_cast<sockaddr*>(&ss), &len) < 0) {
        return MakeError(ErrorCode::NetworkError,
                         std::format("getpeername failed (errno {})", errno));
    }
    const auto ep = FromSockAddr(ss);
    if (!ep) {
        return MakeError(ErrorCode::NetworkError, "Unsupported socket family");
    }
    return *ep;
}

Result<int> NativeSocket::GetSocketError() const {
    int err_val = 0;
    socklen_t opt_len = sizeof(err_val);
    if (::getsockopt(ToFd(handle_), SOL_SOCKET, SO_ERROR, &err_val, &opt_len) < 0) {
        return MakeError(ErrorCode::NetworkError,
                         std::format("getsockopt(SO_ERROR) failed (errno {})", errno));
    }
    return err_val;
}

} // namespace pigeon

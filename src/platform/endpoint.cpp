#include "platform/endpoint.hpp"

#include <cstring>
#include <format>
#include <mutex>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#endif

namespace pigeon {

void EnsureSocketRuntime() {
#ifdef _WIN32
    static std::once_flag init_flag;
    std::call_once(init_flag, [] {
        WSADATA wsa{};
        (void)WSAStartup(MAKEWORD(2, 2), &wsa);
    });
#endif
}

Result<IpAddress> IpAddress::Parse(std::string_view text) {
    EnsureSocketRuntime();
    std::string buf(text);

    in_addr v4{};
    if (inet_pton(AF_INET, buf.c_str(), &v4) == 1) {
        V4Bytes bytes{};
        std::memcpy(bytes.data(), &v4, 4);
        return IpAddress(bytes);
    }

    in6_addr v6{};
    if (inet_pton(AF_INET6, buf.c_str(), &v6) == 1) {
        V6Bytes bytes{};
        std::memcpy(bytes.data(), &v6, 16);
        return IpAddress(bytes);
    }

    return MakeError(ErrorCode::InvalidArgument, std::format("Invalid IP address: {}", text));
}

std::string IpAddress::ToString() const {
    EnsureSocketRuntime();
    if (IsV4()) {
        std::array<char, INET_ADDRSTRLEN> buf{};
        in_addr addr{};
        std::memcpy(&addr, AsV4().data(), 4);
        if (inet_ntop(AF_INET, &addr, buf.data(), static_cast<socklen_t>(buf.size())) != nullptr) {
            return std::string(buf.data());
        }
        return "0.0.0.0";
    }

    std::array<char, INET6_ADDRSTRLEN> buf{};
    in6_addr addr{};
    std::memcpy(&addr, AsV6().data(), 16);
    if (inet_ntop(AF_INET6, &addr, buf.data(), static_cast<socklen_t>(buf.size())) != nullptr) {
        return std::string(buf.data());
    }
    return "::";
}

std::string Endpoint::ToString() const {
    if (ip.IsV6()) {
        return std::format("[{}]:{}", ip.ToString(), port);
    }
    return std::format("{}:{}", ip.ToString(), port);
}

} // namespace pigeon

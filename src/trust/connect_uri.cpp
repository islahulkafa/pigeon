#include "trust/connect_uri.hpp"

#include <charconv>
#include <format>

namespace pigeon {

namespace {

[[nodiscard]] bool IsUnreservedUriChar(unsigned char c) noexcept {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
           c == '-' || c == '_' || c == '.' || c == '~';
}

[[nodiscard]] std::string PercentEncode(std::string_view s) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size());
    for (const unsigned char c : s) {
        if (IsUnreservedUriChar(c)) {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(kHex[c >> 4U]);
            out.push_back(kHex[c & 0x0FU]);
        }
    }
    return out;
}

[[nodiscard]] int HexVal(char c) noexcept {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return 10 + (c - 'a');
    }
    if (c >= 'A' && c <= 'F') {
        return 10 + (c - 'A');
    }
    return -1;
}

[[nodiscard]] std::string PercentDecode(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2U < s.size()) {
            const int hi = HexVal(s[i + 1U]);
            const int lo = HexVal(s[i + 2U]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2U;
                continue;
            }
        } else if (s[i] == '+') {
            out.push_back(' ');
            continue;
        }
        out.push_back(s[i]);
    }
    return out;
}

} // namespace

std::optional<Fingerprint> ParseFingerprintHex(std::string_view hex) noexcept {
    if (hex.size() != 64U) {
        return std::nullopt;
    }
    Fingerprint fp{};
    for (std::size_t i = 0; i < 32U; ++i) {
        const int hi = HexVal(hex[i * 2U]);
        const int lo = HexVal(hex[i * 2U + 1U]);
        if (hi < 0 || lo < 0) {
            return std::nullopt;
        }
        fp[i] = static_cast<std::uint8_t>((hi << 4) | lo);
    }
    return fp;
}

std::string FormatConnectUri(const Endpoint& endpoint, const Fingerprint& fp,
                             std::string_view device_name) {
    const std::string host =
        endpoint.ip.IsV6() ? std::format("[{}]", endpoint.ip.ToString()) : endpoint.ip.ToString();
    std::string out = std::format("pigeon://{}:{}?fp={}", host, endpoint.port, FingerprintToHex(fp));
    if (!device_name.empty()) {
        out.append("&name=");
        out.append(PercentEncode(device_name));
    }
    return out;
}

Result<ConnectUri> ParseConnectUri(std::string_view uri) {
    while (!uri.empty() && (uri.front() == ' ' || uri.front() == '\t' || uri.front() == '\r' ||
                            uri.front() == '\n')) {
        uri.remove_prefix(1U);
    }
    while (!uri.empty() && (uri.back() == ' ' || uri.back() == '\t' || uri.back() == '\r' ||
                            uri.back() == '\n')) {
        uri.remove_suffix(1U);
    }

    constexpr std::string_view kScheme = "pigeon://";
    if (!uri.starts_with(kScheme)) {
        return MakeError(ErrorCode::InvalidArgument, "Connect URI must start with pigeon://");
    }
    uri.remove_prefix(kScheme.size());

    const std::size_t qpos = uri.find('?');
    std::string_view authority = (qpos == std::string_view::npos) ? uri : uri.substr(0, qpos);
    const std::string_view query =
        (qpos == std::string_view::npos) ? std::string_view{} : uri.substr(qpos + 1U);

    if (const std::size_t slash = authority.find('/'); slash != std::string_view::npos) {
        authority = authority.substr(0, slash);
    }

    std::string_view host_str;
    std::string_view port_str;
    if (!authority.empty() && authority.front() == '[') {
        const std::size_t rb = authority.find(']');
        if (rb == std::string_view::npos || rb + 1U >= authority.size() ||
            authority[rb + 1U] != ':') {
            return MakeError(ErrorCode::InvalidArgument, "Malformed IPv6 authority in Connect URI");
        }
        host_str = authority.substr(1U, rb - 1U);
        port_str = authority.substr(rb + 2U);
    } else {
        const std::size_t colon = authority.rfind(':');
        if (colon == std::string_view::npos) {
            return MakeError(ErrorCode::InvalidArgument, "Missing port in Connect URI");
        }
        host_str = authority.substr(0, colon);
        port_str = authority.substr(colon + 1U);
    }

    auto ip = IpAddress::Parse(host_str);
    if (!ip) {
        return MakeError(ErrorCode::InvalidArgument, "Invalid IP address in Connect URI");
    }
    if (port_str.empty()) {
        return MakeError(ErrorCode::InvalidArgument, "Empty port in Connect URI");
    }
    std::uint32_t port_u32 = 0;
    const auto [ptr, ec] =
        std::from_chars(port_str.data(), port_str.data() + port_str.size(), port_u32);
    if (ec != std::errc{} || ptr != port_str.data() + port_str.size() || port_u32 == 0U ||
        port_u32 > 65535U) {
        return MakeError(ErrorCode::InvalidArgument, "Invalid port in Connect URI");
    }

    ConnectUri out{};
    out.endpoint = Endpoint{*ip, static_cast<std::uint16_t>(port_u32)};

    std::size_t pos = 0;
    while (pos < query.size()) {
        const std::size_t amp = query.find('&', pos);
        const std::string_view param =
            (amp == std::string_view::npos) ? query.substr(pos) : query.substr(pos, amp - pos);
        const std::size_t eq = param.find('=');
        if (eq != std::string_view::npos) {
            const std::string_view key = param.substr(0, eq);
            const std::string_view val = param.substr(eq + 1U);
            if (key == "fp" && !val.empty()) {
                auto fp = ParseFingerprintHex(val);
                if (!fp) {
                    return MakeError(ErrorCode::InvalidArgument,
                                     "Invalid SHA-256 fingerprint in Connect URI");
                }
                out.fingerprint = *fp;
            } else if (key == "name") {
                out.device_name = PercentDecode(val);
            }
        }
        if (amp == std::string_view::npos) {
            break;
        }
        pos = amp + 1U;
    }

    return out;
}

} // namespace pigeon

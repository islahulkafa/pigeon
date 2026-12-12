#include "discovery/discovery_codec.hpp"

#include <array>
#include <cstring>

namespace pigeon {

namespace {

constexpr std::array<std::uint8_t, 4> kDiscoveryMagic{'P', 'G', 'N', '1'};
constexpr std::uint8_t kDiscoveryVersion = 1U;
constexpr std::size_t kDiscoveryHeaderSize = 4U + 1U + 1U + 32U + 2U + 1U + 1U; // 42 bytes

} // namespace

std::string SanitizeDeviceName(std::string_view raw_utf8) {
    std::string out;
    out.reserve(kMaxDeviceNameBytes);

    std::size_t i = 0;
    while (i < raw_utf8.size() && out.size() < kMaxDeviceNameBytes) {
        const auto c = static_cast<unsigned char>(raw_utf8[i]);
        if (c < 0x80U) {
            if (c >= 0x20U && c != 0x7FU) {
                out.push_back(static_cast<char>(c));
            }
            ++i;
            continue;
        }

        std::size_t seq_len = 0;
        if ((c & 0xE0U) == 0xC0U && c >= 0xC2U) {
            seq_len = 2U;
        } else if ((c & 0xF0U) == 0xE0U) {
            seq_len = 3U;
        } else if ((c & 0xF8U) == 0xF0U && c <= 0xF4U) {
            seq_len = 4U;
        } else {
            ++i;
            continue;
        }

        if (i + seq_len > raw_utf8.size()) {
            break;
        }

        bool valid = true;
        for (std::size_t k = 1U; k < seq_len; ++k) {
            if ((static_cast<unsigned char>(raw_utf8[i + k]) & 0xC0U) != 0x80U) {
                valid = false;
                break;
            }
        }
        if (!valid) {
            ++i;
            continue;
        }
        if (out.size() + seq_len > kMaxDeviceNameBytes) {
            break;
        }
        out.append(raw_utf8.substr(i, seq_len));
        i += seq_len;
    }

    if (out.empty()) {
        return "Unknown Device";
    }
    return out;
}

std::vector<std::uint8_t> EncodeDiscoveryPacket(const DiscoveryPacket& pkt) {
    const std::string clean_name = SanitizeDeviceName(pkt.device_name);
    std::vector<std::uint8_t> out;
    out.reserve(kDiscoveryHeaderSize + clean_name.size());

    out.insert(out.end(), kDiscoveryMagic.begin(), kDiscoveryMagic.end());
    out.push_back(kDiscoveryVersion);
    out.push_back(static_cast<std::uint8_t>(pkt.type));
    out.insert(out.end(), pkt.fingerprint.begin(), pkt.fingerprint.end());
    out.push_back(static_cast<std::uint8_t>((pkt.tcp_port >> 8U) & 0xFFU));
    out.push_back(static_cast<std::uint8_t>(pkt.tcp_port & 0xFFU));
    out.push_back(static_cast<std::uint8_t>(pkt.platform));
    out.push_back(static_cast<std::uint8_t>(clean_name.size()));
    out.insert(out.end(), reinterpret_cast<const std::uint8_t*>(clean_name.data()),
               reinterpret_cast<const std::uint8_t*>(clean_name.data()) + clean_name.size());
    return out;
}

Result<DiscoveryPacket> DecodeDiscoveryPacket(std::span<const std::uint8_t> data) {
    if (data.size() < kDiscoveryHeaderSize) {
        return MakeError(ErrorCode::ParseError, "Discovery packet too short");
    }
    if (std::memcmp(data.data(), kDiscoveryMagic.data(), kDiscoveryMagic.size()) != 0) {
        return MakeError(ErrorCode::ParseError, "Invalid discovery magic");
    }
    if (data[4] != kDiscoveryVersion) {
        return MakeError(ErrorCode::ParseError, "Unsupported discovery protocol version");
    }
    if (data[5] > static_cast<std::uint8_t>(DiscoveryPacketType::Goodbye)) {
        return MakeError(ErrorCode::ParseError, "Unknown discovery packet type");
    }

    DiscoveryPacket pkt{};
    pkt.type = static_cast<DiscoveryPacketType>(data[5]);
    std::memcpy(pkt.fingerprint.data(), data.data() + 6U, 32U);
    pkt.tcp_port =
        static_cast<std::uint16_t>((static_cast<std::uint16_t>(data[38]) << 8U) | data[39]);
    pkt.platform = data[40] <= static_cast<std::uint8_t>(DevicePlatform::Linux)
                       ? static_cast<DevicePlatform>(data[40])
                       : DevicePlatform::Unknown;

    const std::size_t name_len = data[41];
    if (kDiscoveryHeaderSize + name_len != data.size()) {
        return MakeError(ErrorCode::ParseError, "Discovery packet length mismatch");
    }
    const std::string_view raw_name(reinterpret_cast<const char*>(data.data() + kDiscoveryHeaderSize),
                                    name_len);
    pkt.device_name = SanitizeDeviceName(raw_name);
    return pkt;
}

} // namespace pigeon

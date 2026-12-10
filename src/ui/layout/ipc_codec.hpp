#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace pigeon {

inline constexpr std::size_t kMaxIpcPayloadBytes = 65536U;

[[nodiscard]] inline std::string EncodeIpcArgs(std::span<const std::string> args) {
    std::string out;
    const auto count = static_cast<std::uint32_t>(args.size());
    out.append(reinterpret_cast<const char*>(&count), sizeof(count));
    for (const auto& arg : args) {
        if (out.size() + sizeof(std::uint32_t) + arg.size() > kMaxIpcPayloadBytes) {
            break;
        }
        const auto len = static_cast<std::uint32_t>(arg.size());
        out.append(reinterpret_cast<const char*>(&len), sizeof(len));
        out.append(arg);
    }
    return out;
}

[[nodiscard]] inline std::vector<std::string> DecodeIpcArgs(std::string_view payload) {
    std::vector<std::string> out;
    if (payload.size() < sizeof(std::uint32_t) || payload.size() > kMaxIpcPayloadBytes) {
        return out;
    }
    std::uint32_t count = 0;
    std::memcpy(&count, payload.data(), sizeof(count));
    std::size_t offset = sizeof(count);

    for (std::uint32_t i = 0; i < count; ++i) {
        if (offset + sizeof(std::uint32_t) > payload.size()) {
            return {};
        }
        std::uint32_t len = 0;
        std::memcpy(&len, payload.data() + offset, sizeof(len));
        offset += sizeof(len);
        if (len > kMaxIpcPayloadBytes || offset + len > payload.size()) {
            return {};
        }
        out.emplace_back(payload.substr(offset, len));
        offset += len;
    }
    return out;
}

struct StartupArgs {
    bool start_minimized{false};
    std::vector<std::string> send_paths;
};

[[nodiscard]] inline StartupArgs ParseStartupArgs(std::span<const std::string> args) {
    StartupArgs parsed;
    for (const auto& arg : args) {
        if (arg == "--minimized" || arg == "-minimized") {
            parsed.start_minimized = true;
            continue;
        }
        if (arg.empty() || arg.front() == '-') {
            continue;
        }
        bool dup = false;
        for (const auto& existing : parsed.send_paths) {
            if (existing == arg) {
                dup = true;
                break;
            }
        }
        if (!dup) {
            parsed.send_paths.push_back(arg);
        }
    }
    return parsed;
}

} // namespace pigeon

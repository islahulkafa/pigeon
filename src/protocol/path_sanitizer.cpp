#include "protocol/path_sanitizer.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <format>
#include <string>
#include <vector>

namespace pigeon {

namespace {

[[nodiscard]] bool IsWindowsReservedName(std::string_view segment) noexcept {
    const std::size_t dot = segment.find('.');
    const std::string_view stem = (dot == std::string_view::npos) ? segment : segment.substr(0, dot);
    if (stem.empty() || stem.size() > 4U) {
        return false;
    }
    std::array<char, 4> upper_buf{};
    for (std::size_t i = 0; i < stem.size(); ++i) {
        upper_buf.at(i) =
            static_cast<char>(std::toupper(static_cast<unsigned char>(stem.at(i))));
    }
    const std::string_view upper(upper_buf.data(), stem.size());
    static constexpr std::array<std::string_view, 22> kReserved = {
        "CON",  "PRN",  "AUX",  "NUL",  "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7",
        "COM8", "COM9", "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9",
    };
    return std::ranges::find(kReserved, upper) != kReserved.end();
}

[[nodiscard]] bool HasForbiddenChar(std::string_view segment) noexcept {
    return std::ranges::any_of(segment, [](char raw) noexcept {
        const auto uc = static_cast<unsigned char>(raw);
        if (uc < 0x20U || uc == 0x7FU) {
            return true;
        }
        return raw == '<' || raw == '>' || raw == ':' || raw == '"' || raw == '|' || raw == '?' ||
               raw == '*';
    });
}

} // namespace

Result<std::filesystem::path> SanitizeRelativePath(std::string_view rel_path) {
    if (rel_path.empty()) {
        return MakeError(ErrorCode::InvalidArgument, "Empty relative path");
    }
    if (rel_path.front() == '/' || rel_path.front() == '\\') {
        return MakeError(ErrorCode::InvalidArgument, "Absolute path rejected");
    }
    if (rel_path.size() >= 2U && std::isalpha(static_cast<unsigned char>(rel_path.at(0))) != 0 &&
        rel_path.at(1) == ':') {
        return MakeError(ErrorCode::InvalidArgument, "Drive-prefixed path rejected");
    }

    std::filesystem::path out;
    std::size_t pos = 0;
    while (pos <= rel_path.size()) {
        std::size_t next = rel_path.find_first_of("/\\", pos);
        if (next == std::string_view::npos) {
            next = rel_path.size();
        }
        const std::string_view seg = rel_path.substr(pos, next - pos);
        if (seg.empty()) {
            return MakeError(ErrorCode::InvalidArgument, "Empty path segment rejected");
        }
        if (seg == "." || seg == "..") {
            return MakeError(ErrorCode::InvalidArgument, "Path traversal segment rejected");
        }
        if (seg.back() == '.' || seg.back() == ' ') {
            return MakeError(ErrorCode::InvalidArgument,
                             "Segment ending in dot or space rejected");
        }
        if (HasForbiddenChar(seg)) {
            return MakeError(ErrorCode::InvalidArgument, "Forbidden character in path segment");
        }
        if (IsWindowsReservedName(seg)) {
            return MakeError(ErrorCode::InvalidArgument,
                             std::format("Reserved Windows filename rejected: {}", seg));
        }

        out /= std::filesystem::path(std::u8string(seg.begin(), seg.end()));
        if (next == rel_path.size()) {
            break;
        }
        pos = next + 1U;
    }

    if (out.empty()) {
        return MakeError(ErrorCode::InvalidArgument, "Sanitized path is empty");
    }
    return out;
}

std::filesystem::path ResolveCollisionPath(const std::filesystem::path& desired_path) {
    std::error_code ec;
    if (!std::filesystem::exists(desired_path, ec)) {
        return desired_path;
    }

    const auto parent = desired_path.parent_path();
    const auto stem = desired_path.stem().u8string();
    const auto ext = desired_path.extension().u8string();

    for (std::uint32_t idx = 1U; idx < 1000000U; ++idx) {
        const std::string suffix = std::format(" ({})", idx);
        std::u8string candidate_name = stem;
        candidate_name.append(suffix.begin(), suffix.end());
        candidate_name.append(ext);
        const auto candidate = parent / std::filesystem::path(candidate_name);
        if (!std::filesystem::exists(candidate, ec)) {
            return candidate;
        }
    }
    return desired_path;
}

} // namespace pigeon

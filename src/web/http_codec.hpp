#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace pigeon {

struct HttpRequestHead {
    std::string method;
    std::string path;
    std::string query;
    std::unordered_map<std::string, std::string> headers;
    std::optional<std::uint64_t> content_length;

    [[nodiscard]] std::string_view Header(std::string_view lower_name) const noexcept;
};

struct HttpByteRange {
    std::uint64_t start{0};
    std::uint64_t end{0};
};

[[nodiscard]] std::string ToLowerAscii(std::string_view s);
[[nodiscard]] std::string_view TrimAscii(std::string_view s) noexcept;
[[nodiscard]] std::string_view QueryParam(std::string_view query, std::string_view key) noexcept;
[[nodiscard]] std::optional<HttpRequestHead> ParseHttpRequestHead(std::string_view raw);
[[nodiscard]] std::optional<HttpByteRange>
ParseHttpByteRange(std::string_view range_hdr, std::uint64_t total_size) noexcept;
[[nodiscard]] std::string_view ExtractCookieValue(std::string_view cookie_hdr,
                                                  std::string_view name) noexcept;
[[nodiscard]] std::string HtmlEscape(std::string_view text);
[[nodiscard]] std::string FormatContentDisposition(std::string_view filename);
[[nodiscard]] std::string_view GuessMimeType(std::string_view name) noexcept;

} // namespace pigeon

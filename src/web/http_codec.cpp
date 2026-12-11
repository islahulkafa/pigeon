#include "web/http_codec.hpp"

#include "core/encoding.hpp"

#include <algorithm>
#include <charconv>

namespace pigeon {

std::string_view HttpRequestHead::Header(std::string_view lower_name) const noexcept {
    for (const auto& [k, v] : headers) {
        if (k == lower_name) {
            return v;
        }
    }
    return {};
}

std::string ToLowerAscii(std::string_view s) {
    std::string out(s);
    for (char& ch : out) {
        ch = AsciiLower(ch);
    }
    return out;
}

std::string_view TrimAscii(std::string_view s) noexcept {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) {
        s.remove_prefix(1U);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) {
        s.remove_suffix(1U);
    }
    return s;
}

std::string_view QueryParam(std::string_view query, std::string_view key) noexcept {
    while (!query.empty()) {
        const std::size_t amp = query.find('&');
        const std::string_view part =
            amp == std::string_view::npos ? query : query.substr(0U, amp);
        const std::size_t eq = part.find('=');
        if (eq != std::string_view::npos && part.substr(0U, eq) == key) {
            return part.substr(eq + 1U);
        }
        if (amp == std::string_view::npos) {
            break;
        }
        query.remove_prefix(amp + 1U);
    }
    return {};
}

std::optional<HttpRequestHead> ParseHttpRequestHead(std::string_view raw) {
    const std::size_t line_end = raw.find("\r\n");
    if (line_end == std::string_view::npos) {
        return std::nullopt;
    }
    const std::string_view req_line = raw.substr(0U, line_end);
    const std::size_t sp1 = req_line.find(' ');
    if (sp1 == std::string_view::npos) {
        return std::nullopt;
    }
    const std::size_t sp2 = req_line.find(' ', sp1 + 1U);
    if (sp2 == std::string_view::npos) {
        return std::nullopt;
    }

    HttpRequestHead head;
    head.method = std::string(req_line.substr(0U, sp1));
    const std::string_view target = req_line.substr(sp1 + 1U, sp2 - sp1 - 1U);
    const std::size_t qm = target.find('?');
    if (qm == std::string_view::npos) {
        head.path = std::string(target);
    } else {
        head.path = std::string(target.substr(0U, qm));
        head.query = std::string(target.substr(qm + 1U));
    }

    std::size_t pos = line_end + 2U;
    while (pos < raw.size()) {
        const std::size_t next = raw.find("\r\n", pos);
        const std::string_view line =
            next == std::string_view::npos ? raw.substr(pos) : raw.substr(pos, next - pos);
        if (line.empty()) {
            break;
        }
        const std::size_t colon = line.find(':');
        if (colon != std::string_view::npos && colon > 0U) {
            const std::string key = ToLowerAscii(TrimAscii(line.substr(0U, colon)));
            const std::string val(TrimAscii(line.substr(colon + 1U)));
            if (key == "content-length") {
                std::uint64_t len = 0;
                const auto* b = val.data();
                const auto* e = b + val.size();
                auto [ptr, ec] = std::from_chars(b, e, len);
                if (ec == std::errc{} && ptr == e) {
                    head.content_length = len;
                }
            }
            head.headers.insert_or_assign(key, val);
        }
        if (next == std::string_view::npos) {
            break;
        }
        pos = next + 2U;
    }
    return head;
}

std::optional<HttpByteRange> ParseHttpByteRange(std::string_view range_hdr,
                                                std::uint64_t total_size) noexcept {
    if (total_size == 0U || !range_hdr.starts_with("bytes=")) {
        return std::nullopt;
    }
    std::string_view spec = TrimAscii(range_hdr.substr(6U));
    if (spec.find(',') != std::string_view::npos) {
        return std::nullopt;
    }
    const std::size_t dash = spec.find('-');
    if (dash == std::string_view::npos) {
        return std::nullopt;
    }
    const std::string_view s_part = spec.substr(0U, dash);
    const std::string_view e_part = spec.substr(dash + 1U);

    auto parse_u64 = [](std::string_view sv) -> std::optional<std::uint64_t> {
        if (sv.empty()) {
            return std::nullopt;
        }
        std::uint64_t v = 0;
        const auto* b = sv.data();
        const auto* e = b + sv.size();
        auto [ptr, ec] = std::from_chars(b, e, v);
        if (ec != std::errc{} || ptr != e) {
            return std::nullopt;
        }
        return v;
    };

    if (s_part.empty()) {
        const auto suffix = parse_u64(e_part);
        if (!suffix.has_value() || *suffix == 0U) {
            return std::nullopt;
        }
        const std::uint64_t take = std::min(*suffix, total_size);
        return HttpByteRange{.start = total_size - take, .end = total_size - 1U};
    }

    const auto start = parse_u64(s_part);
    if (!start.has_value() || *start >= total_size) {
        return std::nullopt;
    }
    if (e_part.empty()) {
        return HttpByteRange{.start = *start, .end = total_size - 1U};
    }
    const auto end = parse_u64(e_part);
    if (!end.has_value() || *end < *start) {
        return std::nullopt;
    }
    return HttpByteRange{.start = *start, .end = std::min(*end, total_size - 1U)};
}

std::string_view ExtractCookieValue(std::string_view cookie_hdr, std::string_view name) noexcept {
    while (!cookie_hdr.empty()) {
        const std::size_t semi = cookie_hdr.find(';');
        const std::string_view part =
            TrimAscii(semi == std::string_view::npos ? cookie_hdr : cookie_hdr.substr(0U, semi));
        const std::size_t eq = part.find('=');
        if (eq != std::string_view::npos && TrimAscii(part.substr(0U, eq)) == name) {
            return TrimAscii(part.substr(eq + 1U));
        }
        if (semi == std::string_view::npos) {
            break;
        }
        cookie_hdr.remove_prefix(semi + 1U);
    }
    return {};
}

std::string HtmlEscape(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 16U);
    for (const char ch : text) {
        switch (ch) {
        case '&':
            out += "&amp;";
            break;
        case '<':
            out += "&lt;";
            break;
        case '>':
            out += "&gt;";
            break;
        case '"':
            out += "&quot;";
            break;
        case '\'':
            out += "&#39;";
            break;
        default:
            out.push_back(ch);
            break;
        }
    }
    return out;
}

std::string FormatContentDisposition(std::string_view filename) {
    std::string ascii_fallback;
    ascii_fallback.reserve(filename.size());
    for (const unsigned char c : filename) {
        if (c >= 0x20U && c < 0x7FU && c != '"' && c != '\\' && c != '/' && c != ';') {
            ascii_fallback.push_back(static_cast<char>(c));
        } else if (c >= 0x80U) {
            ascii_fallback.push_back('_');
        }
    }
    if (ascii_fallback.empty()) {
        ascii_fallback = "download";
    }

    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string utf8_star;
    utf8_star.reserve(filename.size() * 2U);
    for (const unsigned char c : filename) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~') {
            utf8_star.push_back(static_cast<char>(c));
        } else {
            utf8_star.push_back('%');
            utf8_star.push_back(kHex[(c >> 4U) & 0x0FU]);
            utf8_star.push_back(kHex[c & 0x0FU]);
        }
    }
    return "attachment; filename=\"" + ascii_fallback + "\"; filename*=UTF-8''" + utf8_star;
}

std::string_view GuessMimeType(std::string_view name) noexcept {
    const std::size_t dot = name.rfind('.');
    if (dot == std::string_view::npos) {
        return "application/octet-stream";
    }
    const std::string_view ext = name.substr(dot);
    if (AsciiEqualsIgnoreCase(ext, ".png")) {
        return "image/png";
    }
    if (AsciiEqualsIgnoreCase(ext, ".jpg") || AsciiEqualsIgnoreCase(ext, ".jpeg")) {
        return "image/jpeg";
    }
    if (AsciiEqualsIgnoreCase(ext, ".webp")) {
        return "image/webp";
    }
    if (AsciiEqualsIgnoreCase(ext, ".gif")) {
        return "image/gif";
    }
    if (AsciiEqualsIgnoreCase(ext, ".pdf")) {
        return "application/pdf";
    }
    if (AsciiEqualsIgnoreCase(ext, ".txt") || AsciiEqualsIgnoreCase(ext, ".log") ||
        AsciiEqualsIgnoreCase(ext, ".md")) {
        return "text/plain; charset=utf-8";
    }
    if (AsciiEqualsIgnoreCase(ext, ".mp4")) {
        return "video/mp4";
    }
    if (AsciiEqualsIgnoreCase(ext, ".mp3")) {
        return "audio/mpeg";
    }
    if (AsciiEqualsIgnoreCase(ext, ".zip")) {
        return "application/zip";
    }
    return "application/octet-stream";
}

} // namespace pigeon

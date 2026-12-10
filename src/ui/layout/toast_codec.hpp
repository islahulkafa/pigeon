#pragma once

#include <charconv>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace pigeon {

struct ToastButton {
    std::string label;
    std::string arguments;
};

struct ToastSpec {
    std::string tag;
    std::string title;
    std::string body;
    std::string launch_args;
    bool silent{false};
    std::vector<ToastButton> buttons;
};

struct ParsedToastAction {
    std::string verb;
    std::uint64_t id{0};
};

[[nodiscard]] inline std::string XmlEscape(std::string_view text) {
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
            out += "&apos;";
            break;
        default:
            out.push_back(ch);
            break;
        }
    }
    return out;
}

[[nodiscard]] inline std::string BuildToastXml(const ToastSpec& spec) {
    std::string xml = "<toast";
    if (!spec.launch_args.empty()) {
        xml += " launch=\"";
        xml += XmlEscape(spec.launch_args);
        xml += "\"";
    }
    xml += "><visual><binding template=\"ToastGeneric\"><text>";
    xml += XmlEscape(spec.title);
    xml += "</text><text>";
    xml += XmlEscape(spec.body);
    xml += "</text></binding></visual>";
    if (!spec.buttons.empty()) {
        xml += "<actions>";
        for (const auto& btn : spec.buttons) {
            xml += "<action content=\"";
            xml += XmlEscape(btn.label);
            xml += "\" arguments=\"";
            xml += XmlEscape(btn.arguments);
            xml += "\" activationType=\"foreground\"/>";
        }
        xml += "</actions>";
    }
    if (spec.silent) {
        xml += "<audio silent=\"true\"/>";
    }
    xml += "</toast>";
    return xml;
}

[[nodiscard]] inline std::optional<ParsedToastAction> ParseToastArguments(std::string_view raw) {
    const auto colon = raw.find(':');
    if (colon == std::string_view::npos || colon == 0U || colon + 1U >= raw.size()) {
        return std::nullopt;
    }
    const std::string_view verb = raw.substr(0U, colon);
    const std::string_view id_str = raw.substr(colon + 1U);
    std::uint64_t id = 0;
    const auto* begin = id_str.data();
    const auto* end = begin + id_str.size();
    auto [ptr, ec] = std::from_chars(begin, end, id);
    if (ec != std::errc{} || ptr != end) {
        return std::nullopt;
    }
    return ParsedToastAction{.verb = std::string(verb), .id = id};
}

} // namespace pigeon

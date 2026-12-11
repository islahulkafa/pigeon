#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace pigeon {

struct WebShareFileView {
    std::string name;
    std::uint64_t size{0};
};

namespace detail {
[[nodiscard]] std::string RenderPageShell(std::string_view title, std::string_view body);
} // namespace detail

[[nodiscard]] std::string RenderPinPage(std::string_view device_name, std::string_view token,
                                        bool bad_pin);

[[nodiscard]] std::string RenderSendPage(std::string_view device_name, std::string_view token,
                                         std::span<const WebShareFileView> files);

[[nodiscard]] std::string RenderReceivePage(std::string_view device_name, std::string_view token);

} // namespace pigeon

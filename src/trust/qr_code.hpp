#pragma once

#include "core/result.hpp"

#include <cstdint>
#include <string_view>
#include <vector>

namespace pigeon {

struct QrCode {
    int size{0};
    std::vector<std::uint8_t> modules; // size * size, 1 = dark, 0 = light

    [[nodiscard]] bool At(int x, int y) const noexcept {
        if (x < 0 || y < 0 || x >= size || y >= size) {
            return false;
        }
        return modules[static_cast<std::size_t>(y * size + x)] != 0U;
    }
};

[[nodiscard]] Result<QrCode> GenerateQrCode(std::string_view text);

} // namespace pigeon

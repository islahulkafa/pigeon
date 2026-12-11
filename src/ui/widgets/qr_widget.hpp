#pragma once

#include "platform/network_interface.hpp"
#include "trust/qr_code.hpp"
#include "ui/layout/theme.hpp"
#include "ui/widgets/widgets.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkPath.h"
#include "include/core/SkPathBuilder.h"

#include <algorithm>
#include <optional>
#include <string>

namespace pigeon {

struct CachedQrCode {
    int size{0};
    SkPath modules_path;

    void Build(std::string_view payload) {
        const auto res = GenerateQrCode(payload);
        if (!res) {
            size = 0;
            modules_path.reset();
            return;
        }
        const auto& qr = *res;
        size = qr.size;
        SkPathBuilder pb;
        for (int y = 0; y < qr.size; ++y) {
            for (int x = 0; x < qr.size; ++x) {
                if (qr.At(x, y)) {
                    pb.addRect(SkRect::MakeXYWH(static_cast<float>(x), static_cast<float>(y), 1.0F,
                                                1.0F));
                }
            }
        }
        modules_path = pb.detach();
    }

    void Draw(SkCanvas* canvas, SkRect box, const ThemePalette& palette) const {
        if (canvas == nullptr || size <= 0) {
            return;
        }
        SkPaint white_bg;
        white_bg.setAntiAlias(true);
        white_bg.setColor(SK_ColorWHITE);
        canvas->drawRoundRect(box, 8.0F, 8.0F, white_bg);

        SkPaint border_p;
        border_p.setAntiAlias(true);
        border_p.setStyle(SkPaint::kStroke_Style);
        border_p.setStrokeWidth(1.0F);
        border_p.setColor(ToSkColor(palette.border_subtle));
        canvas->drawRoundRect(box, 8.0F, 8.0F, border_p);

        const float pad = 12.0F;
        const float avail = std::max(24.0F, box.width() - pad * 2.0F);
        const float scale = avail / static_cast<float>(size);

        SkPaint mod_p;
        mod_p.setAntiAlias(false);
        mod_p.setColor(SK_ColorBLACK);

        canvas->save();
        canvas->translate(box.x() + pad, box.y() + pad);
        canvas->scale(scale, scale);
        canvas->drawPath(modules_path, mod_p);
        canvas->restore();
    }
};

[[nodiscard]] inline std::optional<std::string> SelectPrimaryLanIpv4() {
    const auto ifaces = EnumerateNetworkInterfaces();
    std::optional<std::string> first_ipv4;
    for (const auto& iface : ifaces) {
        if (!iface.is_up || iface.is_loopback || !iface.ipv4.has_value()) {
            continue;
        }
        const auto s = iface.ipv4->ToString();
        if (s.rfind("169.254.", 0) == 0) {
            continue;
        }
        if (!first_ipv4.has_value()) {
            first_ipv4 = s;
        }
        if (s.rfind("192.168.", 0) == 0 || s.rfind("10.", 0) == 0) {
            return s;
        }
    }
    return first_ipv4;
}

} // namespace pigeon

#include "ui/widgets/icons.hpp"

#include "ui/widgets/widgets.hpp"

#include "include/core/SkPaint.h"
#include "include/core/SkPath.h"
#include "include/core/SkPathBuilder.h"

#include <algorithm>
#include <cmath>

namespace pigeon {

namespace {

[[nodiscard]] SkPaint MakeStrokePaint(ColorRgba color, float stroke_width) {
    SkPaint p;
    p.setAntiAlias(true);
    p.setStyle(SkPaint::kStroke_Style);
    p.setStrokeWidth(stroke_width);
    p.setStrokeCap(SkPaint::kRound_Cap);
    p.setStrokeJoin(SkPaint::kRound_Join);
    p.setColor(ToSkColor(color));
    return p;
}

} // namespace

void DrawIcon(SkCanvas* canvas, IconId id, SkRect bounds, ColorRgba color, float stroke_width) {
    if (canvas == nullptr || bounds.width() <= 0.0F || bounds.height() <= 0.0F) {
        return;
    }

    const float side = std::min(bounds.width(), bounds.height());
    const float scale = side / 24.0F;
    const float ox = bounds.x() + (bounds.width() - side) * 0.5F;
    const float oy = bounds.y() + (bounds.height() - side) * 0.5F;

    canvas->save();
    canvas->translate(ox, oy);
    canvas->scale(scale, scale);

    const SkPaint stroke = MakeStrokePaint(color, stroke_width);

    switch (id) {
    case IconId::Send: {
        SkPathBuilder pb;
        pb.moveTo(22.0F, 2.0F);
        pb.lineTo(11.0F, 13.0F);
        pb.moveTo(22.0F, 2.0F);
        pb.lineTo(15.0F, 22.0F);
        pb.lineTo(11.0F, 13.0F);
        pb.lineTo(2.0F, 9.0F);
        pb.close();
        canvas->drawPath(pb.detach(), stroke);
        break;
    }
    case IconId::Folder: {
        SkPathBuilder pb;
        pb.moveTo(3.0F, 6.0F);
        pb.lineTo(3.0F, 19.0F);
        pb.quadTo(3.0F, 20.5F, 4.5F, 20.5F);
        pb.lineTo(19.5F, 20.5F);
        pb.quadTo(21.0F, 20.5F, 21.0F, 19.0F);
        pb.lineTo(21.0F, 8.5F);
        pb.quadTo(21.0F, 7.0F, 19.5F, 7.0F);
        pb.lineTo(11.5F, 7.0F);
        pb.lineTo(9.5F, 4.5F);
        pb.lineTo(4.5F, 4.5F);
        pb.quadTo(3.0F, 4.5F, 3.0F, 6.0F);
        pb.close();
        canvas->drawPath(pb.detach(), stroke);
        break;
    }
    case IconId::Devices: {
        canvas->drawRoundRect(SkRect::MakeXYWH(2.0F, 4.0F, 14.0F, 10.0F), 1.5F, 1.5F, stroke);
        canvas->drawLine(6.0F, 17.5F, 12.0F, 17.5F, stroke);
        canvas->drawLine(9.0F, 14.0F, 9.0F, 17.5F, stroke);
        canvas->drawRoundRect(SkRect::MakeXYWH(15.0F, 9.0F, 7.0F, 12.0F), 1.5F, 1.5F, stroke);
        break;
    }
    case IconId::Transfer: {
        SkPathBuilder pb;
        pb.moveTo(4.0F, 8.0F);
        pb.lineTo(20.0F, 8.0F);
        pb.moveTo(16.0F, 4.0F);
        pb.lineTo(20.0F, 8.0F);
        pb.lineTo(16.0F, 12.0F);
        pb.moveTo(20.0F, 16.0F);
        pb.lineTo(4.0F, 16.0F);
        pb.moveTo(8.0F, 12.0F);
        pb.lineTo(4.0F, 16.0F);
        pb.lineTo(8.0F, 20.0F);
        canvas->drawPath(pb.detach(), stroke);
        break;
    }
    case IconId::History: {
        canvas->drawCircle(12.0F, 12.0F, 9.0F, stroke);
        SkPathBuilder pb;
        pb.moveTo(12.0F, 7.0F);
        pb.lineTo(12.0F, 12.0F);
        pb.lineTo(15.5F, 14.0F);
        canvas->drawPath(pb.detach(), stroke);
        break;
    }
    case IconId::Shield: {
        SkPathBuilder pb;
        pb.moveTo(12.0F, 2.5F);
        pb.lineTo(20.0F, 6.0F);
        pb.lineTo(20.0F, 12.0F);
        pb.quadTo(20.0F, 18.0F, 12.0F, 21.5F);
        pb.quadTo(4.0F, 18.0F, 4.0F, 12.0F);
        pb.lineTo(4.0F, 6.0F);
        pb.close();
        pb.moveTo(9.0F, 12.0F);
        pb.lineTo(11.2F, 14.2F);
        pb.lineTo(15.5F, 9.5F);
        canvas->drawPath(pb.detach(), stroke);
        break;
    }
    case IconId::Plus: {
        canvas->drawLine(12.0F, 5.0F, 12.0F, 19.0F, stroke);
        canvas->drawLine(5.0F, 12.0F, 19.0F, 12.0F, stroke);
        break;
    }
    case IconId::Refresh: {
        SkPathBuilder pb;
        pb.arcTo(SkRect::MakeLTRB(4.0F, 4.0F, 20.0F, 20.0F), -45.0F, 290.0F, true);
        pb.moveTo(17.5F, 4.5F);
        pb.lineTo(19.5F, 9.0F);
        pb.lineTo(14.8F, 8.5F);
        canvas->drawPath(pb.detach(), stroke);
        break;
    }
    case IconId::Settings: {
        canvas->drawCircle(12.0F, 12.0F, 3.0F, stroke);
        SkPathBuilder pb;
        constexpr int kTeeth = 8;
        constexpr float kPi = 3.14159265F;
        for (int i = 0; i < kTeeth; ++i) {
            const float a0 = (static_cast<float>(i) * 2.0F * kPi) / static_cast<float>(kTeeth);
            const auto pt = [](float r, float a) {
                return SkPoint{12.0F + r * std::cos(a), 12.0F + r * std::sin(a)};
            };
            if (i == 0) {
                pb.moveTo(pt(6.8F, a0));
            } else {
                pb.lineTo(pt(6.8F, a0));
            }
            pb.lineTo(pt(9.4F, a0 + 0.16F));
            pb.lineTo(pt(9.4F, a0 + 0.28F));
            pb.lineTo(pt(6.8F, a0 + 0.50F));
            pb.lineTo(pt(6.8F, a0 + 0.62F));
        }
        pb.close();
        canvas->drawPath(pb.detach(), stroke);
        break;
    }
    case IconId::Search: {
        canvas->drawCircle(11.0F, 11.0F, 7.5F, stroke);
        canvas->drawLine(20.5F, 20.5F, 16.5F, 16.5F, stroke);
        break;
    }
    case IconId::Trash: {
        SkPathBuilder pb;
        pb.moveTo(3.0F, 6.0F);
        pb.lineTo(21.0F, 6.0F);
        pb.moveTo(19.0F, 6.0F);
        pb.lineTo(19.0F, 20.0F);
        pb.lineTo(5.0F, 20.0F);
        pb.lineTo(5.0F, 6.0F);
        pb.moveTo(9.0F, 6.0F);
        pb.lineTo(9.0F, 3.5F);
        pb.lineTo(15.0F, 3.5F);
        pb.lineTo(15.0F, 6.0F);
        canvas->drawPath(pb.detach(), stroke);
        break;
    }
    case IconId::CheckCircle: {
        canvas->drawCircle(12.0F, 12.0F, 9.0F, stroke);
        SkPathBuilder pb;
        pb.moveTo(8.5F, 12.0F);
        pb.lineTo(11.0F, 14.5F);
        pb.lineTo(15.5F, 9.5F);
        canvas->drawPath(pb.detach(), stroke);
        break;
    }
    case IconId::AlertTriangle: {
        SkPathBuilder pb;
        pb.moveTo(12.0F, 3.0F);
        pb.lineTo(21.0F, 19.5F);
        pb.lineTo(3.0F, 19.5F);
        pb.close();
        pb.moveTo(12.0F, 9.0F);
        pb.lineTo(12.0F, 14.0F);
        pb.moveTo(12.0F, 17.0F);
        pb.lineTo(12.0F, 17.2F);
        canvas->drawPath(pb.detach(), stroke);
        break;
    }
    case IconId::Info: {
        canvas->drawCircle(12.0F, 12.0F, 9.0F, stroke);
        canvas->drawLine(12.0F, 11.0F, 12.0F, 16.5F, stroke);
        canvas->drawLine(12.0F, 7.8F, 12.0F, 8.0F, stroke);
        break;
    }
    case IconId::Copy: {
        canvas->drawRoundRect(SkRect::MakeXYWH(9.0F, 9.0F, 11.0F, 11.0F), 1.5F, 1.5F, stroke);
        SkPathBuilder pb;
        pb.moveTo(6.0F, 15.0F);
        pb.lineTo(4.5F, 15.0F);
        pb.lineTo(4.5F, 4.5F);
        pb.lineTo(15.0F, 4.5F);
        pb.lineTo(15.0F, 6.0F);
        canvas->drawPath(pb.detach(), stroke);
        break;
    }
    case IconId::ArrowUp: {
        SkPathBuilder pb;
        pb.moveTo(12.0F, 19.0F);
        pb.lineTo(12.0F, 5.0F);
        pb.moveTo(6.0F, 11.0F);
        pb.lineTo(12.0F, 5.0F);
        pb.lineTo(18.0F, 11.0F);
        canvas->drawPath(pb.detach(), stroke);
        break;
    }
    case IconId::ArrowDown: {
        SkPathBuilder pb;
        pb.moveTo(12.0F, 5.0F);
        pb.lineTo(12.0F, 19.0F);
        pb.moveTo(6.0F, 13.0F);
        pb.lineTo(12.0F, 19.0F);
        pb.lineTo(18.0F, 13.0F);
        canvas->drawPath(pb.detach(), stroke);
        break;
    }
    case IconId::ChevronUp: {
        SkPathBuilder pb;
        pb.moveTo(6.0F, 15.0F);
        pb.lineTo(12.0F, 9.0F);
        pb.lineTo(18.0F, 15.0F);
        canvas->drawPath(pb.detach(), stroke);
        break;
    }
    case IconId::ChevronDown: {
        SkPathBuilder pb;
        pb.moveTo(6.0F, 9.0F);
        pb.lineTo(12.0F, 15.0F);
        pb.lineTo(18.0F, 9.0F);
        canvas->drawPath(pb.detach(), stroke);
        break;
    }
    case IconId::Close: {
        canvas->drawLine(6.0F, 6.0F, 18.0F, 18.0F, stroke);
        canvas->drawLine(18.0F, 6.0F, 6.0F, 18.0F, stroke);
        break;
    }
    case IconId::FileText: {
        SkPathBuilder pb;
        pb.moveTo(6.0F, 2.5F);
        pb.lineTo(14.5F, 2.5F);
        pb.lineTo(19.0F, 7.0F);
        pb.lineTo(19.0F, 21.0F);
        pb.lineTo(6.0F, 21.0F);
        pb.close();
        pb.moveTo(9.0F, 12.0F);
        pb.lineTo(16.0F, 12.0F);
        pb.moveTo(9.0F, 16.0F);
        pb.lineTo(14.0F, 16.0F);
        canvas->drawPath(pb.detach(), stroke);
        break;
    }
    case IconId::QrCode: {
        canvas->drawRect(SkRect::MakeXYWH(3.5F, 3.5F, 6.5F, 6.5F), stroke);
        canvas->drawRect(SkRect::MakeXYWH(14.0F, 3.5F, 6.5F, 6.5F), stroke);
        canvas->drawRect(SkRect::MakeXYWH(3.5F, 14.0F, 6.5F, 6.5F), stroke);
        SkPathBuilder pb;
        pb.moveTo(14.0F, 14.0F);
        pb.lineTo(17.5F, 14.0F);
        pb.moveTo(14.0F, 17.5F);
        pb.lineTo(14.0F, 20.5F);
        pb.moveTo(17.5F, 17.5F);
        pb.lineTo(20.5F, 17.5F);
        pb.lineTo(20.5F, 20.5F);
        canvas->drawPath(pb.detach(), stroke);
        break;
    }
    case IconId::Pause: {
        canvas->drawLine(8.5F, 5.5F, 8.5F, 18.5F, stroke);
        canvas->drawLine(15.5F, 5.5F, 15.5F, 18.5F, stroke);
        break;
    }
    case IconId::Play: {
        SkPathBuilder pb;
        pb.moveTo(7.5F, 5.0F);
        pb.lineTo(18.5F, 12.0F);
        pb.lineTo(7.5F, 19.0F);
        pb.close();
        canvas->drawPath(pb.detach(), stroke);
        break;
    }
    }

    canvas->restore();
}

} // namespace pigeon

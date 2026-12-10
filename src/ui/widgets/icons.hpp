#pragma once

#include "ui/layout/theme.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkRect.h"

namespace pigeon {

enum class IconId {
    Send,
    Folder,
    Devices,
    Transfer,
    History,
    Shield,
    Plus,
    Refresh,
    Settings,
    Search,
    Trash,
    CheckCircle,
    AlertTriangle,
    Info,
    Copy,
    ArrowUp,
    ArrowDown,
    ChevronUp,
    ChevronDown,
    Close,
    FileText,
    QrCode,
    Pause,
    Play,
};

void DrawIcon(SkCanvas* canvas, IconId id, SkRect bounds, ColorRgba color,
              float stroke_width = 1.5F);

} // namespace pigeon

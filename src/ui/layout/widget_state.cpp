#include "ui/layout/widget_state.hpp"

#include <algorithm>
#include <cmath>
#include <format>

namespace pigeon {

namespace {

[[nodiscard]] std::size_t PrevUtf8(std::string_view s, std::size_t pos) noexcept {
    if (pos == 0U) {
        return 0U;
    }
    std::size_t p = pos - 1U;
    while (p > 0U && (static_cast<unsigned char>(s[p]) & 0xC0U) == 0x80U) {
        --p;
    }
    return p;
}

[[nodiscard]] std::size_t NextUtf8(std::string_view s, std::size_t pos) noexcept {
    if (pos >= s.size()) {
        return s.size();
    }
    std::size_t p = pos + 1U;
    while (p < s.size() && (static_cast<unsigned char>(s[p]) & 0xC0U) == 0x80U) {
        ++p;
    }
    return p;
}

void AppendUtf8Codepoint(std::string& out, std::uint32_t cp) {
    if (cp < 0x80U) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800U) {
        out.push_back(static_cast<char>(0xC0U | (cp >> 6U)));
        out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
    } else if (cp < 0x10000U) {
        out.push_back(static_cast<char>(0xE0U | (cp >> 12U)));
        out.push_back(static_cast<char>(0x80U | ((cp >> 6U) & 0x3FU)));
        out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
    } else if (cp <= 0x10FFFFU) {
        out.push_back(static_cast<char>(0xF0U | (cp >> 18U)));
        out.push_back(static_cast<char>(0x80U | ((cp >> 12U) & 0x3FU)));
        out.push_back(static_cast<char>(0x80U | ((cp >> 6U) & 0x3FU)));
        out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
    }
}

} // namespace

void TextInputState::SetText(std::string value) {
    text = std::move(value);
    cursor = text.size();
    anchor = cursor;
}

void TextInputState::Focus(bool select_all) noexcept {
    focused = true;
    if (select_all) {
        anchor = 0;
        cursor = text.size();
    } else {
        cursor = std::min(cursor, text.size());
        anchor = cursor;
    }
}

void TextInputState::Blur() noexcept {
    focused = false;
    anchor = cursor;
}

std::pair<std::size_t, std::size_t> TextInputState::SelectionRange() const noexcept {
    return {std::min(cursor, anchor), std::max(cursor, anchor)};
}

std::string_view TextInputState::SelectedText() const noexcept {
    const auto [lo, hi] = SelectionRange();
    return std::string_view(text).substr(lo, hi - lo);
}

void TextInputState::SelectAll() noexcept {
    anchor = 0;
    cursor = text.size();
}

void TextInputState::DeleteSelection() {
    if (!HasSelection()) {
        return;
    }
    const auto [lo, hi] = SelectionRange();
    text.erase(lo, hi - lo);
    cursor = lo;
    anchor = lo;
}

void TextInputState::InsertText(std::string_view utf8) {
    DeleteSelection();
    text.insert(cursor, utf8);
    cursor += utf8.size();
    anchor = cursor;
}

void TextInputState::InsertChar(std::uint32_t codepoint) {
    if (codepoint < 0x20U || codepoint == 0x7FU) {
        return;
    }
    std::string encoded;
    AppendUtf8Codepoint(encoded, codepoint);
    InsertText(encoded);
}

void TextInputState::Backspace() {
    if (HasSelection()) {
        DeleteSelection();
        return;
    }
    if (cursor == 0U) {
        return;
    }
    const std::size_t prev = PrevUtf8(text, cursor);
    text.erase(prev, cursor - prev);
    cursor = prev;
    anchor = prev;
}

void TextInputState::DeleteForward() {
    if (HasSelection()) {
        DeleteSelection();
        return;
    }
    if (cursor >= text.size()) {
        return;
    }
    const std::size_t next = NextUtf8(text, cursor);
    text.erase(cursor, next - cursor);
    anchor = cursor;
}

void TextInputState::MoveLeft(bool extend_selection) noexcept {
    cursor = PrevUtf8(text, cursor);
    if (!extend_selection) {
        anchor = cursor;
    }
}

void TextInputState::MoveRight(bool extend_selection) noexcept {
    cursor = NextUtf8(text, cursor);
    if (!extend_selection) {
        anchor = cursor;
    }
}

void TextInputState::MoveHome(bool extend_selection) noexcept {
    cursor = 0;
    if (!extend_selection) {
        anchor = cursor;
    }
}

void TextInputState::MoveEnd(bool extend_selection) noexcept {
    cursor = text.size();
    if (!extend_selection) {
        anchor = cursor;
    }
}

void ScrollState::SetBounds(float content_h, float viewport_h) noexcept {
    content_height = std::max(0.0F, content_h);
    viewport_height = std::max(0.0F, viewport_h);
    Clamp();
}

void ScrollState::ScrollBy(float delta_y) noexcept {
    offset_y += delta_y;
    target_offset_y = offset_y;
    Clamp();
}

void ScrollState::SmoothScrollBy(float delta_y, bool animate) noexcept {
    if (!animate) {
        ScrollBy(delta_y);
        return;
    }
    target_offset_y = std::clamp(target_offset_y + delta_y, 0.0F, MaxScroll());
}

bool ScrollState::StepAnimation(float dt_sec, bool animate) noexcept {
    Clamp();
    if (!animate) {
        offset_y = target_offset_y;
        return false;
    }
    const float diff = target_offset_y - offset_y;
    if (std::abs(diff) <= 0.4F) {
        offset_y = target_offset_y;
        return false;
    }
    const float clamped = std::clamp(dt_sec, 0.0F, 0.05F);
    const float alpha = 1.0F - std::exp(-24.0F * clamped);
    offset_y += diff * alpha;
    Clamp();
    return std::abs(target_offset_y - offset_y) > 0.4F;
}

void ScrollState::Clamp() noexcept {
    const float max_s = MaxScroll();
    offset_y = std::clamp(offset_y, 0.0F, max_s);
    target_offset_y = std::clamp(target_offset_y, 0.0F, max_s);
}

bool ScrollState::IsAnimating() const noexcept {
    return std::abs(target_offset_y - offset_y) > 0.4F;
}

float ScrollState::MaxScroll() const noexcept {
    return std::max(0.0F, content_height - viewport_height);
}

UiRect ScrollState::ScrollbarThumbRect(UiRect track) const noexcept {
    if (content_height <= viewport_height || viewport_height <= 0.0F || track.h <= 0.0F) {
        return {};
    }
    const float ratio = std::clamp(viewport_height / content_height, 0.05F, 1.0F);
    const float thumb_h = std::max(24.0F, track.h * ratio);
    const float max_s = MaxScroll();
    const float pos_ratio = max_s > 0.0F ? (offset_y / max_s) : 0.0F;
    const float thumb_y = track.y + (track.h - thumb_h) * pos_ratio;
    return UiRect{track.x, thumb_y, track.w, thumb_h};
}

void SplitPaneState::BeginDrag(float pointer_y) noexcept {
    dragging = true;
    drag_start_y = pointer_y;
    drag_start_height = bottom_height;
}

void SplitPaneState::UpdateDrag(float pointer_y, float total_available_height) noexcept {
    if (!dragging) {
        return;
    }
    const float delta = drag_start_y - pointer_y;
    const float max_h = std::min(max_bottom_height, std::max(min_bottom_height, total_available_height - 140.0F));
    bottom_height = std::clamp(drag_start_height + delta, min_bottom_height, max_h);
}

void SplitPaneState::EndDrag() noexcept { dragging = false; }

void DropdownState::Close() noexcept {
    open = false;
    popup_rect = {};
    item_rects.clear();
}

std::optional<std::size_t> DropdownState::HitTestItem(float x, float y) const noexcept {
    if (!open) {
        return std::nullopt;
    }
    for (std::size_t i = 0; i < item_rects.size(); ++i) {
        if (item_rects[i].Contains(x, y)) {
            return i;
        }
    }
    return std::nullopt;
}

void LayoutDropdownPopup(DropdownState& state, UiRect trigger, float window_w, float window_h,
                         float item_h, float min_w) noexcept {
    state.trigger_rect = trigger;
    state.item_rects.clear();
    if (state.options.empty()) {
        state.open = false;
        state.popup_rect = {};
        return;
    }
    const float w = std::max(trigger.w, min_w);
    const float h = static_cast<float>(state.options.size()) * item_h;
    float x = trigger.x;
    if (x + w > window_w - 6.0F) {
        x = std::max(6.0F, window_w - w - 6.0F);
    }
    float y = trigger.y + trigger.h + 2.0F;
    if (y + h > window_h - 6.0F) {
        const float above_y = trigger.y - h - 2.0F;
        if (above_y >= 6.0F) {
            y = above_y;
        } else {
            y = std::max(6.0F, window_h - h - 6.0F);
        }
    }
    state.popup_rect = UiRect{x, y, w, h};
    state.item_rects.reserve(state.options.size());
    for (std::size_t i = 0; i < state.options.size(); ++i) {
        state.item_rects.push_back(UiRect{x, y + static_cast<float>(i) * item_h, w, item_h});
    }
    state.open = true;
}

UiRect ComputeDialogBodyRect(float win_w, float win_h) noexcept {
    return UiRect{DialogMetrics::kMargin, DialogMetrics::kMargin,
                  std::max(0.0F, win_w - 2.0F * DialogMetrics::kMargin),
                  std::max(0.0F, win_h - DialogMetrics::kFooterH - 2.0F * DialogMetrics::kMargin)};
}

std::pair<UiRect, UiRect> ComputeDialogFooterButtons(float win_w, float win_h, float primary_w,
                                                     float cancel_w) noexcept {
    const float btn_y = win_h - DialogMetrics::kFooterH +
                        (DialogMetrics::kFooterH - DialogMetrics::kButtonH) * 0.5F;
    const UiRect cancel_rect{win_w - DialogMetrics::kMargin - cancel_w, btn_y, cancel_w,
                             DialogMetrics::kButtonH};
    const UiRect primary_rect{cancel_rect.x - 8.0F - primary_w, btn_y, primary_w,
                              DialogMetrics::kButtonH};
    return {primary_rect, cancel_rect};
}

bool CycleTextInputFocus(std::span<TextInputState* const> inputs, bool reverse) noexcept {
    if (inputs.empty()) {
        return false;
    }
    std::optional<std::size_t> current;
    for (std::size_t i = 0; i < inputs.size(); ++i) {
        if (inputs[i] != nullptr && inputs[i]->focused) {
            current = i;
            inputs[i]->Blur();
            break;
        }
    }
    std::size_t next = 0;
    if (current.has_value()) {
        next = reverse ? ((*current + inputs.size() - 1U) % inputs.size())
                       : ((*current + 1U) % inputs.size());
    }
    if (inputs[next] != nullptr) {
        inputs[next]->Focus(true);
        return true;
    }
    return false;
}

std::string FormatBytes(std::uint64_t bytes) {
    constexpr double kKb = 1024.0;
    constexpr double kMb = kKb * 1024.0;
    constexpr double kGb = kMb * 1024.0;
    const auto d = static_cast<double>(bytes);
    if (d >= kGb) {
        return std::format("{:.2f} GiB", d / kGb);
    }
    if (d >= kMb) {
        return std::format("{:.1f} MiB", d / kMb);
    }
    if (d >= kKb) {
        return std::format("{:.1f} KiB", d / kKb);
    }
    return std::format("{} B", bytes);
}

std::string FormatSpeed(double bytes_per_sec) {
    if (bytes_per_sec <= 0.5) {
        return "0 B/s";
    }
    return std::format("{}/s", FormatBytes(static_cast<std::uint64_t>(bytes_per_sec)));
}

std::string FormatEta(std::int64_t seconds) {
    if (seconds < 0) {
        return {};
    }
    if (seconds < 60) {
        return std::format("{}s left", seconds);
    }
    if (seconds < 3600) {
        return std::format("{}m {}s left", seconds / 60, seconds % 60);
    }
    return std::format("{}h {}m left", seconds / 3600, (seconds % 3600) / 60);
}

} // namespace pigeon

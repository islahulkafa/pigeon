#pragma once

#include "session/snapshot.hpp"
#include "ui/layout/theme.hpp"
#include "ui/layout/widget_state.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkRect.h"

#include <chrono>
#include <filesystem>
#include <functional>
#include <optional>
#include <vector>

namespace pigeon {

class SendFilesDialog {
public:
    using SendCallback =
        std::function<void(std::vector<PeerSnapshot> peers, std::vector<std::filesystem::path> paths)>;

    void Open(std::vector<std::filesystem::path> paths, std::vector<PeerSnapshot> peers,
              SendCallback on_send);
    void AddPaths(const std::vector<std::filesystem::path>& paths);
    void UpdatePeers(std::vector<PeerSnapshot> peers);

    void Render(SkCanvas* canvas, float w, float h, const SkFont& font_body,
                const SkFont& font_small, const SkFont& font_header, const ThemePalette& palette);
    void OnMouseMove(float x, float y);
    void OnMouseButton(bool down, float x, float y);
    void OnMouseWheel(float delta_y);
    bool OnKey(std::uint32_t vk, bool down);

    [[nodiscard]] bool ShouldClose() const noexcept { return close_requested_; }

private:
    void ConfirmSend();
    [[nodiscard]] bool IsPeerChecked(const Fingerprint& fp) const noexcept;
    void TogglePeerChecked(const Fingerprint& fp);
    [[nodiscard]] std::optional<std::size_t> HitTestRow(float x, float y) const noexcept;

    std::vector<std::filesystem::path> paths_;
    std::vector<PeerSnapshot> peers_;
    SendCallback on_send_;
    std::optional<std::size_t> selected_index_;
    std::vector<Fingerprint> checked_fps_;
    ScrollState scroll_{};
    SkRect select_all_rect_{};
    SkRect list_rect_{};
    SkRect send_rect_{};
    SkRect cancel_rect_{};
    std::optional<std::size_t> last_click_row_;
    std::chrono::steady_clock::time_point last_click_time_{};
    float mouse_x_{0.0F};
    float mouse_y_{0.0F};
    bool close_requested_{false};
};

} // namespace pigeon

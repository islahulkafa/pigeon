#include "ui/layout/ui_state.hpp"

#include "platform/file.hpp"

#include <cstring>
#include <format>

namespace pigeon {

namespace {

constexpr std::uint32_t kUiStateMagic = 0x50475531U; // "PGU1"

struct WireUiState {
    std::uint32_t magic{kUiStateMagic};
    std::uint8_t has_window_rect{0};
    std::uint8_t window_maximized{0};
    std::uint8_t inspector_open{1};
    std::uint8_t sidebar_visible{1};
    std::int32_t window_x{0};
    std::int32_t window_y{0};
    std::int32_t window_w{1160};
    std::int32_t window_h{720};
    float split_bottom_height{210.0F};
};

} // namespace

std::vector<std::byte> EncodeUiState(const UiState& state) {
    WireUiState wire{};
    wire.has_window_rect = state.has_window_rect ? 1U : 0U;
    wire.window_maximized = state.window_maximized ? 1U : 0U;
    wire.inspector_open = state.inspector_open ? 1U : 0U;
    wire.sidebar_visible = state.sidebar_visible ? 1U : 0U;
    wire.window_x = state.window_x;
    wire.window_y = state.window_y;
    wire.window_w = state.window_w;
    wire.window_h = state.window_h;
    wire.split_bottom_height = state.split_bottom_height;

    std::vector<std::byte> out(sizeof(wire));
    std::memcpy(out.data(), &wire, sizeof(wire));
    return out;
}

Result<UiState> DecodeUiState(std::span<const std::byte> data) {
    if (data.size() != sizeof(WireUiState)) {
        return MakeError(ErrorCode::ParseError, "Invalid UiState size");
    }
    WireUiState wire{};
    std::memcpy(&wire, data.data(), sizeof(wire));
    if (wire.magic != kUiStateMagic) {
        return MakeError(ErrorCode::ParseError, "Invalid UiState magic");
    }
    UiState st{};
    st.has_window_rect = wire.has_window_rect != 0U;
    st.window_maximized = wire.window_maximized != 0U;
    st.inspector_open = wire.inspector_open != 0U;
    st.sidebar_visible = wire.sidebar_visible != 0U;
    st.window_x = wire.window_x;
    st.window_y = wire.window_y;
    st.window_w = wire.window_w;
    st.window_h = wire.window_h;
    st.split_bottom_height = wire.split_bottom_height;
    return st;
}

Result<UiState> LoadUiState(const std::filesystem::path& path) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        return UiState{};
    }
    auto f = NativeFile::OpenReadOnly(path);
    if (!f) {
        return std::unexpected(f.error());
    }
    auto sz = f->Size();
    if (!sz || *sz != sizeof(WireUiState)) {
        return MakeError(ErrorCode::ParseError, "Unexpected UiState file size");
    }
    std::vector<std::byte> buf(sizeof(WireUiState));
    auto n = f->ReadAt(0, buf);
    if (!n || *n != buf.size()) {
        return MakeError(ErrorCode::IoError, "Short read on UiState");
    }
    return DecodeUiState(buf);
}

Result<void> SaveUiStateAtomic(const std::filesystem::path& path, const UiState& state) {
    const auto bytes = EncodeUiState(state);
    auto tmp = path;
    tmp += ".tmp";
    {
        auto f = NativeFile::CreateTruncated(tmp, true);
        if (!f) {
            return std::unexpected(f.error());
        }
        auto w = f->WriteAt(0, bytes);
        if (!w || *w != bytes.size()) {
            return MakeError(ErrorCode::IoError, "Short write on UiState");
        }
        if (auto fl = f->Flush(); !fl) {
            return std::unexpected(fl.error());
        }
    }
    std::error_code ec;
    std::filesystem::rename(tmp, path, ec);
    if (ec) {
        std::filesystem::remove(tmp, ec);
        return MakeError(ErrorCode::IoError,
                         std::format("Atomic rename of UiState failed: {}", ec.message()));
    }
    return {};
}

} // namespace pigeon

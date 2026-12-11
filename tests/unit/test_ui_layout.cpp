#include <gtest/gtest.h>

#include "ui/layout/ipc_codec.hpp"
#include "ui/layout/table_model.hpp"
#include "ui/layout/theme.hpp"
#include "ui/layout/toast_codec.hpp"
#include "ui/layout/ui_state.hpp"
#include "ui/layout/widget_state.hpp"
#include "ui/layout/window_layout.hpp"

#include <array>
#include <filesystem>

namespace {

TEST(UiLayoutTest, ThemeContrastMeetsWcagAa) {
    const auto dark = pigeon::ThemePalette::Dark();
    const auto light = pigeon::ThemePalette::Light();

    for (const auto& palette : {dark, light}) {
        EXPECT_GE(pigeon::ContrastRatio(palette.text_primary, palette.bg_canvas), 4.5);
        EXPECT_GE(pigeon::ContrastRatio(palette.text_primary, palette.bg_surface), 4.5);
        EXPECT_GE(pigeon::ContrastRatio(palette.text_primary, palette.bg_elevated), 4.5);
        EXPECT_GE(pigeon::ContrastRatio(palette.text_primary, palette.bg_sidebar), 4.5);
        EXPECT_GE(pigeon::ContrastRatio(palette.text_on_accent, palette.accent_primary), 4.5);
    }
}

TEST(UiLayoutTest, WindowLayoutAndTableModel) {
    const auto layout = pigeon::ComputeWindowLayout(1000.0F, 600.0F, true, true, 210.0F);
    EXPECT_FLOAT_EQ(layout.menubar.h, 24.0F);
    EXPECT_FLOAT_EQ(layout.toolbar.y, 24.0F);
    EXPECT_FLOAT_EQ(layout.sidebar.w, 188.0F);
    EXPECT_FLOAT_EQ(layout.table.x, 188.0F);
    EXPECT_FLOAT_EQ(layout.table.w, 812.0F);
    EXPECT_FLOAT_EQ(layout.inspector.h, 210.0F);
    EXPECT_FLOAT_EQ(layout.statusbar.y, 576.0F);

    const auto hidden = pigeon::ComputeWindowLayout(1000.0F, 600.0F, false, false, 210.0F);
    EXPECT_FLOAT_EQ(hidden.sidebar.w, 0.0F);
    EXPECT_FLOAT_EQ(hidden.table.x, 0.0F);
    EXPECT_FLOAT_EQ(hidden.table.w, 1000.0F);
    EXPECT_FLOAT_EQ(hidden.inspector.h, 0.0F);

    const auto rows = pigeon::ComputeVisibleRows(100U, 28.0F, 56.0F, 140.0F);
    EXPECT_EQ(rows.first, 2U);
    EXPECT_EQ(rows.last_exclusive, 7U);
}

TEST(UiLayoutTest, UiStateAndIpcRoundTrip) {
    pigeon::UiState st{};
    st.has_window_rect = true;
    st.window_x = 120;
    st.window_y = 80;
    st.window_w = 1280;
    st.window_h = 760;
    st.split_bottom_height = 240.0F;
    st.sidebar_visible = false;

    const auto enc = pigeon::EncodeUiState(st);
    const auto dec = pigeon::DecodeUiState(enc);
    ASSERT_TRUE(dec.has_value());
    EXPECT_EQ(*dec, st);

    const std::vector<std::string> args{"C:\\a.txt", "C:\\folder\\b.png"};
    const auto ipc = pigeon::EncodeIpcArgs(args);
    EXPECT_EQ(pigeon::DecodeIpcArgs(ipc), args);

    const std::vector<std::string> cli{"--minimized", "C:\\a.txt", "--other", "C:\\a.txt",
                                       "D:\\docs"};
    const auto parsed = pigeon::ParseStartupArgs(cli);
    EXPECT_TRUE(parsed.start_minimized);
    ASSERT_EQ(parsed.send_paths.size(), 2U);
    EXPECT_EQ(parsed.send_paths[0], "C:\\a.txt");
    EXPECT_EQ(parsed.send_paths[1], "D:\\docs");
}

TEST(UiLayoutTest, ToastXmlEscapingAndActionParsing) {
    pigeon::ToastSpec spec{
        .tag = "req_42",
        .title = "Alice & Bob <Phone>",
        .body = "Send \"photo.png\" & 'notes.txt'",
        .launch_args = "show_request:42",
        .silent = true,
        .buttons =
            {
                pigeon::ToastButton{"Accept", "accept_tx:42"},
                pigeon::ToastButton{"Decline", "decline_tx:42"},
            },
    };
    const std::string xml = pigeon::BuildToastXml(spec);
    EXPECT_EQ(xml.find("<image"), std::string::npos);
    EXPECT_NE(xml.find("Alice &amp; Bob &lt;Phone&gt;"), std::string::npos);
    EXPECT_NE(xml.find("&quot;photo.png&quot; &amp; &apos;notes.txt&apos;"), std::string::npos);
    EXPECT_NE(xml.find("<action content=\"Accept\" arguments=\"accept_tx:42\""),
              std::string::npos);
    EXPECT_NE(xml.find("<audio silent=\"true\"/>"), std::string::npos);

    const auto ok = pigeon::ParseToastArguments("accept_tx:42");
    ASSERT_TRUE(ok.has_value());
    EXPECT_EQ(ok->verb, "accept_tx");
    EXPECT_EQ(ok->id, 42ULL);

    EXPECT_FALSE(pigeon::ParseToastArguments("").has_value());
    EXPECT_FALSE(pigeon::ParseToastArguments(":42").has_value());
    EXPECT_FALSE(pigeon::ParseToastArguments("accept_tx:").has_value());
    EXPECT_FALSE(pigeon::ParseToastArguments("accept_tx:abc").has_value());
}

} // namespace

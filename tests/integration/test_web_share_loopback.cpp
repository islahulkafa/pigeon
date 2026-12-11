#include <gtest/gtest.h>

#include "platform/file.hpp"
#include "web/web_share_server.hpp"

#include <chrono>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace {

struct TempDir {
    std::filesystem::path path;
    explicit TempDir(const std::string& name) {
        path = std::filesystem::temp_directory_path() / ("pigeon_ws_test_" + name);
        std::filesystem::remove_all(path);
        std::filesystem::create_directories(path);
    }
    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

std::string HttpExchange(std::uint16_t port, std::string_view req) {
    auto sock = pigeon::NativeSocket::CreateTcp(false);
    EXPECT_TRUE(sock.has_value());
    auto conn = sock->Connect(pigeon::Endpoint{pigeon::IpAddress::LoopbackV4(), port});
    EXPECT_TRUE(conn.has_value());
    (void)sock->SetRecvTimeout(std::chrono::seconds(5));

    std::size_t sent = 0;
    while (sent < req.size()) {
        auto w = sock->Send(std::span<const std::byte>(
            reinterpret_cast<const std::byte*>(req.data() + sent), req.size() - sent));
        EXPECT_TRUE(w.has_value());
        sent += w->bytes;
    }

    std::string resp;
    std::array<std::byte, 4096> buf{};
    while (true) {
        auto r = sock->Recv(buf);
        if (!r || r->closed || r->bytes == 0U) {
            break;
        }
        resp.append(reinterpret_cast<const char*>(buf.data()), r->bytes);
    }
    return resp;
}

TEST(WebShareLoopbackTest, SendRangeZipAndPinAuthWork) {
    TempDir src_dir("send");
    const auto f1 = src_dir.path / "alpha.txt";
    const auto f2 = src_dir.path / "beta.bin";
    {
        auto nf = pigeon::NativeFile::CreateTruncated(f1, true);
        ASSERT_TRUE(nf.has_value());
        const std::string s = "0123456789ABCDEF";
        ASSERT_TRUE(nf->WriteAt(0, std::as_bytes(std::span<const char>(s))).has_value());
    }
    {
        auto nf = pigeon::NativeFile::CreateTruncated(f2, true);
        ASSERT_TRUE(nf.has_value());
        const std::string s = "XYZ";
        ASSERT_TRUE(nf->WriteAt(0, std::as_bytes(std::span<const char>(s))).has_value());
    }

    pigeon::WebShareConfig cfg;
    cfg.mode = pigeon::WebShareMode::Send;
    cfg.device_name = "WinTest";
    cfg.require_pin = true;
    cfg.loopback_only = true;
    cfg.items.push_back(pigeon::WebShareItem{
        .relative_path = "alpha.txt",
        .size = 16,
        .source = std::make_unique<pigeon::PathFileSource>(*pigeon::PathFileSource::Open(f1)),
    });
    cfg.items.push_back(pigeon::WebShareItem{
        .relative_path = "beta.bin",
        .size = 3,
        .source = std::make_unique<pigeon::PathFileSource>(*pigeon::PathFileSource::Open(f2)),
    });

    pigeon::WebShareServer srv;
    ASSERT_TRUE(srv.Start(std::move(cfg)).has_value());
    const auto st = srv.Status();
    ASSERT_TRUE(st.running);
    ASSERT_EQ(st.pin.size(), 4U);

    // Wrong token -> 404
    const std::string bad_tok =
        HttpExchange(st.port, "GET /wrongtoken/ HTTP/1.1\r\nHost: localhost\r\n\r\n");
    EXPECT_NE(bad_tok.find("404 Not Found"), std::string::npos);

    // Unauthenticated file fetch -> 401
    const std::string unauth = HttpExchange(
        st.port, "GET /" + st.token + "/file/0 HTTP/1.1\r\nHost: localhost\r\n\r\n");
    EXPECT_NE(unauth.find("401 Unauthorized"), std::string::npos);

    // Authenticate with PIN
    const std::string pin_body = "pin=" + st.pin;
    const std::string auth_resp = HttpExchange(
        st.port, "POST /" + st.token + "/auth HTTP/1.1\r\nHost: localhost\r\nContent-Length: " +
                     std::to_string(pin_body.size()) + "\r\n\r\n" + pin_body);
    EXPECT_NE(auth_resp.find("303 See Other"), std::string::npos);
    const std::size_t ck_pos = auth_resp.find("pigeon_ws=");
    ASSERT_NE(ck_pos, std::string::npos);
    const std::size_t ck_end = auth_resp.find(';', ck_pos);
    const std::string cookie = auth_resp.substr(ck_pos, ck_end - ck_pos);

    // Range request on file 0
    const std::string range_resp = HttpExchange(
        st.port, "GET /" + st.token + "/file/0 HTTP/1.1\r\nHost: localhost\r\nRange: bytes=4-9\r\nCookie: " +
                     cookie + "\r\n\r\n");
    EXPECT_NE(range_resp.find("206 Partial Content"), std::string::npos);
    EXPECT_NE(range_resp.find("456789"), std::string::npos);

    // Streaming ZIP download
    const std::string zip_resp = HttpExchange(
        st.port, "GET /" + st.token + "/download-all.zip HTTP/1.1\r\nHost: localhost\r\nCookie: " +
                     cookie + "\r\n\r\n");
    EXPECT_NE(zip_resp.find("200 OK"), std::string::npos);
    EXPECT_NE(zip_resp.find("alpha.txt"), std::string::npos);
    EXPECT_NE(zip_resp.find("beta.bin"), std::string::npos);
    srv.Stop();
}

TEST(WebShareLoopbackTest, ReceiveUploadWritesAndSanitizesFilename) {
    TempDir dst_dir("recv");
    pigeon::WebShareConfig cfg;
    cfg.mode = pigeon::WebShareMode::Receive;
    cfg.device_name = "WinRecv";
    cfg.download_dir = dst_dir.path;
    cfg.loopback_only = true;

    pigeon::WebShareServer srv;
    ASSERT_TRUE(srv.Start(std::move(cfg)).has_value());
    const auto st = srv.Status();

    const std::string payload = "hello browser upload!";
    const std::string resp = HttpExchange(
        st.port, "POST /" + st.token +
                     "/upload?name=..%2F..%2Fgreeting.txt HTTP/1.1\r\nHost: localhost\r\nContent-Length: " +
                     std::to_string(payload.size()) + "\r\n\r\n" + payload);
    EXPECT_NE(resp.find("200 OK"), std::string::npos);
    EXPECT_TRUE(std::filesystem::exists(dst_dir.path / "greeting.txt"));
    EXPECT_EQ(std::filesystem::file_size(dst_dir.path / "greeting.txt"), payload.size());
    EXPECT_EQ(srv.Status().files_received, 1U);
    srv.Stop();
}

TEST(WebShareLoopbackTest, OnlineSecurityHeadersAndUploadCapEnforced) {
    TempDir dst_dir("online_cap");
    pigeon::WebShareConfig cfg;
    cfg.mode = pigeon::WebShareMode::Receive;
    cfg.device_name = "OnlineWin";
    cfg.download_dir = dst_dir.path;
    cfg.require_pin = true;
    cfg.loopback_only = true;
    cfg.max_upload_bytes = 1024U;

    pigeon::WebShareServer srv;
    ASSERT_TRUE(srv.Start(std::move(cfg)).has_value());
    const auto st = srv.Status();

    const std::string page_resp = HttpExchange(
        st.port, "GET /" + st.token + "/ HTTP/1.1\r\nHost: localhost\r\n\r\n");
    EXPECT_NE(page_resp.find("X-Content-Type-Options: nosniff"), std::string::npos);
    EXPECT_NE(page_resp.find("Referrer-Policy: no-referrer"), std::string::npos);
    EXPECT_NE(page_resp.find("X-Robots-Tag: noindex, nofollow"), std::string::npos);
    EXPECT_NE(page_resp.find("X-Frame-Options: DENY"), std::string::npos);
    EXPECT_NE(page_resp.find("Content-Security-Policy:"), std::string::npos);

    const std::string pin_body = "pin=" + st.pin;
    const std::string auth_resp = HttpExchange(
        st.port,
        "POST /" + st.token +
            "/auth HTTP/1.1\r\nHost: localhost\r\nX-Forwarded-Proto: https\r\nContent-Length: " +
            std::to_string(pin_body.size()) + "\r\n\r\n" + pin_body);
    EXPECT_NE(auth_resp.find("303 See Other"), std::string::npos);
    EXPECT_NE(auth_resp.find("; Secure"), std::string::npos);

    const std::size_t ck_pos = auth_resp.find("pigeon_ws=");
    ASSERT_NE(ck_pos, std::string::npos);
    const std::size_t ck_end = auth_resp.find(';', ck_pos);
    const std::string cookie = auth_resp.substr(ck_pos, ck_end - ck_pos);

    const std::string too_big_resp = HttpExchange(
        st.port, "POST /" + st.token +
                     "/upload?name=huge.bin HTTP/1.1\r\nHost: localhost\r\nCookie: " + cookie +
                     "\r\nContent-Length: 2048\r\n\r\n");
    EXPECT_NE(too_big_resp.find("413 Payload Too Large"), std::string::npos);
    EXPECT_FALSE(std::filesystem::exists(dst_dir.path / "huge.bin"));
    srv.Stop();
}

} // namespace

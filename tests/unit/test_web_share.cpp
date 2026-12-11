#include <gtest/gtest.h>

#include "transfer/file_source.hpp"
#include "web/cloudflare_tunnel.hpp"
#include "web/http_codec.hpp"
#include "web/web_share_server.hpp"
#include "web/zip_stream.hpp"

#include <atomic>
#include <cstring>
#include <string>
#include <vector>

namespace {

class MemSource final : public pigeon::FileSource {
public:
    explicit MemSource(std::string data) : data_(std::move(data)) {}
    [[nodiscard]] std::uint64_t Size() const noexcept override { return data_.size(); }
    [[nodiscard]] pigeon::Result<std::size_t> Read(std::uint64_t offset,
                                                   std::span<std::byte> out) override {
        if (offset >= data_.size()) {
            return std::size_t{0};
        }
        const std::size_t take = std::min<std::size_t>(out.size(), data_.size() - offset);
        std::memcpy(out.data(), data_.data() + offset, take);
        return take;
    }

private:
    std::string data_;
};

TEST(WebShareUnitTest, HttpCodecParsesRequestRangeAndCookies) {
    const std::string raw =
        "POST /tok/upload?name=hello%20world.txt HTTP/1.1\r\n"
        "Host: 127.0.0.1:8080\r\n"
        "Content-Length: 1234\r\n"
        "Range: bytes=10-19\r\n"
        "Cookie: foo=bar; pigeon_ws=secret123\r\n\r\n";

    const auto head = pigeon::ParseHttpRequestHead(raw);
    ASSERT_TRUE(head.has_value());
    EXPECT_EQ(head->method, "POST");
    EXPECT_EQ(head->path, "/tok/upload");
    EXPECT_EQ(head->query, "name=hello%20world.txt");
    ASSERT_TRUE(head->content_length.has_value());
    EXPECT_EQ(*head->content_length, 1234ULL);
    EXPECT_EQ(pigeon::PercentDecode(pigeon::QueryParam(head->query, "name")), "hello world.txt");
    EXPECT_EQ(pigeon::ExtractCookieValue(head->Header("cookie"), "pigeon_ws"), "secret123");

    const auto r1 = pigeon::ParseHttpByteRange("bytes=10-19", 100);
    ASSERT_TRUE(r1.has_value());
    EXPECT_EQ(r1->start, 10ULL);
    EXPECT_EQ(r1->end, 19ULL);

    const auto r2 = pigeon::ParseHttpByteRange("bytes=-25", 100);
    ASSERT_TRUE(r2.has_value());
    EXPECT_EQ(r2->start, 75ULL);
    EXPECT_EQ(r2->end, 99ULL);

    EXPECT_FALSE(pigeon::ParseHttpByteRange("bytes=200-300", 100).has_value());
    EXPECT_EQ(pigeon::HtmlEscape("<a&\"'>"), "&lt;a&amp;&quot;&#39;&gt;");
}

TEST(WebShareUnitTest, StoreZipStreamProducesValidHeadersAndEocd) {
    MemSource f1("hello");
    MemSource f2("world!");
    const std::vector<pigeon::ZipEntryInput> entries{
        {.archive_path = "a.txt", .source = &f1},
        {.archive_path = "sub/b.txt", .source = &f2},
    };
    std::vector<std::uint8_t> zip;
    std::atomic<bool> cancel{false};
    auto res = pigeon::StreamStoreZip(
        entries,
        [&](std::span<const std::uint8_t> chunk) -> pigeon::Result<void> {
            zip.insert(zip.end(), chunk.begin(), chunk.end());
            return {};
        },
        cancel);
    ASSERT_TRUE(res.has_value());
    ASSERT_GE(zip.size(), 22U);
    // Local file header signature PK\x03\x04
    EXPECT_EQ(zip[0], 0x50U);
    EXPECT_EQ(zip[1], 0x4BU);
    EXPECT_EQ(zip[2], 0x03U);
    EXPECT_EQ(zip[3], 0x04U);
    // EOCD signature PK\x05\x06 at end
    const std::size_t eocd = zip.size() - 22U;
    EXPECT_EQ(zip[eocd], 0x50U);
    EXPECT_EQ(zip[eocd + 1U], 0x4BU);
    EXPECT_EQ(zip[eocd + 2U], 0x05U);
    EXPECT_EQ(zip[eocd + 3U], 0x06U);
    EXPECT_EQ(zip[eocd + 8U], 2U); // total entries
}

TEST(WebShareUnitTest, ExtractTryCloudflareUrlParsesValidAndRejectsMalformed) {
    EXPECT_EQ(pigeon::ExtractTryCloudflareUrl(
                  "2026-12-11 INF |  https://quiet-river-42.trycloudflare.com  |"),
              "https://quiet-river-42.trycloudflare.com");
    EXPECT_EQ(pigeon::ExtractTryCloudflareUrl("https://abc123.trycloudflare.com\r"),
              "https://abc123.trycloudflare.com");
    EXPECT_FALSE(pigeon::ExtractTryCloudflareUrl("http://abc.trycloudflare.com").has_value());
    EXPECT_FALSE(pigeon::ExtractTryCloudflareUrl("https://evil.com/trycloudflare.com").has_value());
    EXPECT_FALSE(
        pigeon::ExtractTryCloudflareUrl("https://abc.trycloudflare.com/extra").has_value());
    EXPECT_FALSE(
        pigeon::ExtractTryCloudflareUrl("https://a.b.trycloudflare.com").has_value());
    EXPECT_FALSE(pigeon::ExtractTryCloudflareUrl("https://-bad.trycloudflare.com").has_value());
}

TEST(WebShareUnitTest, BuildPublicUrlNormalizesTrailingSlash) {
    pigeon::WebShareConfig cfg;
    cfg.mode = pigeon::WebShareMode::Receive;
    cfg.device_name = "Test";
    cfg.loopback_only = true;
    pigeon::WebShareServer srv;
    ASSERT_TRUE(srv.Start(std::move(cfg)).has_value());
    const auto st = srv.Status();
    EXPECT_EQ(srv.BuildPublicUrl("https://my-slug.trycloudflare.com"),
              "https://my-slug.trycloudflare.com/" + st.token + "/");
    EXPECT_EQ(srv.BuildPublicUrl("https://my-slug.trycloudflare.com/"),
              "https://my-slug.trycloudflare.com/" + st.token + "/");
    srv.Stop();
}

} // namespace

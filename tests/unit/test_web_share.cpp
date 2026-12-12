#include <gtest/gtest.h>

#include "transfer/file_source.hpp"
#include "web/cloudflare_tunnel.hpp"
#include "web/http_codec.hpp"
#include "web/web_share_server.hpp"
#include "web/zip_stream.hpp"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <sys/stat.h>
#endif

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

#if defined(__linux__) && !defined(__ANDROID__)
class ScopedEnvVar {
public:
    ScopedEnvVar(const char* name, std::optional<std::string> value) : name_(name) {
        if (const char* cur = std::getenv(name_)) {
            had_prev_ = true;
            prev_ = cur;
        }
        if (value.has_value()) {
            ::setenv(name_, value->c_str(), 1);
        } else {
            ::unsetenv(name_);
        }
    }
    ~ScopedEnvVar() {
        if (had_prev_) {
            ::setenv(name_, prev_.c_str(), 1);
        } else {
            ::unsetenv(name_);
        }
    }

private:
    const char* name_;
    bool had_prev_{false};
    std::string prev_;
};

TEST(WebShareUnitTest, FindBinarySearchesPathAndManagedDir) {
    const auto root = std::filesystem::temp_directory_path() / "pigeon_test_cf_find";
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    const auto bin_dir = root / "bin";
    const auto data_dir = root / "data";
    std::filesystem::create_directories(bin_dir);
    std::filesystem::create_directories(data_dir);

    ScopedEnvVar env_path("PATH", bin_dir.string());
    EXPECT_FALSE(pigeon::CloudflareTunnel::FindBinary(data_dir).has_value());

    const auto path_bin = bin_dir / "cloudflared";
    {
        std::ofstream ofs(path_bin);
        ofs << "#!/bin/sh\nexit 0\n";
    }
    ASSERT_EQ(::chmod(path_bin.c_str(), 0644), 0);
    EXPECT_FALSE(pigeon::CloudflareTunnel::FindBinary(data_dir).has_value());

    ASSERT_EQ(::chmod(path_bin.c_str(), 0755), 0);
    EXPECT_EQ(pigeon::CloudflareTunnel::FindBinary(data_dir), path_bin);

    std::filesystem::remove(path_bin, ec);
    const auto managed = pigeon::CloudflareTunnel::ManagedBinaryPath(data_dir);
    std::filesystem::create_directories(managed.parent_path());
    {
        std::ofstream ofs(managed);
        ofs << "#!/bin/sh\nexit 0\n";
    }
    ASSERT_EQ(::chmod(managed.c_str(), 0755), 0);
    EXPECT_EQ(pigeon::CloudflareTunnel::FindBinary(data_dir), managed);

    std::filesystem::remove_all(root, ec);
}

TEST(WebShareUnitTest, CloudflareTunnelStartsReadsUrlAndStopsCleanly) {
    const auto root = std::filesystem::temp_directory_path() / "pigeon_test_cf_run";
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    const auto bin_dir = root / "bin";
    const auto data_dir = root / "data";
    std::filesystem::create_directories(bin_dir);
    std::filesystem::create_directories(data_dir);

    const auto fake_bin = bin_dir / "cloudflared";
    {
        std::ofstream ofs(fake_bin);
        ofs << "#!/bin/sh\n"
            << "echo \"2026-12-12 INF |  https://pigeon-test-42.trycloudflare.com  |\" >&2\n"
            << "sleep 30\n";
    }
    ASSERT_EQ(::chmod(fake_bin.c_str(), 0755), 0);

    ScopedEnvVar env_path("PATH", bin_dir.string());
    pigeon::CloudflareTunnel tunnel;
    tunnel.Start(18080, data_dir, {});

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    pigeon::TunnelStatus st{};
    while (std::chrono::steady_clock::now() < deadline) {
        st = tunnel.Status();
        if (st.state == pigeon::TunnelState::Ready || st.state == pigeon::TunnelState::Error) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    EXPECT_EQ(st.state, pigeon::TunnelState::Ready) << st.error_message;
    EXPECT_EQ(st.public_origin, "https://pigeon-test-42.trycloudflare.com");

    const auto stop_t0 = std::chrono::steady_clock::now();
    tunnel.Stop();
    const auto stop_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                             std::chrono::steady_clock::now() - stop_t0)
                             .count();
    EXPECT_LT(stop_ms, 1500);
    EXPECT_EQ(tunnel.Status().state, pigeon::TunnelState::Stopped);

    std::filesystem::remove_all(root, ec);
}
#endif

} // namespace

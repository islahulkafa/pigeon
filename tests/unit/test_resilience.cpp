#include <gtest/gtest.h>

#include "crypto/sha256.hpp"
#include "session/pending_queue_store.hpp"
#include "session/settings.hpp"
#include "transfer/file_sink.hpp"
#include "transfer/rate_limiter.hpp"
#include "transfer/resume_store.hpp"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <thread>
#include <vector>

namespace pigeon {
namespace {

class TempDirGuard {
public:
    explicit TempDirGuard(std::string_view suffix) {
        path_ = std::filesystem::temp_directory_path() /
                ("pigeon_resilience_unit_" + std::string(suffix));
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
        std::filesystem::create_directories(path_, ec);
    }
    ~TempDirGuard() {
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
    }
    const std::filesystem::path& Path() const noexcept { return path_; }

private:
    std::filesystem::path path_;
};

TEST(ResilienceUnitTest, Sha256MidstateRoundTrip) {
    std::vector<std::uint8_t> data(200000U);
    for (std::size_t i = 0; i < data.size(); ++i) {
        data[i] = static_cast<std::uint8_t>((i * 37U) & 0xFFU);
    }

    const Sha256Digest full_expected = ComputeSha256(data);

    // Split at a non-64-byte-aligned offset
    const std::size_t split = 77777U;
    Sha256 part1;
    part1.Update(std::span<const std::uint8_t>(data.data(), split));
    const Sha256State saved = part1.SaveState();
    const Sha256Digest prefix_digest = part1.CurrentDigest();

    Sha256 expected_prefix;
    expected_prefix.Update(std::span<const std::uint8_t>(data.data(), split));
    EXPECT_EQ(prefix_digest, expected_prefix.Finalize());

    Sha256 part2;
    ASSERT_TRUE(part2.RestoreState(saved));
    part2.Update(std::span<const std::uint8_t>(data.data() + split, data.size() - split));
    EXPECT_EQ(part2.Finalize(), full_expected);
}

TEST(ResilienceUnitTest, BandwidthLimiterEnforcesRateAndLiveUpdate) {
    BandwidthLimiter limiter(512ULL * 1024ULL); // 512 KiB/s
    std::atomic<bool> cancel{false};

    // Sending 320 KiB with max_burst ~128 KiB should take > 250 ms
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 5; ++i) {
        limiter.Throttle(64U * 1024U, cancel);
    }
    const auto elapsed_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0)
            .count();
    EXPECT_GE(elapsed_ms, 200);

    // Cancel wakes Throttle immediately
    BandwidthLimiter slow(1024ULL); // 1 KiB/s
    std::atomic<bool> cancel_soon{false};
    std::jthread killer([&]() {
        std::this_thread::sleep_for(std::chrono::milliseconds(40));
        cancel_soon.store(true, std::memory_order_release);
    });
    const auto c0 = std::chrono::steady_clock::now();
    slow.Throttle(1024U * 1024U, cancel_soon);
    const auto cancel_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - c0)
            .count();
    EXPECT_LT(cancel_ms, 150);

    // Live SetLimitBytesPerSecond(0) disables throttling immediately
    slow.SetLimitBytesPerSecond(0ULL);
    const auto u0 = std::chrono::steady_clock::now();
    slow.Throttle(1024U * 1024U, cancel);
    const auto unlim_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - u0)
            .count();
    EXPECT_LT(unlim_ms, 50);
}

TEST(ResilienceUnitTest, ResumeStoresRoundTripAndValidation) {
    TempDirGuard dir("stores");

    // 1. Settings speed limits round-trip
    SessionSettings s = SessionSettings::Default();
    EXPECT_FALSE(s.clipboard_sync_enabled);
    s.send_speed_limit_bps = 10ULL * 1024ULL * 1024ULL;
    s.receive_speed_limit_bps = 5ULL * 1024ULL * 1024ULL;
    s.clipboard_sync_enabled = true;
    ASSERT_TRUE(SaveSettingsAtomic(dir.Path() / "settings.dat", s).has_value());
    auto loaded_s = LoadSettings(dir.Path() / "settings.dat");
    ASSERT_TRUE(loaded_s.has_value());
    EXPECT_EQ(loaded_s->send_speed_limit_bps, s.send_speed_limit_bps);
    EXPECT_EQ(loaded_s->receive_speed_limit_bps, s.receive_speed_limit_bps);
    EXPECT_TRUE(loaded_s->clipboard_sync_enabled);

    // 2. CompletedResumeStore detects missing/resized files
    const auto saved_file = dir.Path() / "done.bin";
    {
        std::ofstream ofs(saved_file, std::ios::binary);
        ofs << "hello world";
    }
    const Sha256Digest sha = ComputeSha256(
        std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>("hello world"), 11U));
    CompletedResumeStore comp(dir.Path() / "completed_resume.dat");
    comp.Record("key1", saved_file, 11U, sha);
    EXPECT_TRUE(comp.LookupValid("key1", 11U, true).has_value());

    // Delete file -> LookupValid must return nullopt
    std::error_code ec;
    std::filesystem::remove(saved_file, ec);
    EXPECT_FALSE(comp.LookupValid("key1", 11U, true).has_value());

    // 3. Partial checkpoint + InspectPartialCache + ClearPartialCache
    const auto dl_dir = dir.Path() / "dl";
    std::filesystem::create_directories(dl_dir / ".pigeon-partial", ec);
    {
        std::ofstream ofs(dl_dir / ".pigeon-partial" / "abc.part", std::ios::binary);
        ofs << "12345678";
    }
    Sha256 h;
    h.Update(std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>("12345678"), 8U));
    ASSERT_TRUE(SavePartialCheckpoint(dl_dir, "abc",
                                      PartialCheckpoint{
                                          .offset = 8U,
                                          .midstate = h.SaveState(),
                                          .prefix_sha256 = h.CurrentDigest(),
                                      })
                    .has_value());
    auto ckpt = LoadPartialCheckpoint(dl_dir, "abc");
    ASSERT_TRUE(ckpt.has_value());
    EXPECT_EQ(ckpt->offset, 8U);

    const auto stats = InspectPartialCache(dl_dir);
    EXPECT_EQ(stats.file_count, 1U);
    EXPECT_GT(stats.total_bytes, 8U);

    ClearPartialCache(dl_dir);
    const auto after_clear = InspectPartialCache(dl_dir);
    EXPECT_EQ(after_clear.file_count, 0U);
    EXPECT_EQ(after_clear.total_bytes, 0U);

    // 4. PendingQueueStore persists and prunes missing source paths
    const auto src_ok = dir.Path() / "src_ok.bin";
    {
        std::ofstream ofs(src_ok, std::ios::binary);
        ofs << "payload";
    }
    PendingQueueStore pq(dir.Path() / "pending_queue.dat");
    pq.Upsert(PersistedSendItem{
        .id = 42U,
        .peer_name = "Phone",
        .last_ip = "192.168.1.50",
        .last_port = 51515U,
        .source_paths = {src_ok},
        .file_count = 1U,
        .total_bytes = 7U,
    });
    PendingQueueStore pq_reloaded(dir.Path() / "pending_queue.dat");
    ASSERT_TRUE(pq_reloaded.Load().has_value());
    ASSERT_EQ(pq_reloaded.Items().size(), 1U);
    EXPECT_EQ(pq_reloaded.Items()[0].id, 42U);

    std::filesystem::remove(src_ok, ec);
    PendingQueueStore pq_pruned(dir.Path() / "pending_queue.dat");
    ASSERT_TRUE(pq_pruned.Load().has_value());
    EXPECT_TRUE(pq_pruned.Items().empty());
}

} // namespace
} // namespace pigeon

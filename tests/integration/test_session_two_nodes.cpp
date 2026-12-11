#include <gtest/gtest.h>

#include "session/session.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>

namespace {

struct TempDir {
    std::filesystem::path path;
    explicit TempDir(const std::string& name)
        : path(std::filesystem::temp_directory_path() / ("pigeon_sess_" + name)) {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
        std::filesystem::create_directories(path, ec);
    }
    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

void WriteFile(const std::filesystem::path& p, std::string_view text) {
    std::filesystem::create_directories(p.parent_path());
    std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
    ofs.write(text.data(), static_cast<std::streamsize>(text.size()));
}

std::string ReadFile(const std::filesystem::path& p) {
    std::ifstream ifs(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
}

template <typename Pred> bool WaitUntil(Pred pred, std::chrono::milliseconds timeout) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        if (pred()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
    }
    return pred();
}

TEST(SessionTwoNodesTest, SendAcceptPairThenAutoAccept) {
    TempDir a_dir("node_a");
    TempDir b_dir("node_b");
    TempDir src_dir("src_files");

    WriteFile(src_dir.path / "pkg" / "one.txt", "first payload");
    WriteFile(src_dir.path / "pkg" / "nested" / "two.txt", "second payload");
    WriteFile(src_dir.path / "auto.txt", "auto accepted payload");

    pigeon::SessionSettings sa;
    sa.device_name = "NodeA";
    sa.data_dir = a_dir.path / "data";
    sa.download_dir = a_dir.path / "downloads";
    sa.discovery_port = 47891;
    sa.loopback_only = true;

    pigeon::SessionSettings sb;
    sb.device_name = "NodeB";
    sb.data_dir = b_dir.path / "data";
    sb.download_dir = b_dir.path / "downloads";
    sb.discovery_port = 47891;
    sb.loopback_only = true;

    pigeon::Session node_a;
    pigeon::Session node_b;
    ASSERT_TRUE(node_a.Start(sa).has_value());
    ASSERT_TRUE(node_b.Start(sb).has_value());

    const auto b_port = node_b.Snapshot()->tcp_port;
    const auto b_fp = node_b.Snapshot()->self_fingerprint;
    const pigeon::Endpoint b_ep{pigeon::IpAddress::LoopbackV4(), b_port};

    // 1. Send folder from A -> B (untrusted -> prompt fires on B)
    auto tx1 = node_a.SendFiles(b_ep, b_fp, "NodeB", {src_dir.path / "pkg"});
    ASSERT_TRUE(tx1.has_value()) << tx1.error().ToString();

    std::uint64_t pending_id = 0;
    ASSERT_TRUE(WaitUntil(
        [&]() {
            const auto snap = node_b.Snapshot();
            for (const auto& r : snap->pending_requests) {
                if (!r.is_pair_request) {
                    pending_id = r.request_id;
                    return true;
                }
            }
            return false;
        },
        std::chrono::seconds(5)));

    node_b.RespondTransfer(pending_id, pigeon::ReceiveDecision::Accept());

    ASSERT_TRUE(WaitUntil(
        [&]() {
            const auto snap = node_a.Snapshot();
            for (const auto& t : snap->transfers) {
                if (t.id == *tx1 && t.status == pigeon::TransferStatus::Completed) {
                    return true;
                }
            }
            return false;
        },
        std::chrono::seconds(5)));

    EXPECT_EQ(ReadFile(sb.download_dir / "pkg" / "one.txt"), "first payload");
    EXPECT_EQ(ReadFile(sb.download_dir / "pkg" / "nested" / "two.txt"), "second payload");

    // 2. Pair A and B with matching 6-digit codes
    auto pair_id_a = node_a.RequestPair(b_ep, "NodeB");
    ASSERT_TRUE(pair_id_a.has_value());

    std::string code_a;
    std::string code_b;
    std::uint64_t pair_id_b = 0;
    ASSERT_TRUE(WaitUntil(
        [&]() {
            for (const auto& r : node_a.Snapshot()->pending_requests) {
                if (r.is_pair_request) {
                    code_a = r.pairing_code;
                }
            }
            for (const auto& r : node_b.Snapshot()->pending_requests) {
                if (r.is_pair_request) {
                    code_b = r.pairing_code;
                    pair_id_b = r.request_id;
                }
            }
            return !code_a.empty() && !code_b.empty();
        },
        std::chrono::seconds(5)));

    EXPECT_EQ(code_a.size(), 6U);
    EXPECT_EQ(code_a, code_b);

    node_a.RespondPair(*pair_id_a, true);
    node_b.RespondPair(pair_id_b, true);

    ASSERT_TRUE(WaitUntil(
        [&]() {
            return !node_a.Snapshot()->trusted_devices.empty() &&
                   !node_b.Snapshot()->trusted_devices.empty();
        },
        std::chrono::seconds(5)));

    // 3. Second transfer auto-accepts with zero prompt on B
    auto tx2 = node_a.SendFiles(b_ep, b_fp, "NodeB", {src_dir.path / "auto.txt"});
    ASSERT_TRUE(tx2.has_value());

    ASSERT_TRUE(WaitUntil(
        [&]() {
            for (const auto& t : node_a.Snapshot()->transfers) {
                if (t.id == *tx2 && t.status == pigeon::TransferStatus::Completed) {
                    return true;
                }
            }
            return false;
        },
        std::chrono::seconds(5)));

    EXPECT_EQ(ReadFile(sb.download_dir / "auto.txt"), "auto accepted payload");
    EXPECT_TRUE(node_b.Snapshot()->pending_requests.empty());

    node_a.Stop();
    node_b.Stop();
}

TEST(SessionTwoNodesTest, SendTextPromptThenPairedAutoCopyAndHistoryReload) {
    TempDir a_dir("text_a");
    TempDir b_dir("text_b");

    pigeon::SessionSettings sa;
    sa.device_name = "NodeA";
    sa.data_dir = a_dir.path / "data";
    sa.download_dir = a_dir.path / "downloads";
    sa.discovery_port = 47892;
    sa.loopback_only = true;

    pigeon::SessionSettings sb;
    sb.device_name = "NodeB";
    sb.data_dir = b_dir.path / "data";
    sb.download_dir = b_dir.path / "downloads";
    sb.discovery_port = 47892;
    sb.loopback_only = true;

    pigeon::Session node_a;
    pigeon::Session node_b;
    ASSERT_TRUE(node_a.Start(sa).has_value());
    ASSERT_TRUE(node_b.Start(sb).has_value());

    const auto b_port = node_b.Snapshot()->tcp_port;
    const auto b_fp = node_b.Snapshot()->self_fingerprint;
    const pigeon::Endpoint b_ep{pigeon::IpAddress::LoopbackV4(), b_port};

    // Untrusted text offer -> prompts on B
    auto tx1 = node_a.SendText(b_ep, b_fp, "NodeB", "https://example.com/pigeon");
    ASSERT_TRUE(tx1.has_value()) << tx1.error().ToString();

    std::uint64_t text_req_id = 0;
    ASSERT_TRUE(WaitUntil(
        [&]() {
            for (const auto& r : node_b.Snapshot()->pending_requests) {
                if (r.is_text_request) {
                    EXPECT_EQ(r.text_content, "https://example.com/pigeon");
                    text_req_id = r.request_id;
                    return true;
                }
            }
            return false;
        },
        std::chrono::seconds(5)));

    node_b.RespondTransfer(text_req_id, pigeon::ReceiveDecision::Accept());
    ASSERT_TRUE(WaitUntil(
        [&]() {
            for (const auto& t : node_a.Snapshot()->transfers) {
                if (t.id == *tx1 && t.status == pigeon::TransferStatus::Completed) {
                    return true;
                }
            }
            return false;
        },
        std::chrono::seconds(5)));

    // Pair A and B
    auto pair_a = node_a.RequestPair(b_ep, "NodeB");
    ASSERT_TRUE(pair_a.has_value());
    std::uint64_t pair_b = 0;
    ASSERT_TRUE(WaitUntil(
        [&]() {
            for (const auto& r : node_b.Snapshot()->pending_requests) {
                if (r.is_pair_request) {
                    pair_b = r.request_id;
                    return true;
                }
            }
            return false;
        },
        std::chrono::seconds(5)));
    node_a.RespondPair(*pair_a, true);
    node_b.RespondPair(pair_b, true);
    ASSERT_TRUE(WaitUntil([&]() { return !node_b.Snapshot()->trusted_devices.empty(); },
                          std::chrono::seconds(5)));

    // Paired text offer -> auto-accepted + auto_copy_seq incremented
    auto tx2 = node_a.SendText(b_ep, b_fp, "NodeB", "paired clipboard payload");
    ASSERT_TRUE(tx2.has_value());
    ASSERT_TRUE(WaitUntil(
        [&]() {
            const auto snap = node_b.Snapshot();
            return snap->auto_copy_seq >= 1U &&
                   snap->auto_copy_text == "paired clipboard payload";
        },
        std::chrono::seconds(5)));

    node_a.Stop();
    node_b.Stop();

    // Verify PGH2 history persistence on B across reload
    pigeon::HistoryStore reloaded(sb.data_dir / "history.dat");
    ASSERT_TRUE(reloaded.Load().has_value());
    ASSERT_GE(reloaded.Entries().size(), 2U);
    EXPECT_TRUE(reloaded.Entries().front().is_text);
    EXPECT_EQ(reloaded.Entries().front().text_content, "paired clipboard payload");
}

TEST(SessionTwoNodesTest, TrustedClipboardSyncSilentAndLoopSuppressed) {
    TempDir a_dir("clip_a");
    TempDir b_dir("clip_b");

    pigeon::SessionSettings sa;
    sa.device_name = "NodeA";
    sa.data_dir = a_dir.path / "data";
    sa.download_dir = a_dir.path / "downloads";
    sa.discovery_port = 0;
    sa.loopback_only = true;

    pigeon::SessionSettings sb;
    sb.device_name = "NodeB";
    sb.data_dir = b_dir.path / "data";
    sb.download_dir = b_dir.path / "downloads";
    sb.discovery_port = 0;
    sb.loopback_only = true;

    pigeon::Session node_a;
    pigeon::Session node_b;
    ASSERT_TRUE(node_a.Start(sa).has_value());
    ASSERT_TRUE(node_b.Start(sb).has_value());

    const auto b_fp = node_b.Identity().fingerprint;
    const pigeon::Endpoint b_ep{pigeon::IpAddress::LoopbackV4(), node_b.Snapshot()->tcp_port};
    ASSERT_TRUE(node_a.AddPeerByIp("127.0.0.1", b_ep.port, "NodeB", b_fp).has_value());

    // Pair A and B
    auto pair_a = node_a.RequestPair(b_ep, "NodeB", b_fp);
    ASSERT_TRUE(pair_a.has_value());
    std::uint64_t pair_b = 0;
    ASSERT_TRUE(WaitUntil(
        [&]() {
            for (const auto& r : node_b.Snapshot()->pending_requests) {
                if (r.is_pair_request) {
                    pair_b = r.request_id;
                    return true;
                }
            }
            return false;
        },
        std::chrono::seconds(5)));
    node_a.RespondPair(*pair_a, true);
    node_b.RespondPair(pair_b, true);
    ASSERT_TRUE(WaitUntil([&]() { return !node_b.Snapshot()->trusted_devices.empty(); },
                          std::chrono::seconds(5)));

    // Enable clipboard sync on both
    auto sa_on = node_a.Settings();
    sa_on.clipboard_sync_enabled = true;
    ASSERT_TRUE(node_a.UpdateSettings(sa_on).has_value());
    auto sb_on = node_b.Settings();
    sb_on.clipboard_sync_enabled = true;
    ASSERT_TRUE(node_b.UpdateSettings(sb_on).has_value());

    EXPECT_EQ(node_a.BroadcastClipboard("sync-text-123"), 1U);
    ASSERT_TRUE(WaitUntil(
        [&]() {
            const auto snap = node_b.Snapshot();
            return snap->clipboard_sync_seq == 1U &&
                   snap->clipboard_sync_text == "sync-text-123";
        },
        std::chrono::seconds(5)));

    // Silent: zero transfers or history added
    EXPECT_TRUE(node_b.Snapshot()->transfers.empty());
    EXPECT_TRUE(node_b.Snapshot()->history.empty());

    // Loop prevention: B broadcasting the exact same received text returns 0
    EXPECT_EQ(node_b.BroadcastClipboard("sync-text-123"), 0U);

    node_a.Stop();
    node_b.Stop();
}

TEST(SessionTwoNodesTest, MultiPeerSendFanoutCompletesAllPeers) {
    TempDir root("multi_peer");
    pigeon::SessionSettings sa;
    sa.device_name = "Sender";
    sa.data_dir = root.path / "a_data";
    sa.download_dir = root.path / "a_dl";
    sa.discovery_port = 0;
    sa.loopback_only = true;

    pigeon::SessionSettings sb;
    sb.device_name = "RecvB";
    sb.data_dir = root.path / "b_data";
    sb.download_dir = root.path / "b_dl";
    sb.discovery_port = 0;
    sb.loopback_only = true;

    pigeon::SessionSettings sc;
    sc.device_name = "RecvC";
    sc.data_dir = root.path / "c_data";
    sc.download_dir = root.path / "c_dl";
    sc.discovery_port = 0;
    sc.loopback_only = true;

    const auto payload_path = root.path / "shared.txt";
    {
        std::ofstream ofs(payload_path, std::ios::binary);
        ofs << "multi-peer-payload";
    }

    pigeon::Session node_a;
    pigeon::Session node_b;
    pigeon::Session node_c;
    ASSERT_TRUE(node_a.Start(sa).has_value());
    ASSERT_TRUE(node_b.Start(sb).has_value());
    ASSERT_TRUE(node_c.Start(sc).has_value());

    const auto b_snap = node_b.Snapshot();
    const auto c_snap = node_c.Snapshot();
    const std::vector<pigeon::PeerSnapshot> targets{
        pigeon::PeerSnapshot{
            .fingerprint = b_snap->self_fingerprint,
            .device_name = "RecvB",
            .endpoint = pigeon::Endpoint{pigeon::IpAddress::LoopbackV4(), b_snap->tcp_port},
        },
        pigeon::PeerSnapshot{
            .fingerprint = c_snap->self_fingerprint,
            .device_name = "RecvC",
            .endpoint = pigeon::Endpoint{pigeon::IpAddress::LoopbackV4(), c_snap->tcp_port},
        },
    };

    const auto ids = node_a.SendFilesToPeers(targets, {payload_path});
    ASSERT_EQ(ids.size(), 2U);

    // Accept on both B and C
    std::atomic<bool> accepted_b{false};
    std::atomic<bool> accepted_c{false};
    ASSERT_TRUE(WaitUntil(
        [&]() {
            if (!accepted_b.load()) {
                for (const auto& r : node_b.Snapshot()->pending_requests) {
                    node_b.RespondTransfer(r.request_id, pigeon::ReceiveDecision::Accept());
                    accepted_b.store(true);
                }
            }
            if (!accepted_c.load()) {
                for (const auto& r : node_c.Snapshot()->pending_requests) {
                    node_c.RespondTransfer(r.request_id, pigeon::ReceiveDecision::Accept());
                    accepted_c.store(true);
                }
            }
            const auto sb_now = node_b.Snapshot();
            const auto sc_now = node_c.Snapshot();
            const bool b_done = !sb_now->transfers.empty() &&
                                sb_now->transfers[0].status == pigeon::TransferStatus::Completed;
            const bool c_done = !sc_now->transfers.empty() &&
                                sc_now->transfers[0].status == pigeon::TransferStatus::Completed;
            return b_done && c_done;
        },
        std::chrono::seconds(10)));

    EXPECT_TRUE(std::filesystem::exists(sb.download_dir / "shared.txt"));
    EXPECT_TRUE(std::filesystem::exists(sc.download_dir / "shared.txt"));

    node_a.Stop();
    node_b.Stop();
    node_c.Stop();
}

} // namespace

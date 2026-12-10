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

} // namespace

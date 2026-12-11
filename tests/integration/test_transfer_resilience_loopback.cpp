#include <gtest/gtest.h>

#include "crypto/sha256.hpp"
#include "session/session.hpp"
#include "transfer/file_sink.hpp"
#include "transfer/file_source.hpp"
#include "transfer/rate_limiter.hpp"
#include "transfer/receiver.hpp"
#include "transfer/resume_store.hpp"
#include "transfer/sender.hpp"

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
                ("pigeon_resilience_integ_" + std::string(suffix));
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

void WritePatternFile(const std::filesystem::path& path, std::size_t bytes, std::uint8_t seed) {
    std::vector<std::uint8_t> buf(bytes);
    for (std::size_t i = 0; i < bytes; ++i) {
        buf[i] = static_cast<std::uint8_t>((i * 13U + seed) & 0xFFU);
    }
    std::ofstream ofs(path, std::ios::binary);
    ofs.write(reinterpret_cast<const char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
}

TEST(ResilienceLoopbackTest, MultiFileBatchResumeSkipsCompletedWithoutDuplicates) {
    TempDirGuard dir("batch");
    const auto src_dir = dir.Path() / "src";
    const auto dst_dir = dir.Path() / "dst";
    const auto data_dir = dir.Path() / "data";
    std::filesystem::create_directories(src_dir);
    std::filesystem::create_directories(dst_dir);
    std::filesystem::create_directories(data_dir);

    const auto f1 = src_dir / "a.bin";
    const auto f2 = src_dir / "b.bin";
    const auto f3 = src_dir / "c.bin";
    WritePatternFile(f1, 128U * 1024U, 1U);
    WritePatternFile(f2, 512U * 1024U, 2U);
    WritePatternFile(f3, 128U * 1024U, 3U);

    // Pre-commit f1 in CompletedResumeStore + create partial f2 with checkpoint to simulate
    // a batch that finished f1 and got interrupted mid-f2.
    auto sender_kp = GenerateX25519Keypair();
    auto receiver_kp = GenerateX25519Keypair();
    ASSERT_TRUE(sender_kp.has_value() && receiver_kp.has_value());
    const Fingerprint sender_fp = ComputeSha256(sender_kp->public_key);

    CompletedResumeStore completed(data_dir / "completed_resume.dat");
    SenderCheckpointCache sender_cache(data_dir / "sender_checkpoints.dat");

    std::vector<std::uint8_t> f1_bytes(128U * 1024U);
    for (std::size_t i = 0; i < f1_bytes.size(); ++i) {
        f1_bytes[i] = static_cast<std::uint8_t>((i * 13U + 1U) & 0xFFU);
    }
    const auto f1_dest = dst_dir / "a.bin";
    {
        std::ofstream ofs(f1_dest, std::ios::binary);
        ofs.write(reinterpret_cast<const char*>(f1_bytes.data()),
                  static_cast<std::streamsize>(f1_bytes.size()));
    }
    const std::string rkey1 = ComputeResumeKeyHex(sender_fp, "a.bin", f1_bytes.size());
    completed.Record(rkey1, f1_dest, f1_bytes.size(), ComputeSha256(f1_bytes));

    // Create partial b.bin (256 KiB of 512 KiB) + checkpoint
    const std::string rkey2 = ComputeResumeKeyHex(sender_fp, "b.bin", 512U * 1024U);
    auto part_sink = PathFileSink::OpenOrCreateResumable(dst_dir, "b.bin", rkey2);
    ASSERT_TRUE(part_sink.has_value());
    std::vector<std::uint8_t> f2_prefix(256U * 1024U);
    for (std::size_t i = 0; i < f2_prefix.size(); ++i) {
        f2_prefix[i] = static_cast<std::uint8_t>((i * 13U + 2U) & 0xFFU);
    }
    ASSERT_TRUE((*part_sink)
                    ->Write(std::as_bytes(std::span<const std::uint8_t>(f2_prefix)))
                    .has_value());
    (*part_sink)->PreserveForResume();

    Sha256 f2_hasher;
    f2_hasher.Update(f2_prefix);
    ASSERT_TRUE(SavePartialCheckpoint(dst_dir, rkey2,
                                      PartialCheckpoint{
                                          .offset = f2_prefix.size(),
                                          .midstate = f2_hasher.SaveState(),
                                          .prefix_sha256 = f2_hasher.CurrentDigest(),
                                      })
                    .has_value());

    auto listener = NativeSocket::CreateTcp(false);
    ASSERT_TRUE(listener.has_value());
    ASSERT_TRUE(listener->Bind(Endpoint{IpAddress::LoopbackV4(), 0}).has_value());
    ASSERT_TRUE(listener->Listen(4).has_value());
    auto ep = listener->LocalEndpoint();
    ASSERT_TRUE(ep.has_value());

    std::atomic<bool> cancel{false};
    Result<ReceiveResult> recv_res = MakeError(ErrorCode::InternalFault, "Not run");

    std::jthread server([&]() {
        auto acc = listener->Accept();
        if (!acc || !acc->has_value()) {
            return;
        }
        auto ch = SecureChannel::Handshake(std::move((*acc)->first), NoiseRole::Responder,
                                           *receiver_kp);
        if (!ch) {
            return;
        }
        TransferResumeContext rctx{
            .completed_store = &completed,
            .sender_cache = nullptr,
            .recv_checkpoint_store = nullptr,
            .dest_root = dst_dir,
            .source_paths = {},
        };
        recv_res = TransferReceiver::Receive(
            *ch, dst_dir,
            [](const TransferManifest&, const Fingerprint&, const Sha256Digest&) {
                return ReceiveDecision::Accept();
            },
            nullptr, cancel, nullptr, &rctx);
    });

    auto sock = NativeSocket::CreateTcp(false);
    ASSERT_TRUE(sock.has_value());
    ASSERT_TRUE(sock->Connect(*ep).has_value());
    auto ch = SecureChannel::Handshake(std::move(*sock), NoiseRole::Initiator, *sender_kp);
    ASSERT_TRUE(ch.has_value());

    const std::vector<std::filesystem::path> input_files{f1, f2, f3};
    auto built = BuildManifestFromPaths(input_files, "Sender");
    ASSERT_TRUE(built.has_value());
    std::vector<std::unique_ptr<FileSource>> sources;
    for (const auto& p : built->file_paths) {
        auto s = PathFileSource::Open(p);
        ASSERT_TRUE(s.has_value());
        sources.push_back(std::make_unique<PathFileSource>(std::move(*s)));
    }
    TransferResumeContext sctx{
        .completed_store = nullptr,
        .sender_cache = &sender_cache,
        .recv_checkpoint_store = nullptr,
        .dest_root = {},
        .source_paths = built->file_paths,
    };
    auto send_res =
        TransferSender::Send(*ch, built->manifest, sources, nullptr, cancel, nullptr, nullptr, &sctx);
    server.join();

    ASSERT_TRUE(send_res.has_value()) << send_res.error().ToString();
    ASSERT_TRUE(recv_res.has_value()) << recv_res.error().ToString();
    ASSERT_EQ(recv_res->saved_paths.size(), 3U);

    // Crucial: a.bin must NOT be duplicated as "a (1).bin"
    EXPECT_EQ(recv_res->saved_paths[0], f1_dest);
    EXPECT_FALSE(std::filesystem::exists(dst_dir / "a (1).bin"));
    EXPECT_TRUE(std::filesystem::exists(dst_dir / "b.bin"));
    EXPECT_TRUE(std::filesystem::exists(dst_dir / "c.bin"));
}

TEST(ResilienceLoopbackTest, PersistedQueueRestoresPausedAcrossSessionRestart) {
    TempDirGuard dir("restart");
    const auto s_data = dir.Path() / "sender_data";
    const auto s_dl = dir.Path() / "sender_dl";
    const auto r_data = dir.Path() / "recv_data";
    const auto r_dl = dir.Path() / "recv_dl";
    const auto src_file = dir.Path() / "movie.bin";
    WritePatternFile(src_file, 512U * 1024U, 9U);

    SessionSettings r_set = SessionSettings::Default();
    r_set.data_dir = r_data;
    r_set.download_dir = r_dl;
    r_set.loopback_only = true;
    r_set.discovery_port = 0;

    Session receiver;
    ASSERT_TRUE(receiver.Start(r_set).has_value());
    const auto r_snap = receiver.Snapshot();

    // Seed pending_queue.dat as if a previous sender session paused before exiting
    PendingQueueStore pq(s_data / "pending_queue.dat");
    pq.Upsert(PersistedSendItem{
        .id = 77U,
        .peer_name = r_snap->device_name,
        .peer_fingerprint = r_snap->self_fingerprint,
        .last_ip = "127.0.0.1",
        .last_port = 1U, // stale port; ResumeTransfer must resolve via PeerRegistry!
        .source_paths = {src_file},
        .file_count = 1U,
        .total_bytes = 512U * 1024U,
        .bytes_transferred = 0U,
    });

    SessionSettings s_set = SessionSettings::Default();
    s_set.data_dir = s_data;
    s_set.download_dir = s_dl;
    s_set.loopback_only = true;
    s_set.discovery_port = 0;

    Session sender;
    ASSERT_TRUE(sender.Start(s_set).has_value());

    // Add peer on its current live port (simulating discovery updating peer's IP/port)
    ASSERT_TRUE(sender.AddPeerByIp("127.0.0.1", r_snap->tcp_port, r_snap->device_name,
                                   r_snap->self_fingerprint)
                    .has_value());

    const auto s_snap0 = sender.Snapshot();
    ASSERT_EQ(s_snap0->transfers.size(), 1U);
    EXPECT_EQ(s_snap0->transfers[0].id, 77U);
    EXPECT_EQ(s_snap0->transfers[0].status, TransferStatus::Paused);
    EXPECT_TRUE(s_snap0->transfers[0].can_resume);

    ASSERT_TRUE(sender.ResumeTransfer(77U).has_value());

    // Accept on receiver when prompt arrives
    bool accepted = false;
    bool completed = false;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (std::chrono::steady_clock::now() < deadline) {
        if (!accepted) {
            const auto rs = receiver.Snapshot();
            for (const auto& req : rs->pending_requests) {
                receiver.RespondTransfer(req.request_id, ReceiveDecision::Accept());
                accepted = true;
            }
        }
        const auto ss = sender.Snapshot();
        if (!ss->transfers.empty() && ss->transfers[0].status == TransferStatus::Completed) {
            completed = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    EXPECT_TRUE(completed);
    EXPECT_TRUE(std::filesystem::exists(r_dl / "movie.bin"));

    sender.Stop();
    receiver.Stop();
}

} // namespace
} // namespace pigeon

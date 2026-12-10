#include <gtest/gtest.h>

#include "crypto/sha256.hpp"
#include "platform/file.hpp"
#include "protocol/manifest.hpp"
#include "protocol/message_codec.hpp"
#include "protocol/secure_channel.hpp"
#include "transfer/receiver.hpp"
#include "transfer/sender.hpp"

#include <atomic>
#include <filesystem>
#include <fstream>
#include <future>
#include <string>
#include <vector>

namespace {

struct TempDir {
    std::filesystem::path path;
    explicit TempDir(const std::string& name)
        : path(std::filesystem::temp_directory_path() / ("pigeon_test_" + name)) {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
        std::filesystem::create_directories(path, ec);
    }
    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

std::pair<pigeon::SecureChannel, pigeon::SecureChannel>
MakeSecureChannelPairWithKeys(const pigeon::X25519Keypair& kp1, const pigeon::X25519Keypair& kp2) {
    auto listener = pigeon::NativeSocket::CreateTcp(false);
    EXPECT_TRUE(listener.has_value());
    EXPECT_TRUE(listener->SetReuseAddr(true).has_value());
    EXPECT_TRUE(listener->Bind(pigeon::Endpoint{pigeon::IpAddress::LoopbackV4(), 0}).has_value());
    EXPECT_TRUE(listener->Listen(4).has_value());
    auto ep = listener->LocalEndpoint();
    EXPECT_TRUE(ep.has_value());

    auto c_sock = pigeon::NativeSocket::CreateTcp(false);
    EXPECT_TRUE(c_sock.has_value());
    auto c_fut = std::async(std::launch::async, [&]() { return c_sock->Connect(*ep); });
    auto accepted = listener->Accept();
    EXPECT_TRUE(accepted.has_value() && accepted->has_value());
    EXPECT_TRUE(c_fut.get().has_value());

    auto r_fut = std::async(std::launch::async, [&]() {
        return pigeon::SecureChannel::Handshake(std::move((*accepted)->first),
                                                pigeon::NoiseRole::Responder, kp2);
    });
    auto c_ch = pigeon::SecureChannel::Handshake(std::move(*c_sock), pigeon::NoiseRole::Initiator,
                                                 kp1);
    auto s_ch = r_fut.get();
    EXPECT_TRUE(c_ch.has_value() && s_ch.has_value());
    return {std::move(*c_ch), std::move(*s_ch)};
}

std::pair<pigeon::SecureChannel, pigeon::SecureChannel> MakeSecureChannelPair() {
    auto kp1 = pigeon::GenerateX25519Keypair();
    auto kp2 = pigeon::GenerateX25519Keypair();
    EXPECT_TRUE(kp1.has_value() && kp2.has_value());
    return MakeSecureChannelPairWithKeys(*kp1, *kp2);
}

void WriteTextFile(const std::filesystem::path& p, std::string_view content) {
    std::filesystem::create_directories(p.parent_path());
    std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
    ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
}

std::string ReadTextFile(const std::filesystem::path& p) {
    std::ifstream ifs(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
}

TEST(TransferLoopbackTest, MultiFileFolderEmptyAndCollision) {
    TempDir src_dir("multi_src");
    TempDir dst_dir("multi_dst");

    WriteTextFile(src_dir.path / "folder" / "hello.txt", "hello world");
    WriteTextFile(src_dir.path / "folder" / "sub" / "empty.bin", "");
    // Pre-create collision file in dst
    WriteTextFile(dst_dir.path / "folder" / "hello.txt", "existing content");

    const std::vector<std::filesystem::path> inputs{src_dir.path / "folder"};
    auto built = pigeon::BuildManifestFromPaths(inputs, "SenderPC");
    ASSERT_TRUE(built.has_value()) << built.error().ToString();

    std::vector<std::unique_ptr<pigeon::FileSource>> sources;
    for (const auto& fp : built->file_paths) {
        auto src = pigeon::PathFileSource::Open(fp);
        ASSERT_TRUE(src.has_value());
        sources.push_back(std::make_unique<pigeon::PathFileSource>(std::move(*src)));
    }

    auto [sender_ch, recv_ch] = MakeSecureChannelPair();
    std::atomic<bool> cancel{false};

    auto recv_fut = std::async(std::launch::async, [&]() {
        return pigeon::TransferReceiver::Receive(
            recv_ch, dst_dir.path,
            [](const pigeon::TransferManifest&, const pigeon::Fingerprint&,
               const pigeon::Sha256Digest&) { return pigeon::ReceiveDecision::Accept(); },
            {}, cancel);
    });

    auto send_res =
        pigeon::TransferSender::Send(sender_ch, built->manifest, std::move(sources), {}, cancel);
    auto recv_res = recv_fut.get();

    ASSERT_TRUE(send_res.has_value()) << send_res.error().ToString();
    ASSERT_TRUE(recv_res.has_value()) << recv_res.error().ToString();

    // Existing file preserved; incoming got numeric suffix
    EXPECT_EQ(ReadTextFile(dst_dir.path / "folder" / "hello.txt"), "existing content");
    EXPECT_EQ(ReadTextFile(dst_dir.path / "folder" / "hello (1).txt"), "hello world");
    EXPECT_TRUE(std::filesystem::exists(dst_dir.path / "folder" / "sub" / "empty.bin"));
    EXPECT_EQ(std::filesystem::file_size(dst_dir.path / "folder" / "sub" / "empty.bin"), 0U);
}

TEST(TransferLoopbackTest, DeclineAndCancelAndCorruptedHashLeaveNoPartials) {
    // 1. Decline
    {
        TempDir src_dir("decline_src");
        TempDir dst_dir("decline_dst");
        WriteTextFile(src_dir.path / "a.txt", "abc");
        auto built = pigeon::BuildManifestFromPaths(std::array{src_dir.path / "a.txt"}, "S");
        ASSERT_TRUE(built.has_value());
        std::vector<std::unique_ptr<pigeon::FileSource>> sources;
        sources.push_back(
            std::make_unique<pigeon::PathFileSource>(*pigeon::PathFileSource::Open(built->file_paths[0])));

        auto [s_ch, r_ch] = MakeSecureChannelPair();
        std::atomic<bool> cancel{false};
        auto r_fut = std::async(std::launch::async, [&]() {
            return pigeon::TransferReceiver::Receive(
                r_ch, dst_dir.path,
                [](const auto&, const auto&, const auto&) {
                    return pigeon::ReceiveDecision::Decline("no thanks");
                },
                {}, cancel);
        });
        auto s_res = pigeon::TransferSender::Send(s_ch, built->manifest, std::move(sources), {}, cancel);
        auto r_res = r_fut.get();
        ASSERT_FALSE(s_res.has_value());
        EXPECT_EQ(s_res.error().code, pigeon::ErrorCode::Declined);
        ASSERT_FALSE(r_res.has_value());
        EXPECT_EQ(r_res.error().code, pigeon::ErrorCode::Declined);
    }

    // 2. Corrupted FileEnd hash deletes .part file
    {
        TempDir dst_dir("corrupt_dst");
        auto [s_ch, r_ch] = MakeSecureChannelPair();
        std::atomic<bool> cancel{false};
        auto r_fut = std::async(std::launch::async, [&]() {
            return pigeon::TransferReceiver::Receive(
                r_ch, dst_dir.path,
                [](const auto&, const auto&, const auto&) {
                    return pigeon::ReceiveDecision::Accept();
                },
                {}, cancel);
        });

        pigeon::OfferMessage offer;
        offer.manifest.sender_name = "BadSender";
        offer.manifest.entries.push_back(
            pigeon::ManifestEntry{.relative_path = "corrupt.bin", .size = 4, .is_dir = false});
        ASSERT_TRUE(s_ch.Send(*pigeon::EncodeMessage(offer)).has_value());
        ASSERT_TRUE(s_ch.Receive().has_value()); // Accept
        ASSERT_TRUE(
            s_ch.Send(*pigeon::EncodeMessage(pigeon::FileDataMessage{0, {1, 2, 3, 4}})).has_value());
        pigeon::Sha256Digest wrong_hash{};
        wrong_hash[0] = 0xFF;
        ASSERT_TRUE(
            s_ch.Send(*pigeon::EncodeMessage(pigeon::FileEndMessage{0, wrong_hash})).has_value());

        auto r_res = r_fut.get();
        ASSERT_FALSE(r_res.has_value());
        EXPECT_EQ(r_res.error().code, pigeon::ErrorCode::HashMismatch);
        EXPECT_FALSE(std::filesystem::exists(dst_dir.path / "corrupt.bin"));
        if (std::filesystem::exists(dst_dir.path / ".pigeon-partial")) {
            EXPECT_TRUE(std::filesystem::is_empty(dst_dir.path / ".pigeon-partial"));
        }
    }

    // 3. Disconnect mid-transfer preserves .part file for verified resume
    {
        TempDir dst_dir("disc_dst");
        auto [s_ch, r_ch] = MakeSecureChannelPair();
        std::atomic<bool> cancel{false};
        auto r_fut = std::async(std::launch::async, [&]() {
            return pigeon::TransferReceiver::Receive(
                r_ch, dst_dir.path,
                [](const auto&, const auto&, const auto&) {
                    return pigeon::ReceiveDecision::Accept();
                },
                {}, cancel);
        });

        pigeon::OfferMessage offer;
        offer.manifest.sender_name = "Dropper";
        offer.manifest.entries.push_back(
            pigeon::ManifestEntry{.relative_path = "half.bin", .size = 1000, .is_dir = false});
        ASSERT_TRUE(s_ch.Send(*pigeon::EncodeMessage(offer)).has_value());
        ASSERT_TRUE(s_ch.Receive().has_value());
        ASSERT_TRUE(
            s_ch.Send(*pigeon::EncodeMessage(pigeon::FileDataMessage{0, {1, 2, 3, 4}})).has_value());
        s_ch.Close();

        auto r_res = r_fut.get();
        ASSERT_FALSE(r_res.has_value());
        EXPECT_FALSE(std::filesystem::exists(dst_dir.path / "half.bin"));
        const auto partial_dir = dst_dir.path / ".pigeon-partial";
        ASSERT_TRUE(std::filesystem::exists(partial_dir));
        std::size_t part_count = 0;
        for (const auto& entry : std::filesystem::directory_iterator(partial_dir)) {
            if (entry.path().extension() == ".part") {
                ++part_count;
                EXPECT_EQ(entry.file_size(), 4U);
            }
        }
        EXPECT_EQ(part_count, 1U);
    }
}

TEST(TransferLoopbackTest, LargeSparseFileStreamsCleanly) {
    TempDir src_dir("sparse_src");
    TempDir dst_dir("sparse_dst");

    const auto big_path = src_dir.path / "big.bin";
    constexpr std::uint64_t kSize = 32ULL * 1024ULL * 1024ULL;
    {
        auto nf = pigeon::NativeFile::CreateTruncated(big_path, true);
        ASSERT_TRUE(nf.has_value());
        ASSERT_TRUE(nf->EnableSparse().has_value());
        ASSERT_TRUE(nf->SetLength(kSize).has_value());
    }

    auto built = pigeon::BuildManifestFromPaths(std::array{big_path}, "SparseSender");
    ASSERT_TRUE(built.has_value());
    std::vector<std::unique_ptr<pigeon::FileSource>> sources;
    sources.push_back(std::make_unique<pigeon::PathFileSource>(
        *pigeon::PathFileSource::Open(built->file_paths[0])));

    auto [s_ch, r_ch] = MakeSecureChannelPair();
    std::atomic<bool> cancel{false};
    std::uint64_t last_progress = 0;

    auto r_fut = std::async(std::launch::async, [&]() {
        return pigeon::TransferReceiver::Receive(
            r_ch, dst_dir.path,
            [](const auto&, const auto&, const auto&) {
                return pigeon::ReceiveDecision::Accept();
            },
            [&](const pigeon::TransferProgress& p) { last_progress = p.bytes_transferred; },
            cancel);
    });

    auto s_res =
        pigeon::TransferSender::Send(s_ch, built->manifest, std::move(sources), {}, cancel);
    auto r_res = r_fut.get();

    ASSERT_TRUE(s_res.has_value()) << s_res.error().ToString();
    ASSERT_TRUE(r_res.has_value()) << r_res.error().ToString();
    EXPECT_EQ(last_progress, kSize);
    EXPECT_EQ(std::filesystem::file_size(dst_dir.path / "big.bin"), kSize);
}

TEST(TransferLoopbackTest, DisconnectThenVerifiedResumeCompletesCleanly) {
    TempDir src_dir("resume_src");
    TempDir dst_dir("resume_dst");

    constexpr std::size_t kTotal = 512U * 1024U;
    constexpr std::size_t kFirstPart = 128U * 1024U;
    std::vector<std::uint8_t> payload(kTotal);
    for (std::size_t i = 0; i < kTotal; ++i) {
        payload[i] = static_cast<std::uint8_t>((i * 131U + 17U) & 0xFFU);
    }
    const auto src_path = src_dir.path / "resume.bin";
    WriteTextFile(src_path, std::string_view(reinterpret_cast<const char*>(payload.data()), payload.size()));

    auto kp_sender = pigeon::GenerateX25519Keypair();
    auto kp_recv = pigeon::GenerateX25519Keypair();
    ASSERT_TRUE(kp_sender.has_value() && kp_recv.has_value());

    // Attempt 1: send first 128 KiB and drop the connection.
    {
        auto [s_ch, r_ch] = MakeSecureChannelPairWithKeys(*kp_sender, *kp_recv);
        std::atomic<bool> cancel{false};
        auto r_fut = std::async(std::launch::async, [&]() {
            return pigeon::TransferReceiver::Receive(
                r_ch, dst_dir.path,
                [](const auto&, const auto&, const auto&) {
                    return pigeon::ReceiveDecision::Accept();
                },
                {}, cancel);
        });

        pigeon::OfferMessage offer;
        offer.manifest.sender_name = "ResumeSender";
        offer.manifest.entries.push_back(
            pigeon::ManifestEntry{.relative_path = "resume.bin", .size = kTotal, .is_dir = false});
        ASSERT_TRUE(s_ch.Send(*pigeon::EncodeMessage(offer)).has_value());
        ASSERT_TRUE(s_ch.Receive().has_value());
        for (std::size_t off = 0; off < kFirstPart;) {
            const std::size_t n = std::min(pigeon::kMaxFileChunkBytes, kFirstPart - off);
            auto enc = pigeon::EncodeMessage(pigeon::FileDataMessage{
                0, std::vector<std::uint8_t>(payload.begin() + off, payload.begin() + off + n)});
            ASSERT_TRUE(enc.has_value()) << enc.error().ToString();
            ASSERT_TRUE(s_ch.Send(*enc).has_value());
            off += n;
        }
        s_ch.Close();

        auto r_res = r_fut.get();
        ASSERT_FALSE(r_res.has_value());
    }

    // Attempt 2: full TransferSender + TransferReceiver should resume from 128 KiB.
    {
        auto built = pigeon::BuildManifestFromPaths(std::array{src_path}, "ResumeSender");
        ASSERT_TRUE(built.has_value());
        std::vector<std::unique_ptr<pigeon::FileSource>> sources;
        sources.push_back(std::make_unique<pigeon::PathFileSource>(
            *pigeon::PathFileSource::Open(built->file_paths[0])));

        auto [s_ch, r_ch] = MakeSecureChannelPairWithKeys(*kp_sender, *kp_recv);
        std::atomic<bool> cancel{false};
        std::uint64_t min_reported_bytes = kTotal;
        auto r_fut = std::async(std::launch::async, [&]() {
            return pigeon::TransferReceiver::Receive(
                r_ch, dst_dir.path,
                [](const auto&, const auto&, const auto&) {
                    return pigeon::ReceiveDecision::Accept();
                },
                {}, cancel);
        });

        auto s_res = pigeon::TransferSender::Send(
            s_ch, built->manifest, std::move(sources),
            [&](const pigeon::TransferProgress& prog) {
                if (prog.bytes_transferred > 0U && prog.bytes_transferred < min_reported_bytes) {
                    min_reported_bytes = prog.bytes_transferred;
                }
            },
            cancel);
        auto r_res = r_fut.get();
        ASSERT_TRUE(s_res.has_value()) << s_res.error().ToString();
        ASSERT_TRUE(r_res.has_value()) << r_res.error().ToString();
        EXPECT_GE(min_reported_bytes, kFirstPart);
    }

    EXPECT_EQ(ReadTextFile(dst_dir.path / "resume.bin"),
              std::string(reinterpret_cast<const char*>(payload.data()), payload.size()));
    if (std::filesystem::exists(dst_dir.path / ".pigeon-partial")) {
        EXPECT_TRUE(std::filesystem::is_empty(dst_dir.path / ".pigeon-partial"));
    }
}

TEST(TransferLoopbackTest, ModifiedSourceRejectsStaleResumeAndTransfersFresh) {
    TempDir src_dir("mod_src");
    TempDir dst_dir("mod_dst");

    constexpr std::size_t kTotal = 256U * 1024U;
    constexpr std::size_t kFirstPart = 64U * 1024U;
    std::vector<std::uint8_t> v1(kTotal, 0xAA);
    std::vector<std::uint8_t> v2(kTotal, 0x55);

    auto kp_sender = pigeon::GenerateX25519Keypair();
    auto kp_recv = pigeon::GenerateX25519Keypair();
    ASSERT_TRUE(kp_sender.has_value() && kp_recv.has_value());

    // Attempt 1: write V1 prefix and drop.
    {
        auto [s_ch, r_ch] = MakeSecureChannelPairWithKeys(*kp_sender, *kp_recv);
        std::atomic<bool> cancel{false};
        auto r_fut = std::async(std::launch::async, [&]() {
            return pigeon::TransferReceiver::Receive(
                r_ch, dst_dir.path,
                [](const auto&, const auto&, const auto&) {
                    return pigeon::ReceiveDecision::Accept();
                },
                {}, cancel);
        });

        pigeon::OfferMessage offer;
        offer.manifest.sender_name = "ModSender";
        offer.manifest.entries.push_back(
            pigeon::ManifestEntry{.relative_path = "modified.bin", .size = kTotal, .is_dir = false});
        ASSERT_TRUE(s_ch.Send(*pigeon::EncodeMessage(offer)).has_value());
        ASSERT_TRUE(s_ch.Receive().has_value());
        for (std::size_t off = 0; off < kFirstPart;) {
            const std::size_t n = std::min(pigeon::kMaxFileChunkBytes, kFirstPart - off);
            auto enc = pigeon::EncodeMessage(pigeon::FileDataMessage{
                0, std::vector<std::uint8_t>(v1.begin() + off, v1.begin() + off + n)});
            ASSERT_TRUE(enc.has_value()) << enc.error().ToString();
            ASSERT_TRUE(s_ch.Send(*enc).has_value());
            off += n;
        }
        s_ch.Close();
        ASSERT_FALSE(r_fut.get().has_value());
    }

    // Attempt 2: source has same size but V2 contents -> must restart at 0.
    const auto src_path = src_dir.path / "modified.bin";
    WriteTextFile(src_path, std::string_view(reinterpret_cast<const char*>(v2.data()), v2.size()));
    auto built = pigeon::BuildManifestFromPaths(std::array{src_path}, "ModSender");
    ASSERT_TRUE(built.has_value());
    std::vector<std::unique_ptr<pigeon::FileSource>> sources;
    sources.push_back(std::make_unique<pigeon::PathFileSource>(
        *pigeon::PathFileSource::Open(built->file_paths[0])));

    auto [s_ch, r_ch] = MakeSecureChannelPairWithKeys(*kp_sender, *kp_recv);
    std::atomic<bool> cancel{false};
    auto r_fut = std::async(std::launch::async, [&]() {
        return pigeon::TransferReceiver::Receive(
            r_ch, dst_dir.path,
            [](const auto&, const auto&, const auto&) {
                return pigeon::ReceiveDecision::Accept();
            },
            {}, cancel);
    });
    auto s_res = pigeon::TransferSender::Send(s_ch, built->manifest, std::move(sources), {}, cancel);
    auto r_res = r_fut.get();
    ASSERT_TRUE(s_res.has_value()) << s_res.error().ToString();
    ASSERT_TRUE(r_res.has_value()) << r_res.error().ToString();

    EXPECT_EQ(ReadTextFile(dst_dir.path / "modified.bin"),
              std::string(reinterpret_cast<const char*>(v2.data()), v2.size()));
}

TEST(TransferLoopbackTest, LoopbackThroughput64MiBSanity) {
    TempDir src_dir("speed_src");
    TempDir dst_dir("speed_dst");

    constexpr std::uint64_t kSize = 64ULL * 1024ULL * 1024ULL;
    const auto src_path = src_dir.path / "speed64.bin";
    {
        auto nf = pigeon::NativeFile::CreateTruncated(src_path, true);
        ASSERT_TRUE(nf.has_value());
        ASSERT_TRUE(nf->EnableSparse().has_value());
        ASSERT_TRUE(nf->SetLength(kSize).has_value());
    }

    auto built = pigeon::BuildManifestFromPaths(std::array{src_path}, "SpeedSender");
    ASSERT_TRUE(built.has_value());
    std::vector<std::unique_ptr<pigeon::FileSource>> sources;
    sources.push_back(std::make_unique<pigeon::PathFileSource>(
        *pigeon::PathFileSource::Open(built->file_paths[0])));

    auto [s_ch, r_ch] = MakeSecureChannelPair();
    std::atomic<bool> cancel{false};
    double max_speed = 0.0;
    auto r_fut = std::async(std::launch::async, [&]() {
        return pigeon::TransferReceiver::Receive(
            r_ch, dst_dir.path,
            [](const auto&, const auto&, const auto&) {
                return pigeon::ReceiveDecision::Accept();
            },
            {}, cancel);
    });
    auto s_res = pigeon::TransferSender::Send(
        s_ch, built->manifest, std::move(sources),
        [&](const pigeon::TransferProgress& prog) {
            if (prog.bytes_per_second > max_speed) {
                max_speed = prog.bytes_per_second;
            }
        },
        cancel);
    auto r_res = r_fut.get();
    ASSERT_TRUE(s_res.has_value()) << s_res.error().ToString();
    ASSERT_TRUE(r_res.has_value()) << r_res.error().ToString();
    EXPECT_EQ(std::filesystem::file_size(dst_dir.path / "speed64.bin"), kSize);
    EXPECT_GT(max_speed, 0.0);
}

TEST(TransferLoopbackTest, PausePreservesPartialAndResumeCompletes) {
    TempDir src_dir("pause_src");
    TempDir dst_dir("pause_dst");

    constexpr std::size_t kSize = 6U * 1024U * 1024U;
    std::vector<std::uint8_t> data(kSize);
    for (std::size_t i = 0; i < kSize; ++i) {
        data[i] = static_cast<std::uint8_t>((i * 37U + 11U) & 0xFFU);
    }
    const auto src_path = src_dir.path / "pausable.bin";
    {
        auto nf = pigeon::NativeFile::CreateTruncated(src_path, true);
        ASSERT_TRUE(nf.has_value());
        ASSERT_TRUE(
            nf->WriteAt(0, std::span<const std::byte>(reinterpret_cast<const std::byte*>(data.data()),
                                                      data.size()))
                .has_value());
    }

    auto built = pigeon::BuildManifestFromPaths(std::array{src_path}, "PauseSender");
    ASSERT_TRUE(built.has_value());
    std::vector<std::unique_ptr<pigeon::FileSource>> sources;
    sources.push_back(std::make_unique<pigeon::PathFileSource>(
        *pigeon::PathFileSource::Open(built->file_paths[0])));

    {
        auto [s_ch, r_ch] = MakeSecureChannelPair();
        std::atomic<bool> cancel{false};
        std::atomic<bool> pause{false};
        auto r_fut = std::async(std::launch::async, [&]() {
            return pigeon::TransferReceiver::Receive(
                r_ch, dst_dir.path,
                [](const auto&, const auto&, const auto&) {
                    return pigeon::ReceiveDecision::Accept();
                },
                {}, cancel);
        });
        auto s_res = pigeon::TransferSender::Send(
            s_ch, built->manifest, sources,
            [&](const pigeon::TransferProgress& prog) {
                if (prog.bytes_transferred >= 2U * 1024U * 1024U) {
                    pause.store(true, std::memory_order_release);
                }
            },
            cancel, &pause);
        auto r_res = r_fut.get();
        ASSERT_FALSE(s_res.has_value());
        EXPECT_EQ(s_res.error().code, pigeon::ErrorCode::Paused);
        ASSERT_FALSE(r_res.has_value());
        EXPECT_EQ(r_res.error().code, pigeon::ErrorCode::Paused);
    }

    EXPECT_FALSE(std::filesystem::exists(dst_dir.path / "pausable.bin"));
    const auto partial_dir = dst_dir.path / ".pigeon-partial";
    ASSERT_TRUE(std::filesystem::exists(partial_dir));
    std::uint64_t part_bytes = 0;
    for (const auto& entry : std::filesystem::directory_iterator(partial_dir)) {
        if (entry.path().extension() == ".part") {
            part_bytes = entry.file_size();
        }
    }
    EXPECT_GE(part_bytes, 1024ULL * 1024ULL);
    EXPECT_LT(part_bytes, kSize);

    {
        auto [s_ch, r_ch] = MakeSecureChannelPair();
        std::atomic<bool> cancel{false};
        auto r_fut = std::async(std::launch::async, [&]() {
            return pigeon::TransferReceiver::Receive(
                r_ch, dst_dir.path,
                [](const auto&, const auto&, const auto&) {
                    return pigeon::ReceiveDecision::Accept();
                },
                {}, cancel);
        });
        auto s_res = pigeon::TransferSender::Send(s_ch, built->manifest, sources, {}, cancel);
        auto r_res = r_fut.get();
        ASSERT_TRUE(s_res.has_value()) << s_res.error().ToString();
        ASSERT_TRUE(r_res.has_value()) << r_res.error().ToString();
    }

    EXPECT_EQ(std::filesystem::file_size(dst_dir.path / "pausable.bin"), kSize);
    auto dst_file = pigeon::NativeFile::OpenReadOnly(dst_dir.path / "pausable.bin");
    ASSERT_TRUE(dst_file.has_value());
    std::vector<std::uint8_t> read_back(kSize);
    std::size_t off = 0;
    while (off < kSize) {
        auto got = dst_file->ReadAt(
            off, std::span<std::byte>(reinterpret_cast<std::byte*>(read_back.data() + off),
                                      kSize - off));
        ASSERT_TRUE(got.has_value());
        ASSERT_GT(*got, 0U);
        off += *got;
    }
    EXPECT_EQ(read_back, data);
}

} // namespace

#include "cli/cli_commands.hpp"

#include "crypto/x25519.hpp"
#include "protocol/manifest.hpp"
#include "protocol/secure_channel.hpp"
#include "transfer/receiver.hpp"
#include "transfer/sender.hpp"

#include <atomic>
#include <chrono>
#include <cstring>
#include <iostream>
#include <memory>
#include <thread>
#include <vector>

namespace pigeon::cli {

namespace {

class BenchMemSource final : public FileSource {
public:
    explicit BenchMemSource(std::uint64_t total_size)
        : total_size_(total_size), pattern_(1024U * 1024U, std::byte{0x5A}) {}

    [[nodiscard]] std::uint64_t Size() const noexcept override { return total_size_; }

    [[nodiscard]] Result<std::size_t> Read(std::uint64_t offset,
                                           std::span<std::byte> out) override {
        if (offset >= total_size_) {
            return std::size_t{0};
        }
        const std::uint64_t rem = total_size_ - offset;
        const std::size_t n = rem < out.size() ? static_cast<std::size_t>(rem) : out.size();
        std::size_t done = 0;
        while (done < n) {
            const std::size_t take = std::min(pattern_.size(), n - done);
            std::memcpy(out.data() + done, pattern_.data(), take);
            done += take;
        }
        return n;
    }

private:
    std::uint64_t total_size_;
    std::vector<std::byte> pattern_;
};

class BenchNullSink final : public FileSink {
public:
    [[nodiscard]] Result<void> Write(std::span<const std::byte> data) override {
        bytes_written_ += data.size();
        return {};
    }
    [[nodiscard]] Result<std::filesystem::path> Commit() override {
        return std::filesystem::path("bench.bin");
    }
    void Abort() noexcept override {}

private:
    std::uint64_t bytes_written_{0};
};

} // namespace

int RunBench(std::size_t size_mib) {
    const std::uint64_t total_bytes = static_cast<std::uint64_t>(size_mib) * 1024ULL * 1024ULL;
    auto listener = NativeSocket::CreateTcp(false);
    if (!listener || !listener->SetReuseAddr(true) ||
        !listener->Bind(Endpoint{IpAddress::LoopbackV4(), 0}) || !listener->Listen(4)) {
        std::cerr << "Bench listener setup failed\n";
        return 1;
    }
    auto ep = listener->LocalEndpoint();
    if (!ep) {
        std::cerr << "Bench LocalEndpoint failed\n";
        return 1;
    }

    auto sender_kp = GenerateX25519Keypair();
    auto receiver_kp = GenerateX25519Keypair();
    if (!sender_kp || !receiver_kp) {
        std::cerr << "Keypair generation failed\n";
        return 1;
    }

    std::atomic<bool> cancel{false};
    Result<ReceiveResult> recv_res = MakeError(ErrorCode::InternalFault, "Not run");

    std::jthread server([&]() {
        auto acc = listener->Accept();
        if (!acc || !acc->has_value()) {
            recv_res = MakeError(ErrorCode::NetworkError, "Accept failed");
            return;
        }
        auto ch = SecureChannel::Handshake(std::move((*acc)->first), NoiseRole::Responder,
                                           *receiver_kp);
        if (!ch) {
            recv_res = std::unexpected(ch.error());
            return;
        }
        recv_res = TransferReceiver::Receive(
            *ch, {},
            [](const TransferManifest&, const Fingerprint&, const Sha256Digest&) {
                std::vector<std::unique_ptr<FileSink>> sinks;
                sinks.push_back(std::make_unique<BenchNullSink>());
                return ReceiveDecision::Accept(std::move(sinks));
            },
            nullptr, cancel);
    });

    auto sock = NativeSocket::CreateTcp(false);
    if (!sock || !sock->Connect(*ep)) {
        std::cerr << "Bench connect failed\n";
        return 1;
    }
    auto ch = SecureChannel::Handshake(std::move(*sock), NoiseRole::Initiator, *sender_kp);
    if (!ch) {
        std::cerr << "Bench handshake failed: " << ch.error().ToString() << "\n";
        return 1;
    }

    TransferManifest manifest;
    manifest.sender_name = "bench";
    manifest.entries.push_back(ManifestEntry{
        .relative_path = "bench.bin",
        .size = total_bytes,
        .is_dir = false,
    });
    std::vector<std::unique_ptr<FileSource>> sources;
    sources.push_back(std::make_unique<BenchMemSource>(total_bytes));

    const auto t0 = std::chrono::steady_clock::now();
    auto send_res = TransferSender::Send(*ch, manifest, sources, nullptr, cancel);
    server.join();
    const auto t1 = std::chrono::steady_clock::now();

    if (!send_res || !recv_res) {
        std::cerr << "Bench transfer failed: "
                  << (!send_res ? send_res.error().ToString() : recv_res.error().ToString())
                  << "\n";
        return 1;
    }

    const double secs = std::chrono::duration<double>(t1 - t0).count();
    const double mib_per_sec = static_cast<double>(size_mib) / (secs > 0.0 ? secs : 1e-6);
    std::cout << "Loopback encrypted bench: " << size_mib << " MiB in "
              << static_cast<long long>(secs * 1000.0) << " ms (" << mib_per_sec << " MiB/s)\n";
    return 0;
}

} // namespace pigeon::cli

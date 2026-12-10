#include "core/version.hpp"
#include "crypto/x25519.hpp"
#include "protocol/secure_channel.hpp"
#include "session/session.hpp"
#include "transfer/receiver.hpp"
#include "transfer/sender.hpp"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {

void PrintUsage() {
    std::cout << "pigeon_cli " << pigeon::VersionString() << "\n"
              << "Usage:\n"
              << "  pigeon_cli list\n"
              << "  pigeon_cli receive [--auto-accept]\n"
              << "  pigeon_cli send <ip:port | device_name> <path1> [path2 ...]\n"
              << "  pigeon_cli send-text <ip:port | device_name> <text...>\n"
              << "  pigeon_cli pair <ip:port | device_name>\n"
              << "  pigeon_cli bench [size_mib]\n";
}

class BenchMemSource final : public pigeon::FileSource {
public:
    explicit BenchMemSource(std::uint64_t total_size)
        : total_size_(total_size), pattern_(1024U * 1024U, std::byte{0x5A}) {}

    [[nodiscard]] std::uint64_t Size() const noexcept override { return total_size_; }

    [[nodiscard]] pigeon::Result<std::size_t> Read(std::uint64_t offset,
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

class BenchNullSink final : public pigeon::FileSink {
public:
    [[nodiscard]] pigeon::Result<void> Write(std::span<const std::byte> data) override {
        bytes_written_ += data.size();
        return {};
    }
    [[nodiscard]] pigeon::Result<std::filesystem::path> Commit() override {
        return std::filesystem::path("bench.bin");
    }
    void Abort() noexcept override {}

private:
    std::uint64_t bytes_written_{0};
};

int RunBench(std::size_t size_mib) {
    const std::uint64_t total_bytes = static_cast<std::uint64_t>(size_mib) * 1024ULL * 1024ULL;
    auto listener = pigeon::NativeSocket::CreateTcp(false);
    if (!listener || !listener->SetReuseAddr(true) ||
        !listener->Bind(pigeon::Endpoint{pigeon::IpAddress::LoopbackV4(), 0}) ||
        !listener->Listen(4)) {
        std::cerr << "Bench listener setup failed\n";
        return 1;
    }
    auto ep = listener->LocalEndpoint();
    if (!ep) {
        std::cerr << "Bench LocalEndpoint failed\n";
        return 1;
    }

    auto sender_kp = pigeon::GenerateX25519Keypair();
    auto receiver_kp = pigeon::GenerateX25519Keypair();
    if (!sender_kp || !receiver_kp) {
        std::cerr << "Keypair generation failed\n";
        return 1;
    }

    std::atomic<bool> cancel{false};
    pigeon::Result<pigeon::ReceiveResult> recv_res =
        pigeon::MakeError(pigeon::ErrorCode::InternalFault, "Not run");

    std::jthread server([&]() {
        auto acc = listener->Accept();
        if (!acc || !acc->has_value()) {
            recv_res = pigeon::MakeError(pigeon::ErrorCode::NetworkError, "Accept failed");
            return;
        }
        auto ch = pigeon::SecureChannel::Handshake(std::move((*acc)->first),
                                                   pigeon::NoiseRole::Responder, *receiver_kp);
        if (!ch) {
            recv_res = std::unexpected(ch.error());
            return;
        }
        recv_res = pigeon::TransferReceiver::Receive(
            *ch, {},
            [](const pigeon::TransferManifest&, const pigeon::Fingerprint&,
               const pigeon::Sha256Digest&) {
                std::vector<std::unique_ptr<pigeon::FileSink>> sinks;
                sinks.push_back(std::make_unique<BenchNullSink>());
                return pigeon::ReceiveDecision::Accept(std::move(sinks));
            },
            nullptr, cancel);
    });

    auto sock = pigeon::NativeSocket::CreateTcp(false);
    if (!sock || !sock->Connect(*ep)) {
        std::cerr << "Bench connect failed\n";
        return 1;
    }
    auto ch = pigeon::SecureChannel::Handshake(std::move(*sock), pigeon::NoiseRole::Initiator,
                                               *sender_kp);
    if (!ch) {
        std::cerr << "Bench handshake failed: " << ch.error().ToString() << "\n";
        return 1;
    }

    pigeon::TransferManifest manifest;
    manifest.sender_name = "bench";
    manifest.entries.push_back(pigeon::ManifestEntry{
        .relative_path = "bench.bin",
        .size = total_bytes,
        .is_dir = false,
    });
    std::vector<std::unique_ptr<pigeon::FileSource>> sources;
    sources.push_back(std::make_unique<BenchMemSource>(total_bytes));

    const auto t0 = std::chrono::steady_clock::now();
    auto send_res = pigeon::TransferSender::Send(*ch, manifest, sources, nullptr, cancel);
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

std::optional<pigeon::Endpoint> ParseEndpointArg(std::string_view arg) {
    const auto colon = arg.rfind(':');
    if (colon == std::string_view::npos) {
        return std::nullopt;
    }
    auto ip = pigeon::IpAddress::Parse(arg.substr(0, colon));
    if (!ip) {
        return std::nullopt;
    }
    const auto port_ul = std::strtoul(std::string(arg.substr(colon + 1U)).c_str(), nullptr, 10);
    if (port_ul == 0UL || port_ul > 65535UL) {
        return std::nullopt;
    }
    return pigeon::Endpoint{*ip, static_cast<std::uint16_t>(port_ul)};
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        PrintUsage();
        return 1;
    }

    const std::string_view cmd = argv[1];
    if (cmd == "bench") {
        std::size_t size_mib = 64U;
        if (argc >= 3) {
            const unsigned long parsed = std::strtoul(argv[2], nullptr, 10);
            if (parsed > 0UL && parsed <= 4096UL) {
                size_mib = static_cast<std::size_t>(parsed);
            }
        }
        return RunBench(size_mib);
    }
    pigeon::SessionSettings settings = pigeon::SessionSettings::Default();
    if (auto loaded = pigeon::LoadSettings(settings.data_dir / "settings.dat"); loaded.has_value()) {
        settings = *loaded;
    }
    settings.platform = pigeon::DevicePlatform::Cli;

    pigeon::Session session;
    if (auto r = session.Start(settings); !r) {
        std::cerr << "Failed to start Pigeon session: " << r.error().ToString() << "\n";
        return 1;
    }

    if (cmd == "list") {
        std::this_thread::sleep_for(std::chrono::seconds(2));
        const auto snap = session.Snapshot();
        std::cout << "Local: " << snap->device_name << " (port " << snap->tcp_port << ", "
                  << pigeon::ShortFingerprint(snap->self_fingerprint) << ")\n";
        if (snap->peers.empty()) {
            std::cout << "No nearby devices found.\n";
        } else {
            for (const auto& p : snap->peers) {
                std::cout << "  " << p.device_name << "  [" << pigeon::PlatformName(p.platform)
                          << "]  " << p.endpoint.ToString() << "  "
                          << pigeon::ShortFingerprint(p.fingerprint)
                          << (p.trusted ? "  (trusted)" : "") << "\n";
            }
        }
        return 0;
    }

    if (cmd == "receive") {
        const bool auto_accept = (argc >= 3 && std::string_view(argv[2]) == "--auto-accept");
        const auto snap0 = session.Snapshot();
        std::cout << "Listening as '" << snap0->device_name << "' on port " << snap0->tcp_port
                  << " -> saving to " << settings.download_dir.string() << "\n";
        std::cout << "Press Ctrl+C to stop.\n";

        while (true) {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            const auto snap = session.Snapshot();
            for (const auto& req : snap->pending_requests) {
                if (req.is_pair_request) {
                    std::cout << "Pair request from '" << req.peer_name << "' - code "
                              << req.pairing_code << ". Accept? [y/N]: " << std::flush;
                    std::string ans;
                    std::getline(std::cin, ans);
                    session.RespondPair(req.request_id, ans == "y" || ans == "Y");
                } else if (req.is_text_request) {
                    if (auto_accept) {
                        std::cout << "Auto-accepting text from '" << req.peer_name << "': "
                                  << req.text_content << "\n";
                        session.RespondTransfer(req.request_id, pigeon::ReceiveDecision::Accept());
                    } else {
                        std::cout << "Incoming text from '" << req.peer_name << "': "
                                  << req.text_content << "\nAccept? [y/N]: " << std::flush;
                        std::string ans;
                        std::getline(std::cin, ans);
                        if (ans == "y" || ans == "Y") {
                            session.RespondTransfer(req.request_id,
                                                    pigeon::ReceiveDecision::Accept());
                        } else {
                            session.RespondTransfer(req.request_id,
                                                    pigeon::ReceiveDecision::Decline("Declined"));
                        }
                    }
                } else {
                    if (auto_accept) {
                        std::cout << "Auto-accepting " << req.manifest.FileCount()
                                  << " files from '" << req.peer_name << "'\n";
                        session.RespondTransfer(req.request_id, pigeon::ReceiveDecision::Accept());
                    } else if (req.is_text_request) {
                    if (auto_accept) {
                        std::cout << "Auto-accepting text from '" << req.peer_name << "': "
                                  << req.text_content << "\n";
                        session.RespondTransfer(req.request_id, pigeon::ReceiveDecision::Accept());
                    } else {
                        std::cout << "Incoming text from '" << req.peer_name << "': "
                                  << req.text_content << "\nAccept? [y/N]: " << std::flush;
                        std::string ans;
                        std::getline(std::cin, ans);
                        if (ans == "y" || ans == "Y") {
                            session.RespondTransfer(req.request_id,
                                                    pigeon::ReceiveDecision::Accept());
                        } else {
                            session.RespondTransfer(req.request_id,
                                                    pigeon::ReceiveDecision::Decline("Declined"));
                        }
                    }
                } else {
                        std::cout << "Incoming transfer from '" << req.peer_name << "' ("
                                  << req.manifest.FileCount() << " files, "
                                  << req.manifest.TotalBytes() << " bytes). Accept? [y/N]: "
                                  << std::flush;
                        std::string ans;
                        std::getline(std::cin, ans);
                        if (ans == "y" || ans == "Y") {
                            session.RespondTransfer(req.request_id,
                                                    pigeon::ReceiveDecision::Accept());
                        } else if (req.is_text_request) {
                    if (auto_accept) {
                        std::cout << "Auto-accepting text from '" << req.peer_name << "': "
                                  << req.text_content << "\n";
                        session.RespondTransfer(req.request_id, pigeon::ReceiveDecision::Accept());
                    } else {
                        std::cout << "Incoming text from '" << req.peer_name << "': "
                                  << req.text_content << "\nAccept? [y/N]: " << std::flush;
                        std::string ans;
                        std::getline(std::cin, ans);
                        if (ans == "y" || ans == "Y") {
                            session.RespondTransfer(req.request_id,
                                                    pigeon::ReceiveDecision::Accept());
                        } else {
                            session.RespondTransfer(req.request_id,
                                                    pigeon::ReceiveDecision::Decline("Declined"));
                        }
                    }
                } else {
                            session.RespondTransfer(req.request_id,
                                                    pigeon::ReceiveDecision::Decline("Declined"));
                        }
                    }
                }
            }
        }
    }

    if (cmd == "send" && argc >= 4) {
        const std::string target_arg = argv[2];
        std::vector<std::filesystem::path> paths;
        for (int i = 3; i < argc; ++i) {
            paths.emplace_back(argv[i]);
        }

        std::optional<pigeon::Endpoint> target_ep = ParseEndpointArg(target_arg);
        std::optional<pigeon::Fingerprint> target_fp;
        std::string target_name = target_arg;

        if (!target_ep.has_value()) {
            std::this_thread::sleep_for(std::chrono::seconds(2));
            const auto snap = session.Snapshot();
            for (const auto& p : snap->peers) {
                if (p.device_name == target_arg ||
                    pigeon::ShortFingerprint(p.fingerprint) == target_arg) {
                    target_ep = p.endpoint;
                    target_fp = p.fingerprint;
                    target_name = p.device_name;
                    break;
                }
            }
        }

        if (!target_ep.has_value()) {
            std::cerr << "Device not found: " << target_arg << "\n";
            return 1;
        }

        auto id = session.SendFiles(*target_ep, target_fp, target_name, std::move(paths));
        if (!id) {
            std::cerr << "Send failed: " << id.error().ToString() << "\n";
            return 1;
        }

        while (true) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            const auto snap = session.Snapshot();
            for (const auto& t : snap->transfers) {
                if (t.id == *id) {
                    if (t.status == pigeon::TransferStatus::Completed) {
                        std::cout << "Transfer completed.\n";
                        return 0;
                    }
                    if (t.status == pigeon::TransferStatus::Declined ||
                        t.status == pigeon::TransferStatus::Cancelled ||
                        t.status == pigeon::TransferStatus::Failed) {
                        std::cerr << "Transfer failed: " << t.error_message << "\n";
                        return 1;
                    }
                }
            }
        }
    }

    if (cmd == "send-text" && argc >= 4) {
        const std::string target_arg = argv[2];
        std::string text;
        for (int i = 3; i < argc; ++i) {
            if (i > 3) {
                text.push_back(' ');
            }
            text += argv[i];
        }

        std::optional<pigeon::Endpoint> target_ep = ParseEndpointArg(target_arg);
        std::optional<pigeon::Fingerprint> target_fp;
        std::string target_name = target_arg;

        if (!target_ep.has_value()) {
            std::this_thread::sleep_for(std::chrono::seconds(2));
            const auto snap = session.Snapshot();
            for (const auto& p : snap->peers) {
                if (p.device_name == target_arg ||
                    pigeon::ShortFingerprint(p.fingerprint) == target_arg) {
                    target_ep = p.endpoint;
                    target_fp = p.fingerprint;
                    target_name = p.device_name;
                    break;
                }
            }
        }
        if (!target_ep.has_value()) {
            std::cerr << "Device not found: " << target_arg << "\n";
            return 1;
        }
        auto id = session.SendText(*target_ep, target_fp, target_name, std::move(text));
        if (!id) {
            std::cerr << "Send text failed: " << id.error().ToString() << "\n";
            return 1;
        }
        while (true) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            const auto snap = session.Snapshot();
            for (const auto& t : snap->transfers) {
                if (t.id == *id) {
                    if (t.status == pigeon::TransferStatus::Completed) {
                        std::cout << "Text sent.\n";
                        return 0;
                    }
                    if (t.status == pigeon::TransferStatus::Declined ||
                        t.status == pigeon::TransferStatus::Cancelled ||
                        t.status == pigeon::TransferStatus::Failed) {
                        std::cerr << "Send text failed: " << t.error_message << "\n";
                        return 1;
                    }
                }
            }
        }
    }

    if (cmd == "pair" && argc >= 3) {
        const std::string target_arg = argv[2];
        std::optional<pigeon::Endpoint> target_ep = ParseEndpointArg(target_arg);
        std::string target_name = target_arg;
        if (!target_ep.has_value()) {
            std::this_thread::sleep_for(std::chrono::seconds(2));
            const auto snap = session.Snapshot();
            for (const auto& p : snap->peers) {
                if (p.device_name == target_arg) {
                    target_ep = p.endpoint;
                    target_name = p.device_name;
                    break;
                }
            }
        }
        if (!target_ep.has_value()) {
            std::cerr << "Device not found: " << target_arg << "\n";
            return 1;
        }
        auto req_id = session.RequestPair(*target_ep, target_name);
        if (!req_id) {
            std::cerr << "Pair failed: " << req_id.error().ToString() << "\n";
            return 1;
        }

        for (int i = 0; i < 100; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            const auto snap = session.Snapshot();
            for (const auto& req : snap->pending_requests) {
                if (req.request_id == *req_id) {
                    std::cout << "Pairing code: " << req.pairing_code << "\n"
                              << "Confirm code matches on peer? [y/N]: " << std::flush;
                    std::string ans;
                    std::getline(std::cin, ans);
                    session.RespondPair(req.request_id, ans == "y" || ans == "Y");
                    std::this_thread::sleep_for(std::chrono::milliseconds(500));
                    return 0;
                }
            }
        }
        std::cerr << "Timed out waiting for pair handshake.\n";
        return 1;
    }

    PrintUsage();
    return 1;
}

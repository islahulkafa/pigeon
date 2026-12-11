#include "cli/cli_commands.hpp"
#include "core/version.hpp"
#include "session/session.hpp"

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {

void PrintUsage() {
    std::cout << "pigeon_cli " << pigeon::VersionString() << "\n"
              << "Usage:\n"
              << "  pigeon_cli list\n"
              << "  pigeon_cli receive [--auto-accept] [--recv-limit <MiB/s>]\n"
              << "  pigeon_cli send [--send-limit <MiB/s>] <ip:port | device_name> <path1> [path2 ...]\n"
              << "  pigeon_cli send-text <ip:port | device_name> <text...>\n"
              << "  pigeon_cli pair <ip:port | device_name>\n"
              << "  pigeon_cli bench [size_mib]\n"
              << "  pigeon_cli web-share [--pin] [--no-pin] [--online] [--download-tunnel] [--send-limit <MiB/s>] <path1> [path2 ...]\n"
              << "  pigeon_cli web-receive [--pin] [--no-pin] [--online] [--download-tunnel] [--recv-limit <MiB/s>]\n";
}

[[nodiscard]] std::uint64_t ParseLimitMbps(std::string_view val) noexcept {
    const double mbps = std::strtod(std::string(val).c_str(), nullptr);
    if (mbps <= 0.0) {
        return 0ULL;
    }
    return static_cast<std::uint64_t>(mbps * 1024.0 * 1024.0);
}

[[nodiscard]] std::optional<pigeon::Endpoint> ParseEndpointArg(std::string_view arg) {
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

struct ResolvedTarget {
    pigeon::Endpoint endpoint{};
    std::optional<pigeon::Fingerprint> fingerprint;
    std::string name;
};

[[nodiscard]] std::optional<ResolvedTarget> ResolveTargetPeer(pigeon::Session& session,
                                                            const std::string& target_arg) {
    if (auto ep = ParseEndpointArg(target_arg); ep.has_value()) {
        return ResolvedTarget{.endpoint = *ep, .fingerprint = std::nullopt, .name = target_arg};
    }
    std::this_thread::sleep_for(std::chrono::seconds(2));
    const auto snap = session.Snapshot();
    for (const auto& p : snap->peers) {
        if (p.device_name == target_arg || pigeon::ShortFingerprint(p.fingerprint) == target_arg) {
            return ResolvedTarget{
                .endpoint = p.endpoint, .fingerprint = p.fingerprint, .name = p.device_name};
        }
    }
    std::cerr << "Device not found: " << target_arg << "\n";
    return std::nullopt;
}

[[nodiscard]] bool PromptAccept(std::string_view prompt) {
    std::cout << prompt << std::flush;
    std::string ans;
    std::getline(std::cin, ans);
    return ans == "y" || ans == "Y";
}

[[nodiscard]] int WaitForTransfer(pigeon::Session& session, std::uint64_t id,
                                  std::string_view ok_msg, std::string_view fail_prefix) {
    while (true) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        const auto snap = session.Snapshot();
        for (const auto& t : snap->transfers) {
            if (t.id != id) {
                continue;
            }
            if (t.status == pigeon::TransferStatus::Completed) {
                std::cout << ok_msg << "\n";
                return 0;
            }
            if (t.status == pigeon::TransferStatus::Declined ||
                t.status == pigeon::TransferStatus::Cancelled ||
                t.status == pigeon::TransferStatus::Failed) {
                std::cerr << fail_prefix << ": " << t.error_message << "\n";
                return 1;
            }
        }
    }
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
        return pigeon::cli::RunBench(size_mib);
    }

    pigeon::SessionSettings settings = pigeon::SessionSettings::Default();
    if (auto loaded = pigeon::LoadSettings(settings.data_dir / "settings.dat"); loaded.has_value()) {
        settings = *loaded;
    }
    settings.platform = pigeon::DevicePlatform::Cli;

    for (int i = 2; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "--send-limit" && i + 1 < argc) {
            settings.send_speed_limit_bps = ParseLimitMbps(argv[++i]);
        } else if (arg == "--recv-limit" && i + 1 < argc) {
            settings.receive_speed_limit_bps = ParseLimitMbps(argv[++i]);
        }
    }

    if (cmd == "web-share" || cmd == "web-receive") {
        bool pin_set = false;
        bool require_pin = false;
        bool online_mode = false;
        bool download_tunnel = false;
        std::vector<std::filesystem::path> paths;
        for (int i = 2; i < argc; ++i) {
            const std::string_view arg = argv[i];
            if (arg == "--pin") {
                pin_set = true;
                require_pin = true;
            } else if (arg == "--no-pin") {
                pin_set = true;
                require_pin = false;
            } else if (arg == "--online") {
                online_mode = true;
            } else if (arg == "--download-tunnel") {
                download_tunnel = true;
            } else if ((arg == "--send-limit" || arg == "--recv-limit") && i + 1 < argc) {
                ++i;
            } else {
                paths.emplace_back(arg);
            }
        }
        if (online_mode && !pin_set) {
            require_pin = true;
        }
        if (cmd == "web-share" && paths.empty()) {
            PrintUsage();
            return 1;
        }
        return pigeon::cli::RunWebShare(cmd == "web-receive", require_pin, online_mode,
                                        download_tunnel, paths, settings);
    }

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
        bool auto_accept = false;
        for (int i = 2; i < argc; ++i) {
            if (std::string_view(argv[i]) == "--auto-accept") {
                auto_accept = true;
            }
        }
        const auto snap0 = session.Snapshot();
        std::cout << "Listening as '" << snap0->device_name << "' on port " << snap0->tcp_port
                  << " -> saving to " << settings.download_dir.string() << "\n";
        std::cout << "Press Ctrl+C to stop.\n";

        while (true) {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            const auto snap = session.Snapshot();
            for (const auto& req : snap->pending_requests) {
                if (req.is_pair_request) {
                    const bool ok = PromptAccept(
                        "Pair request from '" + req.peer_name + "' - code " + req.pairing_code +
                        ". Accept? [y/N]: ");
                    session.RespondPair(req.request_id, ok);
                } else if (req.is_text_request) {
                    if (auto_accept) {
                        std::cout << "Auto-accepting text from '" << req.peer_name
                                  << "': " << req.text_content << "\n";
                        session.RespondTransfer(req.request_id, pigeon::ReceiveDecision::Accept());
                    } else {
                        const bool ok = PromptAccept(
                            "Incoming text from '" + req.peer_name + "': " + req.text_content +
                            "\nAccept? [y/N]: ");
                        session.RespondTransfer(req.request_id,
                                                ok ? pigeon::ReceiveDecision::Accept()
                                                   : pigeon::ReceiveDecision::Decline("Declined"));
                    }
                } else if (auto_accept) {
                    std::cout << "Auto-accepting " << req.manifest.FileCount() << " files from '"
                              << req.peer_name << "'\n";
                    session.RespondTransfer(req.request_id, pigeon::ReceiveDecision::Accept());
                } else {
                    std::cout << "Incoming transfer from '" << req.peer_name << "' ("
                              << req.manifest.FileCount() << " files, "
                              << req.manifest.TotalBytes() << " bytes). ";
                    const bool ok = PromptAccept("Accept? [y/N]: ");
                    session.RespondTransfer(req.request_id,
                                            ok ? pigeon::ReceiveDecision::Accept()
                                               : pigeon::ReceiveDecision::Decline("Declined"));
                }
            }
        }
    }

    if (cmd == "send" && argc >= 4) {
        std::vector<std::string_view> pos_args;
        for (int i = 2; i < argc; ++i) {
            const std::string_view arg = argv[i];
            if ((arg == "--send-limit" || arg == "--recv-limit") && i + 1 < argc) {
                ++i;
            } else {
                pos_args.push_back(arg);
            }
        }
        if (pos_args.size() < 2U) {
            PrintUsage();
            return 1;
        }
        const auto target = ResolveTargetPeer(session, std::string(pos_args[0]));
        if (!target) {
            return 1;
        }
        std::vector<std::filesystem::path> paths;
        for (std::size_t i = 1U; i < pos_args.size(); ++i) {
            paths.emplace_back(pos_args[i]);
        }
        auto id = session.SendFiles(target->endpoint, target->fingerprint, target->name,
                                    std::move(paths));
        if (!id) {
            std::cerr << "Send failed: " << id.error().ToString() << "\n";
            return 1;
        }
        return WaitForTransfer(session, *id, "Transfer completed.", "Transfer failed");
    }

    if (cmd == "send-text" && argc >= 4) {
        const auto target = ResolveTargetPeer(session, argv[2]);
        if (!target) {
            return 1;
        }
        std::string text;
        for (int i = 3; i < argc; ++i) {
            if (i > 3) {
                text.push_back(' ');
            }
            text += argv[i];
        }
        auto id =
            session.SendText(target->endpoint, target->fingerprint, target->name, std::move(text));
        if (!id) {
            std::cerr << "Send text failed: " << id.error().ToString() << "\n";
            return 1;
        }
        return WaitForTransfer(session, *id, "Text sent.", "Send text failed");
    }

    if (cmd == "pair" && argc >= 3) {
        const auto target = ResolveTargetPeer(session, argv[2]);
        if (!target) {
            return 1;
        }
        auto req_id = session.RequestPair(target->endpoint, target->name);
        if (!req_id) {
            std::cerr << "Pair failed: " << req_id.error().ToString() << "\n";
            return 1;
        }

        for (int i = 0; i < 100; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            const auto snap = session.Snapshot();
            for (const auto& req : snap->pending_requests) {
                if (req.request_id == *req_id) {
                    const bool ok = PromptAccept("Pairing code: " + req.pairing_code +
                                                 "\nConfirm code matches on peer? [y/N]: ");
                    session.RespondPair(req.request_id, ok);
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

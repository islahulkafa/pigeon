#include "core/version.hpp"
#include "session/session.hpp"

#include <chrono>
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
              << "  pigeon_cli pair <ip:port | device_name>\n";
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

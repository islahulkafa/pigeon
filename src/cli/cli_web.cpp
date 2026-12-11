#include "cli/cli_commands.hpp"

#include "platform/network_interface.hpp"
#include "protocol/manifest.hpp"
#include "web/cloudflare_tunnel.hpp"
#include "web/web_share_server.hpp"

#include <chrono>
#include <iostream>
#include <memory>
#include <string>
#include <thread>

namespace pigeon::cli {

int RunWebShare(bool receive_mode, bool require_pin, bool online_mode, bool download_tunnel,
                const std::vector<std::filesystem::path>& paths, const SessionSettings& settings) {
    WebShareConfig cfg;
    cfg.mode = receive_mode ? WebShareMode::Receive : WebShareMode::Send;
    cfg.device_name = settings.device_name;
    cfg.download_dir = settings.download_dir;
    cfg.require_pin = require_pin;
    cfg.max_upload_bytes = online_mode ? kOnlineMaxUploadBytes : 0ULL;
    if (settings.send_speed_limit_bps > 0U) {
        cfg.send_limiter = std::make_shared<BandwidthLimiter>(settings.send_speed_limit_bps);
    }
    if (settings.receive_speed_limit_bps > 0U) {
        cfg.receive_limiter = std::make_shared<BandwidthLimiter>(settings.receive_speed_limit_bps);
    }

    if (!receive_mode) {
        auto built = BuildManifestFromPaths(paths, settings.device_name);
        if (!built) {
            std::cerr << "Failed to build manifest: " << built.error().ToString() << "\n";
            return 1;
        }
        std::size_t idx = 0;
        for (const auto& entry : built->manifest.entries) {
            if (entry.is_dir) {
                continue;
            }
            if (idx >= built->file_paths.size()) {
                break;
            }
            auto src = PathFileSource::Open(built->file_paths[idx]);
            if (src.has_value()) {
                cfg.items.push_back(WebShareItem{
                    .relative_path = entry.relative_path,
                    .size = entry.size,
                    .source = std::make_unique<PathFileSource>(std::move(*src)),
                });
            }
            ++idx;
        }
        if (cfg.items.empty()) {
            std::cerr << "No files to share.\n";
            return 1;
        }
    }

    WebShareServer srv;
    if (auto res = srv.Start(std::move(cfg)); !res) {
        std::cerr << "Failed to start Web Share: " << res.error().ToString() << "\n";
        return 1;
    }

    const auto st = srv.Status();
    const auto ifaces = EnumerateNetworkInterfaces();
    bool printed_any = false;
    for (const auto& iface : ifaces) {
        if (iface.is_up && !iface.is_loopback && iface.ipv4.has_value()) {
            std::cout << "Web Share URL: " << srv.BuildUrl(iface.ipv4->ToString()) << "\n";
            printed_any = true;
        }
    }
    if (!printed_any) {
        std::cout << "Web Share URL: " << srv.BuildUrl("127.0.0.1") << "\n";
    }
    if (require_pin && !st.pin.empty()) {
        std::cout << "PIN: " << st.pin << "\n";
    }

    CloudflareTunnel tunnel;
    if (online_mode) {
        if (!CloudflareTunnel::FindBinary(settings.data_dir).has_value() && !download_tunnel) {
            std::cerr << "cloudflared not found. Install it or pass --download-tunnel.\n";
            srv.Stop();
            return 1;
        }
        if (download_tunnel && !CloudflareTunnel::FindBinary(settings.data_dir).has_value()) {
            std::cout << "Downloading cloudflared...\n";
            tunnel.DownloadBinaryAndStart(st.port, settings.data_dir, {});
        } else {
            tunnel.Start(st.port, settings.data_dir, {});
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(90);
        while (std::chrono::steady_clock::now() < deadline) {
            const auto tst = tunnel.Status();
            if (tst.state == TunnelState::Ready) {
                std::cout << "Public HTTPS URL: " << srv.BuildPublicUrl(tst.public_origin)
                          << "\n";
                break;
            }
            if (tst.state == TunnelState::Error || tst.state == TunnelState::Stopped) {
                std::cerr << "Online tunnel failed: " << tst.error_message << "\n";
                tunnel.Stop();
                srv.Stop();
                return 1;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    }

    std::cout << "Press Enter to stop...\n";
    std::string dummy;
    std::getline(std::cin, dummy);
    tunnel.Stop();
    srv.Stop();
    return 0;
}

} // namespace pigeon::cli

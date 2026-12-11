#include "jni/jni_json.hpp"

#include "core/device_info.hpp"

#include <format>
#include <sstream>
#include <string_view>

namespace pigeon::jni {
namespace {

std::string JsonEscape(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 8U);
    for (const unsigned char c : s) {
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            if (c < 0x20U) {
                out += std::format("\\u{:04x}", c);
            } else {
                out.push_back(static_cast<char>(c));
            }
            break;
        }
    }
    return out;
}

} // namespace

std::string SerializeSnapshotJson(const pigeon::SessionSnapshot& s) {
    std::ostringstream oss;
    oss << "{";
    oss << "\"deviceName\":\"" << JsonEscape(s.device_name) << "\",";
    oss << "\"fingerprint\":\"" << pigeon::FingerprintToHex(s.self_fingerprint) << "\",";
    oss << "\"tcpPort\":" << s.tcp_port << ",";
    oss << "\"discoverable\":" << (s.discoverable ? "true" : "false") << ",";
    oss << "\"autoAcceptTrusted\":" << (s.auto_accept_trusted ? "true" : "false") << ",";
    oss << "\"clipboardSyncEnabled\":" << (s.clipboard_sync_enabled ? "true" : "false") << ",";
    oss << "\"autoCopySeq\":" << s.auto_copy_seq << ",";
    oss << "\"autoCopyText\":\"" << JsonEscape(s.auto_copy_text) << "\",";
    oss << "\"clipboardSyncSeq\":" << s.clipboard_sync_seq << ",";
    oss << "\"clipboardSyncText\":\"" << JsonEscape(s.clipboard_sync_text) << "\",";
    oss << "\"clipboardSyncSender\":\"" << JsonEscape(s.clipboard_sync_sender) << "\",";
    oss << "\"running\":" << (s.running ? "true" : "false") << ",";
    oss << "\"sendSpeedLimitBps\":" << s.send_speed_limit_bps << ",";
    oss << "\"receiveSpeedLimitBps\":" << s.receive_speed_limit_bps << ",";

    oss << "\"peers\":[";
    for (std::size_t i = 0; i < s.peers.size(); ++i) {
        if (i > 0U) {
            oss << ",";
        }
        const auto& p = s.peers[i];
        oss << "{\"fingerprint\":\"" << pigeon::FingerprintToHex(p.fingerprint) << "\","
            << "\"name\":\"" << JsonEscape(p.device_name) << "\","
            << "\"platform\":\"" << pigeon::PlatformName(p.platform) << "\","
            << "\"ip\":\"" << p.endpoint.ip.ToString() << "\","
            << "\"port\":" << p.endpoint.port << ","
            << "\"manual\":" << (p.manual ? "true" : "false") << ","
            << "\"trusted\":" << (p.trusted ? "true" : "false") << "}";
    }
    oss << "],";

    oss << "\"transfers\":[";
    for (std::size_t i = 0; i < s.transfers.size(); ++i) {
        if (i > 0U) {
            oss << ",";
        }
        const auto& t = s.transfers[i];
        oss << "{\"id\":" << t.id << ","
            << "\"direction\":" << static_cast<int>(t.direction) << ","
            << "\"peerName\":\"" << JsonEscape(t.peer_name) << "\","
            << "\"status\":" << static_cast<int>(t.status) << ","
            << "\"currentFile\":\"" << JsonEscape(t.current_file) << "\","
            << "\"fileCount\":" << t.file_count << ","
            << "\"bytesTransferred\":" << t.bytes_transferred << ","
            << "\"totalBytes\":" << t.total_bytes << ","
            << "\"speedBps\":" << static_cast<std::uint64_t>(t.speed_bps) << ","
            << "\"etaSeconds\":" << t.eta_seconds << ","
            << "\"retryAttempt\":" << t.retry_attempt << ","
            << "\"canRetry\":" << (t.can_retry ? "true" : "false") << ","
            << "\"canPause\":" << (t.can_pause ? "true" : "false") << ","
            << "\"canResume\":" << (t.can_resume ? "true" : "false") << ","
            << "\"isText\":" << (t.is_text ? "true" : "false") << ","
            << "\"textContent\":\"" << JsonEscape(t.text_content) << "\","
            << "\"primaryPath\":\"";
        if (!t.saved_paths.empty()) {
            const auto u8 = t.saved_paths.front().u8string();
            oss << JsonEscape(std::string_view(reinterpret_cast<const char*>(u8.data()), u8.size()));
        }
        oss << "\","
            << "\"error\":\"" << JsonEscape(t.error_message) << "\"}";
    }
    oss << "],";

    oss << "\"pendingRequests\":[";
    for (std::size_t i = 0; i < s.pending_requests.size(); ++i) {
        if (i > 0U) {
            oss << ",";
        }
        const auto& r = s.pending_requests[i];
        oss << "{\"requestId\":" << r.request_id << ","
            << "\"isPair\":" << (r.is_pair_request ? "true" : "false") << ","
            << "\"isText\":" << (r.is_text_request ? "true" : "false") << ","
            << "\"trusted\":" << (r.trusted ? "true" : "false") << ","
            << "\"peerName\":\"" << JsonEscape(r.peer_name) << "\","
            << "\"fingerprint\":\"" << pigeon::FingerprintToHex(r.peer_fingerprint) << "\","
            << "\"pairingCode\":\"" << JsonEscape(r.pairing_code) << "\","
            << "\"textContent\":\"" << JsonEscape(r.text_content) << "\","
            << "\"fileCount\":" << r.manifest.FileCount() << ","
            << "\"totalBytes\":" << r.manifest.TotalBytes() << ","
            << "\"files\":[";
        bool first_f = true;
        for (const auto& e : r.manifest.entries) {
            if (e.is_dir) {
                continue;
            }
            if (!first_f) {
                oss << ",";
            }
            first_f = false;
            oss << "{\"path\":\"" << JsonEscape(e.relative_path) << "\",\"size\":" << e.size << "}";
        }
        oss << "]}";
    }
    oss << "],";

    oss << "\"history\":[";
    for (std::size_t i = 0; i < s.history.size(); ++i) {
        if (i > 0U) {
            oss << ",";
        }
        const auto& h = s.history[i];
        oss << "{\"id\":" << h.id << ","
            << "\"direction\":" << static_cast<int>(h.direction) << ","
            << "\"peerName\":\"" << JsonEscape(h.peer_name) << "\","
            << "\"fileCount\":" << h.file_count << ","
            << "\"totalBytes\":" << h.total_bytes << ","
            << "\"status\":" << static_cast<int>(h.status) << ","
            << "\"isText\":" << (h.is_text ? "true" : "false") << ","
            << "\"textContent\":\"" << JsonEscape(h.text_content) << "\","
            << "\"primaryPath\":\"" << JsonEscape(h.primary_path) << "\","
            << "\"error\":\"" << JsonEscape(h.error_message) << "\"}";
    }
    oss << "],";

    oss << "\"trustedDevices\":[";
    for (std::size_t i = 0; i < s.trusted_devices.size(); ++i) {
        if (i > 0U) {
            oss << ",";
        }
        const auto& d = s.trusted_devices[i];
        oss << "{\"fingerprint\":\"" << pigeon::FingerprintToHex(d.fingerprint) << "\","
            << "\"name\":\"" << JsonEscape(d.display_name) << "\"}";
    }
    oss << "]";

    oss << "}";
    return oss.str();
}

std::string SerializeWebShareStatusJson(const pigeon::WebShareStatus& st) {
    std::ostringstream oss;
    oss << "{"
        << "\"running\":" << (st.running ? "true" : "false") << ","
        << "\"mode\":" << static_cast<int>(st.mode) << ","
        << "\"port\":" << st.port << ","
        << "\"token\":\"" << JsonEscape(st.token) << "\","
        << "\"pin\":\"" << JsonEscape(st.pin) << "\","
        << "\"requirePin\":" << (st.require_pin ? "true" : "false") << ","
        << "\"fileCount\":" << st.file_count << ","
        << "\"totalBytes\":" << st.total_bytes << ","
        << "\"filesServed\":" << st.files_served << ","
        << "\"filesReceived\":" << st.files_received << ","
        << "\"bytesTransferred\":" << st.bytes_transferred
        << "}";
    return oss.str();
}

} // namespace pigeon::jni

#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "core/device_info.hpp"
#include "crypto/sha256.hpp"
#include "platform/endpoint.hpp"
#include "protocol/manifest.hpp"
#include "session/history_store.hpp"
#include "trust/trust_store.hpp"

namespace pigeon {

enum class LogLevel : std::uint8_t { Info = 0, Warning = 1, Error = 2 };

struct LogEntry {
    std::int64_t timestamp_unix{0};
    LogLevel level{LogLevel::Info};
    std::string message;
};

struct PeerSnapshot {
    Fingerprint fingerprint{};
    std::string device_name;
    DevicePlatform platform{DevicePlatform::Unknown};
    Endpoint endpoint{};
    bool manual{false};
    bool trusted{false};
};

struct TransferSnapshot {
    std::uint64_t id{0};
    TransferDirection direction{TransferDirection::Send};
    std::string peer_name;
    Fingerprint peer_fingerprint{};
    TransferStatus status{TransferStatus::PendingAccept};
    std::string current_file;
    std::size_t current_file_index{0};
    std::size_t file_count{0};
    std::uint64_t bytes_transferred{0};
    std::uint64_t total_bytes{0};
    double speed_bps{0.0};
    std::int64_t eta_seconds{-1};
    std::uint32_t retry_attempt{0};
    bool can_retry{false};
    bool can_pause{false};
    bool can_resume{false};
    std::string error_message;
    bool is_text{false};
    std::string text_content;
    std::vector<ManifestEntry> files;
    std::vector<std::filesystem::path> saved_paths;
};

struct PendingRequestSnapshot {
    std::uint64_t request_id{0};
    bool is_pair_request{false};
    bool is_text_request{false};
    bool trusted{false};
    std::string peer_name;
    Fingerprint peer_fingerprint{};
    Sha256Digest handshake_hash{};
    std::string pairing_code;
    std::string text_content;
    TransferManifest manifest;
};

struct SessionSnapshot {
    std::string device_name;
    Fingerprint self_fingerprint{};
    std::uint16_t tcp_port{0};
    bool discoverable{true};
    bool auto_accept_trusted{true};
    bool clipboard_sync_enabled{false};
    bool running{false};
    std::uint64_t send_speed_limit_bps{0};
    std::uint64_t receive_speed_limit_bps{0};
    std::uint64_t partial_cache_bytes{0};
    std::size_t partial_cache_files{0};
    std::uint64_t auto_copy_seq{0};
    std::string auto_copy_text;
    std::uint64_t clipboard_sync_seq{0};
    std::string clipboard_sync_text;
    std::string clipboard_sync_sender;
    std::vector<PeerSnapshot> peers;
    std::vector<TransferSnapshot> transfers;
    std::vector<PendingRequestSnapshot> pending_requests;
    std::vector<HistoryEntry> history;
    std::vector<TrustedDevice> trusted_devices;
    std::vector<LogEntry> logs;
};

} // namespace pigeon

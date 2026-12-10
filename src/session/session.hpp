#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <vector>

#include "core/device_info.hpp"
#include "core/result.hpp"
#include "discovery/discovery_service.hpp"
#include "discovery/peer_registry.hpp"
#include "platform/poller.hpp"
#include "platform/socket.hpp"
#include "platform/thread_pool.hpp"
#include "protocol/manifest.hpp"
#include "session/history_store.hpp"
#include "session/settings.hpp"
#include "session/snapshot.hpp"
#include "transfer/file_sink.hpp"
#include "transfer/file_source.hpp"
#include "transfer/receiver.hpp"
#include "trust/identity_store.hpp"
#include "trust/trust_store.hpp"

namespace pigeon {

class Session {
public:
    Session();
    ~Session() noexcept;

    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    [[nodiscard]] Result<void>
    Start(SessionSettings settings,
          std::optional<std::vector<std::uint8_t>> external_private_key = std::nullopt);
    void Stop() noexcept;

    void SetWakeCallback(std::function<void()> cb);

    [[nodiscard]] std::shared_ptr<const SessionSnapshot> Snapshot() const;
    [[nodiscard]] SessionSettings Settings() const;
    [[nodiscard]] DeviceIdentity Identity() const;

    [[nodiscard]] Result<std::uint64_t>
    SendFiles(const Endpoint& target, std::optional<Fingerprint> expected_fp,
              std::string peer_name, std::vector<std::filesystem::path> paths);

    [[nodiscard]] Result<std::uint64_t>
    SendCustomSources(const Endpoint& target, std::optional<Fingerprint> expected_fp,
                      std::string peer_name, TransferManifest manifest,
                      std::vector<std::unique_ptr<FileSource>> sources);

    [[nodiscard]] Result<std::uint64_t> RetryTransfer(std::uint64_t transfer_id);

    [[nodiscard]] Result<std::uint64_t>
    SendText(const Endpoint& target, std::optional<Fingerprint> expected_fp,
             std::string peer_name, std::string text);

    void RespondTransfer(std::uint64_t request_id, ReceiveDecision decision);
    void CancelTransfer(std::uint64_t transfer_id);
    [[nodiscard]] Result<void> PauseTransfer(std::uint64_t transfer_id);
    [[nodiscard]] Result<void> ResumeTransfer(std::uint64_t transfer_id);

    [[nodiscard]] Result<std::uint64_t>
    RequestPair(const Endpoint& target, std::string peer_name,
                std::optional<Fingerprint> expected_fp = std::nullopt);
    void RespondPair(std::uint64_t request_id, bool accepted);
    [[nodiscard]] Result<bool> RemoveTrustedDevice(const Fingerprint& fp);

    void SetDiscoverable(bool enabled);
    [[nodiscard]] Result<void>
    AddPeerByIp(std::string_view ip, std::uint16_t port, std::string display_name = {},
                std::optional<Fingerprint> expected_fp = std::nullopt);
    [[nodiscard]] Result<void> UpdateSettings(SessionSettings updated);
    void ClearHistory();
    void TriggerDiscoveryRefresh();

private:
    struct PendingTransferSlot {
        std::mutex mu;
        std::condition_variable cv;
        bool resolved{false};
        ReceiveDecision decision;
    };

    struct PendingPairSlot {
        std::mutex mu;
        std::condition_variable cv;
        bool resolved{false};
        bool accepted{false};
    };

    struct ActiveTransferRecord {
        TransferSnapshot snapshot;
        std::shared_ptr<std::atomic<bool>> cancel_flag;
        std::shared_ptr<std::atomic<bool>> pause_flag;
        Endpoint target{};
        std::optional<Fingerprint> expected_fp;
        std::vector<std::filesystem::path> source_paths;
        TransferManifest custom_manifest;
        std::shared_ptr<std::vector<std::unique_ptr<FileSource>>> custom_sources;
    };

    void EnqueueSendFiles(std::uint64_t transfer_id, Endpoint target,
                          std::optional<Fingerprint> expected_fp,
                          std::string peer_name,
                          std::vector<std::filesystem::path> paths);

    void EnqueueSendCustomSources(
        std::uint64_t transfer_id, Endpoint target, std::optional<Fingerprint> expected_fp,
        std::string peer_name, TransferManifest manifest,
        std::shared_ptr<std::vector<std::unique_ptr<FileSource>>> sources_box);

    void EventLoop(std::stop_token stop_token);
    void HandleIncomingConnection(NativeSocket client_sock, Endpoint remote_ep);
    void HandleIncomingText(SecureChannel& channel, TextOfferMessage offer,
                            const Endpoint& remote_ep);
    void HandleIncomingPair(SecureChannel& channel, PairProposalMessage proposal,
                            const Endpoint& remote_ep);
    void PublishSnapshot();
    void AppendLog(LogLevel level, std::string msg);
    [[nodiscard]] std::int64_t NowUnix() const noexcept;

    mutable std::mutex state_mu_;
    SessionSettings settings_{};
    DeviceIdentity identity_{};
    std::unique_ptr<TrustStore> trust_store_;
    std::unique_ptr<HistoryStore> history_store_;
    std::unique_ptr<PeerRegistry> peer_registry_;
    DiscoveryService discovery_;
    NativeSocket listener_;
    std::uint16_t bound_tcp_port_{0};
    Poller poller_;

    std::vector<ActiveTransferRecord> transfers_;
    std::vector<PendingRequestSnapshot> pending_requests_;
    std::unordered_map<std::uint64_t, std::shared_ptr<PendingTransferSlot>> pending_transfer_slots_;
    std::unordered_map<std::uint64_t, std::shared_ptr<PendingPairSlot>> pending_pair_slots_;
    std::vector<LogEntry> logs_;

    std::atomic<std::uint64_t> next_id_{1};
    std::uint64_t auto_copy_seq_{0};
    std::string auto_copy_text_;
    std::atomic<bool> running_{false};
    std::atomic<bool> discoverable_{true};

    mutable std::mutex snap_mu_;
    std::shared_ptr<const SessionSnapshot> published_snapshot_;
    std::function<void()> wake_cb_;

    std::unique_ptr<ThreadPool> workers_;
    std::jthread event_thread_;
};

} // namespace pigeon

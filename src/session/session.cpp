#include "session/session.hpp"

#include "transfer/file_sink.hpp"

#include <algorithm>
#include <chrono>
#include <format>
#include <thread>

namespace pigeon {

Session::Session() : published_snapshot_(std::make_shared<SessionSnapshot>()) {}

Session::~Session() noexcept { Stop(); }

std::int64_t Session::NowUnix() const noexcept {
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

void Session::SetWakeCallback(std::function<void()> cb) {
    std::scoped_lock lock(snap_mu_);
    wake_cb_ = std::move(cb);
}

std::shared_ptr<const SessionSnapshot> Session::Snapshot() const {
    std::scoped_lock lock(snap_mu_);
    return published_snapshot_;
}

SessionSettings Session::Settings() const {
    std::scoped_lock lock(state_mu_);
    return settings_;
}

DeviceIdentity Session::Identity() const {
    std::scoped_lock lock(state_mu_);
    return identity_;
}

void Session::AppendLog(LogLevel level, std::string msg) {
    logs_.push_back(LogEntry{
        .timestamp_unix = NowUnix(),
        .level = level,
        .message = std::move(msg),
    });
    while (logs_.size() > 500U) {
        logs_.pop_front();
    }
}

void Session::RefreshPartialCacheLocked() {
    if (settings_.require_external_sinks || settings_.download_dir.empty()) {
        cached_partial_cache_ = {};
        return;
    }
    cached_partial_cache_ = InspectPartialCache(settings_.download_dir);
}

void Session::PublishSnapshot() {
    auto snap = std::make_shared<SessionSnapshot>();
    {
        std::scoped_lock lock(state_mu_);
        snap->device_name = settings_.device_name;
        snap->self_fingerprint = identity_.fingerprint;
        snap->tcp_port = bound_tcp_port_;
        snap->discoverable = discoverable_.load(std::memory_order_acquire);
        snap->auto_accept_trusted = settings_.auto_accept_trusted;
        snap->clipboard_sync_enabled = settings_.clipboard_sync_enabled;
        snap->running = running_.load(std::memory_order_acquire);
        snap->send_speed_limit_bps = settings_.send_speed_limit_bps;
        snap->receive_speed_limit_bps = settings_.receive_speed_limit_bps;
        snap->partial_cache_bytes = cached_partial_cache_.total_bytes;
        snap->partial_cache_files = cached_partial_cache_.file_count;
        snap->auto_copy_seq = auto_copy_seq_;
        snap->auto_copy_text = auto_copy_text_;
        snap->clipboard_sync_seq = clipboard_sync_seq_;
        snap->clipboard_sync_text = clipboard_sync_text_;
        snap->clipboard_sync_sender = clipboard_sync_sender_;

        if (peer_registry_) {
            const auto peers = peer_registry_->ListPeers();
            snap->peers.reserve(peers.size());
            for (const auto& p : peers) {
                const bool trusted = trust_store_ && trust_store_->IsTrusted(p.fingerprint);
                snap->peers.push_back(PeerSnapshot{
                    .fingerprint = p.fingerprint,
                    .device_name = p.device_name,
                    .platform = p.platform,
                    .endpoint = p.tcp_endpoint,
                    .manual = p.manual,
                    .trusted = trusted,
                });
            }
        }

        snap->transfers.reserve(transfers_.size());
        for (const auto& rec : transfers_) {
            snap->transfers.push_back(rec.snapshot);
        }
        snap->pending_requests = pending_requests_;
        if (history_store_) {
            snap->history = history_store_->Entries();
        }
        if (trust_store_) {
            snap->trusted_devices = trust_store_->Devices();
        }
        snap->logs.assign(logs_.begin(), logs_.end());
    }

    std::function<void()> wake;
    {
        std::scoped_lock lock(snap_mu_);
        published_snapshot_ = std::move(snap);
        wake = wake_cb_;
    }
    if (wake) {
        wake();
    }
}

Result<void> Session::Start(SessionSettings settings,
                            std::optional<std::vector<std::uint8_t>> external_private_key) {
    Stop();

    std::error_code ec;
    std::filesystem::create_directories(settings.data_dir, ec);
    if (!settings.require_external_sinks && !settings.download_dir.empty()) {
        std::filesystem::create_directories(settings.download_dir, ec);
        PruneStalePartials(settings.download_dir);
    }

    Result<DeviceIdentity> id_res =
        external_private_key.has_value()
            ? IdentityStore::FromRawPrivateKey(*external_private_key)
            : IdentityStore::LoadOrCreate(settings.data_dir);
    if (!id_res) {
        return std::unexpected(id_res.error());
    }

    auto trust = std::make_unique<TrustStore>(settings.data_dir / "trust.dat");
    (void)trust->Load();

    auto history = std::make_unique<HistoryStore>(settings.data_dir / "history.dat");
    (void)history->Load();

    auto completed_resume =
        std::make_unique<CompletedResumeStore>(settings.data_dir / "completed_resume.dat");
    (void)completed_resume->Load();

    auto sender_cache =
        std::make_unique<SenderCheckpointCache>(settings.data_dir / "sender_checkpoints.dat");
    (void)sender_cache->Load();

    auto recv_ckpts =
        std::make_unique<CheckpointStore>(settings.data_dir / "recv_checkpoints.dat");
    (void)recv_ckpts->Load();

    auto pending_queue =
        std::make_unique<PendingQueueStore>(settings.data_dir / "pending_queue.dat");
    (void)pending_queue->Load();

    auto s_lim = std::make_shared<BandwidthLimiter>(settings.send_speed_limit_bps);
    auto r_lim = std::make_shared<BandwidthLimiter>(settings.receive_speed_limit_bps);

    auto listener = NativeSocket::CreateTcp(false);
    if (!listener) {
        return std::unexpected(listener.error());
    }
    if (auto r = listener->SetReuseAddr(true); !r) {
        return std::unexpected(r.error());
    }
    if (auto r = listener->SetNonBlocking(true); !r) {
        return std::unexpected(r.error());
    }
    const IpAddress bind_ip =
        settings.loopback_only ? IpAddress::LoopbackV4() : IpAddress::AnyV4();
    if (auto r = listener->Bind(Endpoint{bind_ip, settings.listen_port}); !r) {
        return std::unexpected(r.error());
    }
    if (auto r = listener->Listen(32); !r) {
        return std::unexpected(r.error());
    }
    auto local_ep = listener->LocalEndpoint();
    if (!local_ep) {
        return std::unexpected(local_ep.error());
    }

    auto poller = Poller::Create();
    if (!poller) {
        return std::unexpected(poller.error());
    }
    if (auto r = poller->Add(listener->NativeHandle(), PollEvents::Read); !r) {
        return std::unexpected(r.error());
    }

    if (auto disc_res = discovery_.Start(id_res->fingerprint, local_ep->port, settings.platform,
                                         settings.device_name, settings.discovery_port,
                                         settings.loopback_only);
        disc_res.has_value()) {
        (void)poller->Add(discovery_.SocketHandle(), PollEvents::Read);
    }

    {
        std::scoped_lock lock(state_mu_);
        settings_ = std::move(settings);
        identity_ = *id_res;
        trust_store_ = std::move(trust);
        history_store_ = std::move(history);
        completed_resume_store_ = std::move(completed_resume);
        sender_checkpoint_cache_ = std::move(sender_cache);
        recv_checkpoint_store_ = std::move(recv_ckpts);
        pending_queue_store_ = std::move(pending_queue);
        send_limiter_ = std::move(s_lim);
        receive_limiter_ = std::move(r_lim);
        peer_registry_ = std::make_unique<PeerRegistry>(identity_.fingerprint);
        RefreshPartialCacheLocked();

        transfers_.clear();
        std::uint64_t max_restored_id = 0;
        for (const auto& item : pending_queue_store_->Items()) {
            max_restored_id = std::max(max_restored_id, item.id);
            Endpoint ep{};
            if (auto ip = IpAddress::Parse(item.last_ip); ip.has_value()) {
                ep = Endpoint{*ip, item.last_port};
            }
            std::optional<Fingerprint> fp_opt;
            if (item.peer_fingerprint != Fingerprint{}) {
                fp_opt = item.peer_fingerprint;
            }
            transfers_.push_back(ActiveTransferRecord{
                .snapshot =
                    TransferSnapshot{
                        .id = item.id,
                        .direction = TransferDirection::Send,
                        .peer_name = item.peer_name,
                        .peer_fingerprint = item.peer_fingerprint,
                        .status = TransferStatus::Paused,
                        .current_file = {},
                        .current_file_index = 0,
                        .file_count = item.file_count,
                        .bytes_transferred = item.bytes_transferred,
                        .total_bytes = item.total_bytes,
                        .speed_bps = 0.0,
                        .eta_seconds = -1,
                        .retry_attempt = 0,
                        .can_retry = false,
                        .can_pause = false,
                        .can_resume = true,
                        .error_message = {},
                        .is_text = false,
                        .text_content = {},
                        .files = {},
                        .saved_paths = {},
                    },
                .cancel_flag = std::make_shared<std::atomic<bool>>(false),
                .pause_flag = std::make_shared<std::atomic<bool>>(false),
                .target = ep,
                .expected_fp = fp_opt,
                .source_paths = item.source_paths,
                .custom_manifest = {},
                .custom_sources = nullptr,
            });
        }
        if (max_restored_id >= next_id_.load(std::memory_order_relaxed)) {
            next_id_.store(max_restored_id + 1U, std::memory_order_release);
        }
        listener_ = std::move(*listener);
        bound_tcp_port_ = local_ep->port;
        poller_ = std::move(*poller);
        discoverable_.store(true, std::memory_order_release);
        running_.store(true, std::memory_order_release);
        AppendLog(LogLevel::Info,
                  std::format("Session started as '{}' on port {} ({})", settings_.device_name,
                              bound_tcp_port_, ShortFingerprint(identity_.fingerprint)));
    }

    workers_ = std::make_unique<ThreadPool>(4U);
    event_thread_ = std::jthread([this](std::stop_token st) { EventLoop(st); });
    PublishSnapshot();
    return {};
}

void Session::Stop() noexcept {
    if (!running_.exchange(false, std::memory_order_acq_rel)) {
        return;
    }

    {
        std::scoped_lock lock(state_mu_);
        for (auto& rec : transfers_) {
            if (rec.cancel_flag) {
                rec.cancel_flag->store(true, std::memory_order_release);
            }
        }
        for (auto& [id, slot] : pending_transfer_slots_) {
            (void)id;
            std::scoped_lock sl(slot->mu);
            slot->resolved = true;
            slot->decision = ReceiveDecision::Decline("Session stopping");
            slot->cv.notify_all();
        }
        for (auto& [id, slot] : pending_pair_slots_) {
            (void)id;
            std::scoped_lock sl(slot->mu);
            slot->resolved = true;
            slot->accepted = false;
            slot->cv.notify_all();
        }
        pending_transfer_slots_.clear();
        pending_pair_slots_.clear();
        pending_requests_.clear();
    }

    if (event_thread_.joinable()) {
        event_thread_.request_stop();
        poller_.WakeUp();
        event_thread_.join();
    }

    if (workers_) {
        workers_->Shutdown();
        workers_.reset();
    }

    discovery_.Stop();
    listener_.Close();
    PublishSnapshot();
}

void Session::EventLoop(std::stop_token stop_token) {
    auto last_announce = std::chrono::steady_clock::now() - std::chrono::seconds(10);
    auto last_prune = std::chrono::steady_clock::now();

    discovery_.SendQuery();

    while (!stop_token.stop_requested() && running_.load(std::memory_order_acquire)) {
        const auto now = std::chrono::steady_clock::now();
        if ((now - last_announce) >= std::chrono::seconds(5)) {
            discovery_.RefreshInterfaces();
            discovery_.SendAnnounce();
            last_announce = now;
        }
        if ((now - last_prune) >= std::chrono::seconds(2)) {
            bool changed = false;
            {
                std::scoped_lock lock(state_mu_);
                if (peer_registry_) {
                    changed = peer_registry_->PruneExpired(now);
                }
            }
            if (changed) {
                PublishSnapshot();
            }
            last_prune = now;
        }

        auto ready = poller_.Poll(std::chrono::milliseconds(250));
        if (!ready) {
            continue;
        }

        bool snapshot_dirty = false;
        for (const auto& ev : *ready) {
            if (ev.handle == discovery_.SocketHandle()) {
                const auto packets = discovery_.PollIncoming();
                const auto recv_now = std::chrono::steady_clock::now();
                std::scoped_lock lock(state_mu_);
                for (const auto& item : packets) {
                    if (peer_registry_ &&
                        peer_registry_->OnDiscoveryPacket(item.packet, item.source_ip, recv_now)) {
                        snapshot_dirty = true;
                    }
                }
            } else if (ev.handle == listener_.NativeHandle()) {
                while (true) {
                    auto acc = listener_.Accept();
                    if (!acc || !acc->has_value()) {
                        break;
                    }
                    auto [client_sock, remote_ep] = std::move(**acc);
                    if (workers_ && running_.load(std::memory_order_acquire)) {
                        auto sock_ptr = std::make_shared<NativeSocket>(std::move(client_sock));
                        (void)workers_->Enqueue([this, sock_ptr, remote_ep]() {
                            HandleIncomingConnection(std::move(*sock_ptr), remote_ep);
                        });
                    }
                }
            }
        }

        if (snapshot_dirty) {
            PublishSnapshot();
        }
    }
}

void Session::RespondTransfer(std::uint64_t request_id, ReceiveDecision decision) {
    std::shared_ptr<PendingTransferSlot> slot;
    {
        std::scoped_lock lock(state_mu_);
        if (auto it = pending_transfer_slots_.find(request_id); it != pending_transfer_slots_.end()) {
            slot = it->second;
        }
    }
    if (!slot) {
        return;
    }
    {
        std::scoped_lock lk(slot->mu);
        slot->decision = std::move(decision);
        slot->resolved = true;
    }
    slot->cv.notify_all();
}

void Session::CancelTransfer(std::uint64_t transfer_id) {
    bool paused_cancelled = false;
    {
        std::scoped_lock lock(state_mu_);
        for (auto& rec : transfers_) {
            if (rec.snapshot.id == transfer_id) {
                if (rec.snapshot.status == TransferStatus::Paused) {
                    rec.snapshot.status = TransferStatus::Cancelled;
                    rec.snapshot.can_pause = false;
                    rec.snapshot.can_resume = false;
                    rec.snapshot.can_retry = false;
                    rec.snapshot.error_message = "Cancelled";
                    rec.source_paths.clear();
                    rec.custom_sources.reset();
                    if (pending_queue_store_) {
                        pending_queue_store_->Remove(transfer_id);
                    }
                    paused_cancelled = true;
                } else if (rec.cancel_flag) {
                    rec.cancel_flag->store(true, std::memory_order_release);
                }
                break;
            }
        }
    }
    if (paused_cancelled) {
        PublishSnapshot();
    }
    RespondTransfer(transfer_id, ReceiveDecision::Decline("Cancelled"));
}

Result<void> Session::PauseTransfer(std::uint64_t transfer_id) {
    std::scoped_lock lock(state_mu_);
    for (auto& rec : transfers_) {
        if (rec.snapshot.id == transfer_id) {
            if (rec.snapshot.direction != TransferDirection::Send ||
                (rec.snapshot.status != TransferStatus::Transferring &&
                 rec.snapshot.status != TransferStatus::PendingAccept) ||
                !rec.pause_flag) {
                return MakeError(ErrorCode::InvalidArgument, "Transfer cannot be paused");
            }
            rec.pause_flag->store(true, std::memory_order_release);
            return {};
        }
    }
    return MakeError(ErrorCode::NotFound, "Transfer not found");
}

Result<bool> Session::RemoveTrustedDevice(const Fingerprint& fp) {
    Result<bool> res = false;
    {
        std::scoped_lock lock(state_mu_);
        if (trust_store_) {
            res = trust_store_->Remove(fp);
        }
    }
    PublishSnapshot();
    return res;
}

void Session::SetDiscoverable(bool enabled) {
    discoverable_.store(enabled, std::memory_order_release);
    discovery_.SetDiscoverable(enabled);
    if (enabled) {
        discovery_.SendAnnounce();
    } else {
        discovery_.SendGoodbye();
    }
    PublishSnapshot();
}

Result<void> Session::AddPeerByIp(std::string_view ip, std::uint16_t port,
                                  std::string display_name,
                                  std::optional<Fingerprint> expected_fp) {
    auto parsed = IpAddress::Parse(ip);
    if (!parsed) {
        return std::unexpected(parsed.error());
    }
    if (port == 0U) {
        return MakeError(ErrorCode::InvalidArgument, "Port must be 1..65535");
    }
    {
        std::scoped_lock lock(state_mu_);
        if (peer_registry_) {
            peer_registry_->AddManualPeer(Endpoint{*parsed, port}, std::move(display_name),
                                          std::chrono::steady_clock::now(), expected_fp);
        }
    }
    discovery_.SendQueryTo(Endpoint{*parsed, settings_.discovery_port});
    PublishSnapshot();
    return {};
}

Result<void> Session::UpdateSettings(SessionSettings updated) {
    {
        std::scoped_lock lock(state_mu_);
        settings_.device_name = SanitizeDeviceName(updated.device_name);
        if (!updated.download_dir.empty() && updated.download_dir != settings_.download_dir) {
            settings_.download_dir = updated.download_dir;
            RefreshPartialCacheLocked();
        }
        settings_.stay_discoverable_in_tray = updated.stay_discoverable_in_tray;
        settings_.auto_accept_trusted = updated.auto_accept_trusted;
        settings_.clipboard_sync_enabled = updated.clipboard_sync_enabled;
        settings_.theme_mode = updated.theme_mode;
        settings_.send_speed_limit_bps = updated.send_speed_limit_bps;
        settings_.receive_speed_limit_bps = updated.receive_speed_limit_bps;
        if (send_limiter_) {
            send_limiter_->SetLimitBytesPerSecond(settings_.send_speed_limit_bps);
        }
        if (receive_limiter_) {
            receive_limiter_->SetLimitBytesPerSecond(settings_.receive_speed_limit_bps);
        }
        discovery_.SetDeviceName(settings_.device_name);
        if (auto save = SaveSettingsAtomic(settings_.data_dir / "settings.dat", settings_); !save) {
            return std::unexpected(save.error());
        }
    }
    discovery_.SendAnnounce();
    PublishSnapshot();
    return {};
}

void Session::ClearHistory() {
    {
        std::scoped_lock lock(state_mu_);
        if (history_store_) {
            history_store_->Clear();
        }
    }
    PublishSnapshot();
}

void Session::TriggerDiscoveryRefresh() {
    discovery_.RefreshInterfaces();
    discovery_.SendQuery();
    discovery_.SendAnnounce();
}

Endpoint Session::ResolveTargetEndpointLocked(
    const Endpoint& fallback, const std::optional<Fingerprint>& expected_fp) const noexcept {
    if (expected_fp.has_value() && *expected_fp != Fingerprint{} && peer_registry_) {
        for (const auto& p : peer_registry_->ListPeers()) {
            if (p.fingerprint == *expected_fp && p.tcp_endpoint.port != 0U) {
                return p.tcp_endpoint;
            }
        }
    }
    return fallback;
}

PartialCacheStats Session::PartialCacheStatsNow() const {
    std::scoped_lock lock(state_mu_);
    if (settings_.require_external_sinks || settings_.download_dir.empty()) {
        return {};
    }
    return InspectPartialCache(settings_.download_dir);
}

PartialCacheStats Session::ClearPartialCache() {
    {
        std::scoped_lock lock(state_mu_);
        if (!settings_.require_external_sinks && !settings_.download_dir.empty()) {
            pigeon::ClearPartialCache(settings_.download_dir);
        }
        if (completed_resume_store_) {
            completed_resume_store_->Clear();
        }
        if (recv_checkpoint_store_) {
            recv_checkpoint_store_->Clear();
        }
        cached_partial_cache_ = {};
    }
    PublishSnapshot();
    return {};
}

} // namespace pigeon

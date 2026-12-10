#include "session/session.hpp"

#include "protocol/message_codec.hpp"
#include "protocol/secure_channel.hpp"
#include "transfer/file_sink.hpp"
#include "transfer/sender.hpp"
#include "trust/pairing_code.hpp"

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
    if (logs_.size() > 500U) {
        logs_.erase(logs_.begin(), logs_.begin() + static_cast<std::ptrdiff_t>(logs_.size() - 500U));
    }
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
        snap->running = running_.load(std::memory_order_acquire);
        snap->auto_copy_seq = auto_copy_seq_;
        snap->auto_copy_text = auto_copy_text_;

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
        snap->logs = logs_;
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
        peer_registry_ = std::make_unique<PeerRegistry>(identity_.fingerprint);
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

    // Cancel all active transfers and unblock any waiting prompts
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

void Session::HandleIncomingConnection(NativeSocket client_sock, Endpoint remote_ep) {
    DeviceIdentity id;
    std::filesystem::path download_dir;
    bool auto_accept_trusted = true;
    bool require_external_sinks = false;
    {
        std::scoped_lock lock(state_mu_);
        id = identity_;
        download_dir = settings_.download_dir;
        auto_accept_trusted = settings_.auto_accept_trusted;
        require_external_sinks = settings_.require_external_sinks;
    }

    auto ch_res =
        SecureChannel::Handshake(std::move(client_sock), NoiseRole::Responder, id.keypair);
    if (!ch_res) {
        {
            std::scoped_lock lock(state_mu_);
            AppendLog(LogLevel::Warning,
                      std::format("Incoming handshake failed from {}: {}", remote_ep.ToString(),
                                  ch_res.error().message));
        }
        PublishSnapshot();
        return;
    }
    auto channel = std::move(*ch_res);
    const Fingerprint remote_fp = channel.RemoteFingerprint();

    auto first = TransferReceiver::ReceiveNextMessage(channel);
    if (!first) {
        return;
    }

    if (auto* pair_prop = std::get_if<PairProposalMessage>(&*first)) {
        HandleIncomingPair(channel, std::move(*pair_prop), remote_ep);
        return;
    }

    if (auto* text_offer = std::get_if<TextOfferMessage>(&*first)) {
        HandleIncomingText(channel, std::move(*text_offer), remote_ep);
        return;
    }

    auto* offer = std::get_if<OfferMessage>(&*first);
    if (offer == nullptr) {
        return;
    }

    const std::uint64_t transfer_id = next_id_.fetch_add(1U, std::memory_order_relaxed);
    auto cancel_flag = std::make_shared<std::atomic<bool>>(false);
    const std::string sender_name = offer->manifest.sender_name;
    const std::size_t file_count = offer->manifest.FileCount();
    const std::uint64_t total_bytes = offer->manifest.TotalBytes();
    const auto manifest_entries = offer->manifest.entries;

    {
        std::scoped_lock lock(state_mu_);
        std::erase_if(transfers_, [&](const ActiveTransferRecord& rec) {
            return rec.snapshot.direction == TransferDirection::Receive &&
                   rec.snapshot.status == TransferStatus::Paused &&
                   rec.snapshot.peer_fingerprint == remote_fp &&
                   rec.snapshot.file_count == file_count &&
                   rec.snapshot.total_bytes == total_bytes;
        });
        transfers_.insert(transfers_.begin(),
                          ActiveTransferRecord{
                              .snapshot =
                                  TransferSnapshot{
                                      .id = transfer_id,
                                      .direction = TransferDirection::Receive,
                                      .peer_name = sender_name,
                                      .peer_fingerprint = remote_fp,
                                      .status = TransferStatus::PendingAccept,
                                      .current_file = {},
                                      .current_file_index = 0,
                                      .file_count = file_count,
                                      .bytes_transferred = 0,
                                      .total_bytes = total_bytes,
                                      .speed_bps = 0.0,
                                      .eta_seconds = -1,
                                      .retry_attempt = 0,
                                      .can_retry = false,
                                      .can_pause = false,
                                      .can_resume = false,
                                      .error_message = {},
                                      .is_text = false,
                                      .text_content = {},
                                      .files = manifest_entries,
                                      .saved_paths = {},
                                  },
                              .cancel_flag = cancel_flag,
                              .pause_flag = nullptr,
                              .target = {},
                              .expected_fp = std::nullopt,
                              .source_paths = {},
                              .custom_manifest = {},
                              .custom_sources = nullptr,
                          });
        AppendLog(LogLevel::Info, std::format("Incoming offer from '{}' ({} files, {} bytes)",
                                              sender_name, file_count, total_bytes));
    }
    PublishSnapshot();

    auto on_offer = [&](const TransferManifest& m, const Fingerprint& fp,
                        const Sha256Digest& hs_hash) -> ReceiveDecision {
        bool is_trusted = false;
        {
            std::scoped_lock lock(state_mu_);
            is_trusted = trust_store_ && trust_store_->IsTrusted(fp);
        }
        if (is_trusted && auto_accept_trusted && !require_external_sinks) {
            {
                std::scoped_lock lock(state_mu_);
                for (auto& rec : transfers_) {
                    if (rec.snapshot.id == transfer_id) {
                        rec.snapshot.status = TransferStatus::Transferring;
                        break;
                    }
                }
                AppendLog(LogLevel::Info,
                          std::format("Auto-accepted trusted transfer from '{}'", m.sender_name));
            }
            PublishSnapshot();
            return ReceiveDecision::Accept();
        }

        auto slot = std::make_shared<PendingTransferSlot>();
        {
            std::scoped_lock lock(state_mu_);
            pending_transfer_slots_[transfer_id] = slot;
            pending_requests_.push_back(PendingRequestSnapshot{
                .request_id = transfer_id,
                .is_pair_request = false,
                .is_text_request = false,
                .trusted = is_trusted,
                .peer_name = m.sender_name,
                .peer_fingerprint = fp,
                .handshake_hash = hs_hash,
                .pairing_code = FormatPairingCode(hs_hash),
                .text_content = {},
                .manifest = m,
            });
        }
        PublishSnapshot();

        ReceiveDecision dec = ReceiveDecision::Decline("Timed out");
        {
            std::unique_lock lk(slot->mu);
            if (slot->cv.wait_for(lk, std::chrono::minutes(2), [&] { return slot->resolved; })) {
                dec = std::move(slot->decision);
            }
        }

        {
            std::scoped_lock lock(state_mu_);
            pending_transfer_slots_.erase(transfer_id);
            std::erase_if(pending_requests_,
                          [&](const PendingRequestSnapshot& r) { return r.request_id == transfer_id; });
            for (auto& rec : transfers_) {
                if (rec.snapshot.id == transfer_id) {
                    rec.snapshot.status =
                        dec.accepted ? TransferStatus::Transferring : TransferStatus::Declined;
                    break;
                }
            }
        }
        PublishSnapshot();
        return dec;
    };

    auto last_pub = std::chrono::steady_clock::now();
    auto on_progress = [&](const TransferProgress& prog) {
        const auto now = std::chrono::steady_clock::now();
        const bool should_pub = (now - last_pub) >= std::chrono::milliseconds(100) ||
                                prog.bytes_transferred == prog.total_bytes;
        if (!should_pub) {
            return;
        }
        last_pub = now;
        {
            std::scoped_lock lock(state_mu_);
            for (auto& rec : transfers_) {
                if (rec.snapshot.id == transfer_id) {
                    rec.snapshot.status = TransferStatus::Transferring;
                    rec.snapshot.current_file = prog.current_file_name;
                    rec.snapshot.current_file_index = prog.current_file_index;
                    rec.snapshot.bytes_transferred = prog.bytes_transferred;
                    rec.snapshot.speed_bps = prog.bytes_per_second;
                    rec.snapshot.eta_seconds = prog.eta_seconds;
                    break;
                }
            }
        }
        PublishSnapshot();
    };

    auto recv_res = TransferReceiver::ReceiveAfterOffer(channel, std::move(*offer), download_dir,
                                                        on_offer, on_progress, *cancel_flag);

    {
        std::scoped_lock lock(state_mu_);
        TransferStatus final_status = TransferStatus::Completed;
        std::string err_msg;
        std::vector<std::filesystem::path> saved;
        if (recv_res.has_value()) {
            saved = std::move(recv_res->saved_paths);
            AppendLog(LogLevel::Info,
                      std::format("Received {} files from '{}'", file_count, sender_name));
        } else {
            if (recv_res.error().code == ErrorCode::Declined) {
                final_status = TransferStatus::Declined;
            } else if (recv_res.error().code == ErrorCode::Cancelled) {
                final_status = TransferStatus::Cancelled;
            } else if (recv_res.error().code == ErrorCode::Paused) {
                final_status = TransferStatus::Paused;
            } else {
                final_status = TransferStatus::Failed;
            }
            if (final_status == TransferStatus::Paused) {
                AppendLog(LogLevel::Info, std::format("Paused receive from '{}'", sender_name));
            } else {
                err_msg = recv_res.error().message;
                AppendLog(LogLevel::Warning,
                          std::format("Receive from '{}' ended: {}", sender_name, err_msg));
            }
        }

        if (history_store_ && final_status != TransferStatus::Paused) {
            std::string first_saved;
            if (!saved.empty()) {
                const auto u8 = saved.front().u8string();
                first_saved.assign(reinterpret_cast<const char*>(u8.data()), u8.size());
            }
            history_store_->Add(HistoryEntry{
                .id = transfer_id,
                .direction = TransferDirection::Receive,
                .peer_name = sender_name,
                .peer_fingerprint = remote_fp,
                .file_count = file_count,
                .total_bytes = total_bytes,
                .status = final_status,
                .timestamp_unix = NowUnix(),
                .summary = std::format("{} files", file_count),
                .error_message = err_msg,
                .is_text = false,
                .primary_path = std::move(first_saved),
                .text_content = {},
            });
        }
        for (auto& rec : transfers_) {
            if (rec.snapshot.id == transfer_id) {
                rec.snapshot.status = final_status;
                rec.snapshot.speed_bps = 0.0;
                rec.snapshot.eta_seconds = -1;
                rec.snapshot.error_message = err_msg;
                if (final_status == TransferStatus::Completed) {
                    rec.snapshot.bytes_transferred = rec.snapshot.total_bytes;
                }
                rec.snapshot.saved_paths = std::move(saved);
                break;
            }
        }
    }
    PublishSnapshot();
}

void Session::HandleIncomingText(SecureChannel& channel, TextOfferMessage offer,
                                 const Endpoint& remote_ep) {
    (void)remote_ep;
    const std::uint64_t transfer_id = next_id_.fetch_add(1U, std::memory_order_relaxed);
    const Fingerprint remote_fp = channel.RemoteFingerprint();
    const std::string sender_name = offer.sender_name.empty() ? "Unknown" : offer.sender_name;
    const std::uint64_t text_bytes = offer.text.size();

    bool is_trusted = false;
    bool auto_accept_trusted = true;
    {
        std::scoped_lock lock(state_mu_);
        is_trusted = trust_store_ && trust_store_->IsTrusted(remote_fp);
        auto_accept_trusted = settings_.auto_accept_trusted;
    }

    bool accepted = false;
    std::string decline_reason = "Declined";
    if (is_trusted && auto_accept_trusted) {
        accepted = true;
    } else {
        auto slot = std::make_shared<PendingTransferSlot>();
        {
            std::scoped_lock lock(state_mu_);
            pending_transfer_slots_[transfer_id] = slot;
            pending_requests_.push_back(PendingRequestSnapshot{
                .request_id = transfer_id,
                .is_pair_request = false,
                .is_text_request = true,
                .trusted = is_trusted,
                .peer_name = sender_name,
                .peer_fingerprint = remote_fp,
                .handshake_hash = channel.HandshakeHash(),
                .pairing_code = FormatPairingCode(channel.HandshakeHash()),
                .text_content = offer.text,
                .manifest = {},
            });
            AppendLog(LogLevel::Info,
                      std::format("Incoming text from '{}' ({} bytes)", sender_name, text_bytes));
        }
        PublishSnapshot();

        {
            std::unique_lock lk(slot->mu);
            if (slot->cv.wait_for(lk, std::chrono::minutes(2), [&] { return slot->resolved; })) {
                accepted = slot->decision.accepted;
                decline_reason = slot->decision.decline_reason;
            } else {
                decline_reason = "Timed out";
            }
        }

        {
            std::scoped_lock lock(state_mu_);
            pending_transfer_slots_.erase(transfer_id);
            std::erase_if(pending_requests_,
                          [&](const PendingRequestSnapshot& r) { return r.request_id == transfer_id; });
        }
    }

    if (accepted) {
        if (auto enc = EncodeMessage(AcceptMessage{}); enc.has_value()) {
            (void)channel.Send(*enc);
        }
    } else {
        if (auto enc = EncodeMessage(DeclineMessage{.reason = decline_reason}); enc.has_value()) {
            (void)channel.Send(*enc);
        }
    }

    const TransferStatus final_status =
        accepted ? TransferStatus::Completed : TransferStatus::Declined;
    {
        std::scoped_lock lock(state_mu_);
        transfers_.insert(transfers_.begin(),
                          ActiveTransferRecord{
                              .snapshot =
                                  TransferSnapshot{
                                      .id = transfer_id,
                                      .direction = TransferDirection::Receive,
                                      .peer_name = sender_name,
                                      .peer_fingerprint = remote_fp,
                                      .status = final_status,
                                      .current_file = "Text snippet",
                                      .current_file_index = 0,
                                      .file_count = 1,
                                      .bytes_transferred = accepted ? text_bytes : 0U,
                                      .total_bytes = text_bytes,
                                      .speed_bps = 0.0,
                                      .eta_seconds = -1,
                                      .retry_attempt = 0,
                                      .can_retry = false,
                                      .can_pause = false,
                                      .can_resume = false,
                                      .error_message = accepted ? std::string{} : decline_reason,
                                      .is_text = true,
                                      .text_content = offer.text,
                                      .files = {},
                                      .saved_paths = {},
                                  },
                              .cancel_flag = nullptr,
                              .pause_flag = nullptr,
                              .target = {},
                              .expected_fp = std::nullopt,
                              .source_paths = {},
                              .custom_manifest = {},
                              .custom_sources = nullptr,
                          });
        if (accepted && is_trusted && auto_accept_trusted) {
            ++auto_copy_seq_;
            auto_copy_text_ = offer.text;
            AppendLog(LogLevel::Info,
                      std::format("Auto-copied text from '{}' ({} bytes)", sender_name, text_bytes));
        } else if (accepted) {
            AppendLog(LogLevel::Info,
                      std::format("Received text from '{}' ({} bytes)", sender_name, text_bytes));
        }
        if (history_store_) {
            history_store_->Add(HistoryEntry{
                .id = transfer_id,
                .direction = TransferDirection::Receive,
                .peer_name = sender_name,
                .peer_fingerprint = remote_fp,
                .file_count = 1,
                .total_bytes = text_bytes,
                .status = final_status,
                .timestamp_unix = NowUnix(),
                .summary = "Text snippet",
                .error_message = accepted ? std::string{} : decline_reason,
                .is_text = true,
                .primary_path = {},
                .text_content = offer.text,
            });
        }
    }
    PublishSnapshot();
}

void Session::HandleIncomingPair(SecureChannel& channel, PairProposalMessage proposal,
                                 const Endpoint& remote_ep) {
    const std::uint64_t req_id = next_id_.fetch_add(1U, std::memory_order_relaxed);
    const Fingerprint remote_fp = channel.RemoteFingerprint();
    const std::string code = FormatPairingCode(channel.HandshakeHash());
    auto slot = std::make_shared<PendingPairSlot>();

    {
        std::scoped_lock lock(state_mu_);
        pending_pair_slots_[req_id] = slot;
        pending_requests_.push_back(PendingRequestSnapshot{
            .request_id = req_id,
            .is_pair_request = true,
            .is_text_request = false,
            .trusted = false,
            .peer_name = proposal.device_name,
            .peer_fingerprint = remote_fp,
            .handshake_hash = channel.HandshakeHash(),
            .pairing_code = code,
            .text_content = {},
            .manifest = {},
        });
        AppendLog(LogLevel::Info,
                  std::format("Incoming pair request from '{}' (code {})", proposal.device_name, code));
    }
    PublishSnapshot();

    bool local_accepted = false;
    {
        std::unique_lock lk(slot->mu);
        if (slot->cv.wait_for(lk, std::chrono::minutes(2), [&] { return slot->resolved; })) {
            local_accepted = slot->accepted;
        }
    }

    {
        std::scoped_lock lock(state_mu_);
        pending_pair_slots_.erase(req_id);
        std::erase_if(pending_requests_,
                      [&](const PendingRequestSnapshot& r) { return r.request_id == req_id; });
    }

    auto confirm_enc = EncodeMessage(PairConfirmMessage{.accepted = local_accepted});
    if (confirm_enc) {
        (void)channel.Send(*confirm_enc);
    }

    bool peer_accepted = false;
    if (local_accepted) {
        if (auto peer_frame = channel.Receive(); peer_frame.has_value()) {
            if (auto dec = DecodeMessage(*peer_frame); dec.has_value()) {
                if (const auto* pc = std::get_if<PairConfirmMessage>(&*dec)) {
                    peer_accepted = pc->accepted;
                }
            }
        }
    }

    {
        std::scoped_lock lock(state_mu_);
        if (local_accepted && peer_accepted && trust_store_) {
            (void)trust_store_->AddOrUpdate(remote_fp, proposal.device_name, NowUnix());
            if (peer_registry_) {
                peer_registry_->UpdatePeerIdentity(remote_ep, remote_fp, proposal.device_name,
                                                   DevicePlatform::Unknown,
                                                   std::chrono::steady_clock::now());
            }
            AppendLog(LogLevel::Info, std::format("Paired with '{}'", proposal.device_name));
        } else {
            AppendLog(LogLevel::Info,
                      std::format("Pairing with '{}' cancelled or declined", proposal.device_name));
        }
    }
    PublishSnapshot();
}

Result<std::uint64_t> Session::SendFiles(const Endpoint& target,
                                         std::optional<Fingerprint> expected_fp,
                                         std::string peer_name,
                                         std::vector<std::filesystem::path> paths) {
    if (!running_.load(std::memory_order_acquire) || !workers_) {
        return MakeError(ErrorCode::InvalidArgument, "Session is not running");
    }

    std::string local_name;
    {
        std::scoped_lock lock(state_mu_);
        local_name = settings_.device_name;
    }

    auto built = BuildManifestFromPaths(paths, local_name);
    if (!built) {
        return std::unexpected(built.error());
    }

    const std::uint64_t transfer_id = next_id_.fetch_add(1U, std::memory_order_relaxed);
    auto cancel_flag = std::make_shared<std::atomic<bool>>(false);
    auto pause_flag = std::make_shared<std::atomic<bool>>(false);
    const std::size_t file_count = built->manifest.FileCount();
    const std::uint64_t total_bytes = built->manifest.TotalBytes();
    std::vector<std::filesystem::path> saved_paths;
    if (!built->file_paths.empty()) {
        saved_paths.push_back(built->file_paths.front());
    }

    {
        std::scoped_lock lock(state_mu_);
        transfers_.insert(transfers_.begin(),
                          ActiveTransferRecord{
                              .snapshot =
                                  TransferSnapshot{
                                      .id = transfer_id,
                                      .direction = TransferDirection::Send,
                                      .peer_name = peer_name,
                                      .peer_fingerprint = expected_fp.value_or(Fingerprint{}),
                                      .status = TransferStatus::PendingAccept,
                                      .current_file = {},
                                      .current_file_index = 0,
                                      .file_count = file_count,
                                      .bytes_transferred = 0,
                                      .total_bytes = total_bytes,
                                      .speed_bps = 0.0,
                                      .eta_seconds = -1,
                                      .retry_attempt = 0,
                                      .can_retry = false,
                                      .can_pause = true,
                                      .can_resume = false,
                                      .error_message = {},
                                      .is_text = false,
                                      .text_content = {},
                                      .files = std::move(built->manifest.entries),
                                      .saved_paths = std::move(saved_paths),
                                  },
                              .cancel_flag = cancel_flag,
                              .pause_flag = pause_flag,
                              .target = target,
                              .expected_fp = expected_fp,
                              .source_paths = paths,
                              .custom_manifest = {},
                              .custom_sources = nullptr,
                          });
        AppendLog(LogLevel::Info, std::format("Sending {} files ({} bytes) to '{}'", file_count,
                                              total_bytes, peer_name));
    }
    PublishSnapshot();

    EnqueueSendFiles(transfer_id, target, expected_fp, std::move(peer_name), std::move(paths));
    return transfer_id;
}

Result<std::uint64_t> Session::RetryTransfer(std::uint64_t transfer_id) {
    if (!running_.load(std::memory_order_acquire) || !workers_) {
        return MakeError(ErrorCode::InvalidArgument, "Session is not running");
    }

    Endpoint target{};
    std::optional<Fingerprint> expected_fp;
    std::string peer_name;
    std::vector<std::filesystem::path> source_paths;
    TransferManifest custom_manifest;
    std::shared_ptr<std::vector<std::unique_ptr<FileSource>>> custom_sources;
    {
        std::scoped_lock lock(state_mu_);
        ActiveTransferRecord* found = nullptr;
        for (auto& rec : transfers_) {
            if (rec.snapshot.id == transfer_id) {
                found = &rec;
                break;
            }
        }
        if (found == nullptr) {
            return MakeError(ErrorCode::NotFound, "Transfer not found");
        }
        if (found->snapshot.direction != TransferDirection::Send ||
            (found->source_paths.empty() && !found->custom_sources) ||
            found->snapshot.status == TransferStatus::Completed ||
            found->snapshot.status == TransferStatus::Transferring ||
            found->snapshot.status == TransferStatus::PendingAccept) {
            return MakeError(ErrorCode::InvalidArgument, "Transfer cannot be retried");
        }
        found->cancel_flag = std::make_shared<std::atomic<bool>>(false);
        found->pause_flag = std::make_shared<std::atomic<bool>>(false);
        found->snapshot.status = TransferStatus::PendingAccept;
        found->snapshot.bytes_transferred = 0;
        found->snapshot.speed_bps = 0.0;
        found->snapshot.eta_seconds = -1;
        found->snapshot.retry_attempt = 0;
        found->snapshot.can_retry = false;
        found->snapshot.can_pause = true;
        found->snapshot.can_resume = false;
        found->snapshot.error_message.clear();
        target = found->target;
        expected_fp = found->expected_fp;
        peer_name = found->snapshot.peer_name;
        source_paths = found->source_paths;
        custom_manifest = found->custom_manifest;
        custom_sources = found->custom_sources;
        AppendLog(LogLevel::Info,
                  std::format("Retrying transfer {} to '{}'", transfer_id, peer_name));
    }
    PublishSnapshot();

    if (custom_sources) {
        EnqueueSendCustomSources(transfer_id, target, expected_fp, std::move(peer_name),
                                 std::move(custom_manifest), std::move(custom_sources));
    } else {
        EnqueueSendFiles(transfer_id, target, expected_fp, std::move(peer_name),
                         std::move(source_paths));
    }
    return transfer_id;
}

void Session::EnqueueSendFiles(std::uint64_t transfer_id, Endpoint target,
                               std::optional<Fingerprint> expected_fp,
                               std::string peer_name,
                               std::vector<std::filesystem::path> paths) {
    (void)workers_->Enqueue([this, transfer_id, target, expected_fp, peer_name = std::move(peer_name),
                             paths = std::move(paths)]() mutable {
        DeviceIdentity id;
        std::string local_name;
        std::shared_ptr<std::atomic<bool>> cancel_flag;
        std::shared_ptr<std::atomic<bool>> pause_flag;
        {
            std::scoped_lock lock(state_mu_);
            id = identity_;
            local_name = settings_.device_name;
            for (const auto& rec : transfers_) {
                if (rec.snapshot.id == transfer_id) {
                    cancel_flag = rec.cancel_flag;
                    pause_flag = rec.pause_flag;
                    break;
                }
            }
        }
        if (!cancel_flag) {
            cancel_flag = std::make_shared<std::atomic<bool>>(false);
        }
        if (!pause_flag) {
            pause_flag = std::make_shared<std::atomic<bool>>(false);
        }

        auto finish_paused = [&]() {
            {
                std::scoped_lock lock(state_mu_);
                for (auto& rec : transfers_) {
                    if (rec.snapshot.id == transfer_id) {
                        rec.snapshot.status = TransferStatus::Paused;
                        rec.snapshot.speed_bps = 0.0;
                        rec.snapshot.eta_seconds = -1;
                        rec.snapshot.retry_attempt = 0;
                        rec.snapshot.can_retry = false;
                        rec.snapshot.can_pause = false;
                        rec.snapshot.can_resume = true;
                        rec.snapshot.error_message.clear();
                        break;
                    }
                }
                AppendLog(LogLevel::Info, std::format("Paused send to '{}'", peer_name));
            }
            PublishSnapshot();
        };

        auto finish_with_error = [&](ErrorCode code, std::string msg, Fingerprint remote_fp,
                                     std::size_t file_count, std::uint64_t total_bytes) {
            TransferStatus st = TransferStatus::Failed;
            if (code == ErrorCode::Declined) {
                st = TransferStatus::Declined;
            } else if (code == ErrorCode::Cancelled) {
                st = TransferStatus::Cancelled;
            }
            {
                std::scoped_lock lock(state_mu_);
                for (auto& rec : transfers_) {
                    if (rec.snapshot.id == transfer_id) {
                        rec.snapshot.status = st;
                        rec.snapshot.speed_bps = 0.0;
                        rec.snapshot.eta_seconds = -1;
                        rec.snapshot.retry_attempt = 0;
                        rec.snapshot.can_retry = (st == TransferStatus::Failed);
                        rec.snapshot.can_pause = false;
                        rec.snapshot.can_resume = false;
                        rec.snapshot.error_message = msg;
                        if (st != TransferStatus::Failed) {
                            rec.source_paths.clear();
                        }
                        break;
                    }
                }
                AppendLog(LogLevel::Warning,
                          std::format("Send to '{}' ended: {}", peer_name, msg));
                if (history_store_) {
                    history_store_->Add(HistoryEntry{
                        .id = transfer_id,
                        .direction = TransferDirection::Send,
                        .peer_name = peer_name,
                        .peer_fingerprint = remote_fp,
                        .file_count = file_count,
                        .total_bytes = total_bytes,
                        .status = st,
                        .timestamp_unix = NowUnix(),
                        .summary = std::format("{} files", file_count),
                        .error_message = msg,
                        .is_text = false,
                        .primary_path = {},
                        .text_content = {},
                    });
                }
            }
            PublishSnapshot();
        };

        constexpr std::uint32_t kMaxAutoRetries = 3;
        for (std::uint32_t attempt = 0; attempt <= kMaxAutoRetries; ++attempt) {
            if (cancel_flag->load(std::memory_order_acquire) ||
                !running_.load(std::memory_order_acquire)) {
                finish_with_error(ErrorCode::Cancelled, "Cancelled",
                                  expected_fp.value_or(Fingerprint{}), paths.size(), 0U);
                return;
            }

            auto built = BuildManifestFromPaths(paths, local_name);
            if (!built) {
                finish_with_error(built.error().code, built.error().message,
                                  expected_fp.value_or(Fingerprint{}), paths.size(), 0U);
                return;
            }
            std::vector<std::unique_ptr<FileSource>> sources;
            sources.reserve(built->file_paths.size());
            std::optional<Error> open_err;
            for (const auto& p : built->file_paths) {
                auto src = PathFileSource::Open(p);
                if (!src) {
                    open_err = src.error();
                    break;
                }
                sources.push_back(std::make_unique<PathFileSource>(std::move(*src)));
            }
            if (open_err.has_value()) {
                finish_with_error(open_err->code, open_err->message,
                                  expected_fp.value_or(Fingerprint{}), built->manifest.FileCount(),
                                  built->manifest.TotalBytes());
                return;
            }

            const std::size_t file_count = built->manifest.FileCount();
            const std::uint64_t total_bytes = built->manifest.TotalBytes();
            Fingerprint remote_fp = expected_fp.value_or(Fingerprint{});
            std::optional<Error> attempt_err;

            auto sock = NativeSocket::CreateTcp(target.ip.IsV6());
            if (!sock) {
                attempt_err = sock.error();
            } else if (auto c = sock->Connect(target); !c) {
                attempt_err = c.error();
            } else {
                auto ch = SecureChannel::Handshake(std::move(*sock), NoiseRole::Initiator,
                                                   id.keypair);
                if (!ch) {
                    attempt_err = ch.error();
                } else {
                    remote_fp = ch->RemoteFingerprint();
                    if (expected_fp.has_value() && *expected_fp != Fingerprint{} &&
                        remote_fp != *expected_fp) {
                        finish_with_error(
                            ErrorCode::CryptoError,
                            "Peer identity key does not match discovered fingerprint", remote_fp,
                            file_count, total_bytes);
                        return;
                    }

                    auto last_pub = std::chrono::steady_clock::now();
                    auto on_progress = [&](const TransferProgress& prog) {
                        const auto now = std::chrono::steady_clock::now();
                        if ((now - last_pub) < std::chrono::milliseconds(100) &&
                            prog.bytes_transferred != prog.total_bytes) {
                            return;
                        }
                        last_pub = now;
                        {
                            std::scoped_lock lock(state_mu_);
                            for (auto& rec : transfers_) {
                                if (rec.snapshot.id == transfer_id) {
                                    rec.snapshot.status = TransferStatus::Transferring;
                                    rec.snapshot.peer_fingerprint = remote_fp;
                                    rec.snapshot.current_file = prog.current_file_name;
                                    rec.snapshot.current_file_index = prog.current_file_index;
                                    rec.snapshot.bytes_transferred = prog.bytes_transferred;
                                    rec.snapshot.speed_bps = prog.bytes_per_second;
                                    rec.snapshot.eta_seconds = prog.eta_seconds;
                                    rec.snapshot.retry_attempt = 0;
                                    break;
                                }
                            }
                        }
                        PublishSnapshot();
                    };

                    auto send_res = TransferSender::Send(*ch, built->manifest, sources, on_progress,
                                                         *cancel_flag, pause_flag.get());
                    if (send_res) {
                        {
                            std::scoped_lock lock(state_mu_);
                            for (auto& rec : transfers_) {
                                if (rec.snapshot.id == transfer_id) {
                                    rec.snapshot.status = TransferStatus::Completed;
                                    rec.snapshot.peer_fingerprint = remote_fp;
                                    rec.snapshot.bytes_transferred = rec.snapshot.total_bytes;
                                    rec.snapshot.speed_bps = 0.0;
                                    rec.snapshot.eta_seconds = -1;
                                    rec.snapshot.retry_attempt = 0;
                                    rec.snapshot.can_retry = false;
                                    rec.snapshot.can_pause = false;
                                    rec.snapshot.can_resume = false;
                                    rec.source_paths.clear();
                                    break;
                                }
                            }
                            AppendLog(LogLevel::Info,
                                      std::format("Completed send to '{}' ({} files)", peer_name,
                                                  file_count));
                            if (history_store_) {
                                history_store_->Add(HistoryEntry{
                                    .id = transfer_id,
                                    .direction = TransferDirection::Send,
                                    .peer_name = peer_name,
                                    .peer_fingerprint = remote_fp,
                                    .file_count = file_count,
                                    .total_bytes = total_bytes,
                                    .status = TransferStatus::Completed,
                                    .timestamp_unix = NowUnix(),
                                    .summary = std::format("{} files", file_count),
                                    .error_message = {},
                                    .is_text = false,
                                    .primary_path = {},
                                    .text_content = {},
                                });
                            }
                        }
                        PublishSnapshot();
                        return;
                    }
                    attempt_err = send_res.error();
                    if (attempt_err->code == ErrorCode::Paused) {
                        finish_paused();
                        return;
                    }
                }
            }

            const ErrorCode code = attempt_err->code;
            const bool retryable =
                (code == ErrorCode::NetworkError || code == ErrorCode::Timeout) &&
                !cancel_flag->load(std::memory_order_acquire) &&
                running_.load(std::memory_order_acquire) && attempt < kMaxAutoRetries;
            if (!retryable) {
                finish_with_error(code, attempt_err->message, remote_fp, file_count, total_bytes);
                return;
            }

            const std::uint32_t next_attempt = attempt + 1;
            {
                std::scoped_lock lock(state_mu_);
                for (auto& rec : transfers_) {
                    if (rec.snapshot.id == transfer_id) {
                        rec.snapshot.status = TransferStatus::Transferring;
                        rec.snapshot.retry_attempt = next_attempt;
                        rec.snapshot.speed_bps = 0.0;
                        rec.snapshot.eta_seconds = -1;
                        rec.snapshot.error_message = attempt_err->message;
                        break;
                    }
                }
                AppendLog(LogLevel::Warning,
                          std::format("Connection lost sending to '{}' ({}); reconnecting ({}/{})",
                                      peer_name, attempt_err->message, next_attempt,
                                      kMaxAutoRetries));
            }
            PublishSnapshot();

            const auto delay = std::chrono::seconds(2 << attempt);
            for (auto waited = std::chrono::milliseconds(0); waited < delay;
                 waited += std::chrono::milliseconds(100)) {
                if (cancel_flag->load(std::memory_order_acquire) ||
                    !running_.load(std::memory_order_acquire)) {
                    finish_with_error(ErrorCode::Cancelled, "Cancelled", remote_fp, file_count,
                                      total_bytes);
                    return;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
        }
    });
}

Result<std::uint64_t> Session::SendText(const Endpoint& target,
                                        std::optional<Fingerprint> expected_fp,
                                        std::string peer_name, std::string text) {
    if (!running_.load(std::memory_order_acquire) || !workers_) {
        return MakeError(ErrorCode::InvalidArgument, "Session is not running");
    }
    if (text.empty() || text.size() > kMaxTextMessageBytes) {
        return MakeError(ErrorCode::InvalidArgument, "Text must be 1..60 KiB");
    }

    const std::uint64_t transfer_id = next_id_.fetch_add(1U, std::memory_order_relaxed);
    const std::uint64_t text_bytes = text.size();

    {
        std::scoped_lock lock(state_mu_);
        transfers_.insert(transfers_.begin(),
                          ActiveTransferRecord{
                              .snapshot =
                                  TransferSnapshot{
                                      .id = transfer_id,
                                      .direction = TransferDirection::Send,
                                      .peer_name = peer_name,
                                      .peer_fingerprint = expected_fp.value_or(Fingerprint{}),
                                      .status = TransferStatus::PendingAccept,
                                      .current_file = "Text snippet",
                                      .current_file_index = 0,
                                      .file_count = 1,
                                      .bytes_transferred = 0,
                                      .total_bytes = text_bytes,
                                      .speed_bps = 0.0,
                                      .eta_seconds = -1,
                                      .retry_attempt = 0,
                                      .can_retry = false,
                                      .can_pause = false,
                                      .can_resume = false,
                                      .error_message = {},
                                      .is_text = true,
                                      .text_content = text,
                                      .files = {},
                                      .saved_paths = {},
                                  },
                              .cancel_flag = nullptr,
                              .pause_flag = nullptr,
                              .target = {},
                              .expected_fp = std::nullopt,
                              .source_paths = {},
                              .custom_manifest = {},
                              .custom_sources = nullptr,
                          });
        AppendLog(LogLevel::Info,
                  std::format("Sending text ({} bytes) to '{}'", text_bytes, peer_name));
    }
    PublishSnapshot();

    (void)workers_->Enqueue(
        [this, transfer_id, target, expected_fp, peer_name, text = std::move(text)]() mutable {
            DeviceIdentity id;
            std::string local_name;
            {
                std::scoped_lock lock(state_mu_);
                id = identity_;
                local_name = settings_.device_name;
            }

            auto finish_text = [&](TransferStatus st, std::string err_msg, Fingerprint remote_fp) {
                {
                    std::scoped_lock lock(state_mu_);
                    for (auto& rec : transfers_) {
                        if (rec.snapshot.id == transfer_id) {
                            rec.snapshot.status = st;
                            rec.snapshot.peer_fingerprint = remote_fp;
                            if (st == TransferStatus::Completed) {
                                rec.snapshot.bytes_transferred = rec.snapshot.total_bytes;
                            }
                            rec.snapshot.error_message = err_msg;
                            break;
                        }
                    }
                    if (st == TransferStatus::Completed) {
                        AppendLog(LogLevel::Info, std::format("Sent text to '{}'", peer_name));
                    } else {
                        AppendLog(LogLevel::Warning,
                                  std::format("Text send to '{}' ended: {}", peer_name, err_msg));
                    }
                    if (history_store_) {
                        history_store_->Add(HistoryEntry{
                            .id = transfer_id,
                            .direction = TransferDirection::Send,
                            .peer_name = peer_name,
                            .peer_fingerprint = remote_fp,
                            .file_count = 1,
                            .total_bytes = text.size(),
                            .status = st,
                            .timestamp_unix = NowUnix(),
                            .summary = "Text snippet",
                            .error_message = err_msg,
                            .is_text = true,
                            .primary_path = {},
                            .text_content = text,
                        });
                    }
                }
                PublishSnapshot();
            };

            auto sock = NativeSocket::CreateTcp(target.ip.IsV6());
            if (!sock) {
                finish_text(TransferStatus::Failed, sock.error().message,
                            expected_fp.value_or(Fingerprint{}));
                return;
            }
            if (auto c = sock->Connect(target); !c) {
                finish_text(TransferStatus::Failed, c.error().message,
                            expected_fp.value_or(Fingerprint{}));
                return;
            }
            auto ch = SecureChannel::Handshake(std::move(*sock), NoiseRole::Initiator, id.keypair);
            if (!ch) {
                finish_text(TransferStatus::Failed, ch.error().message,
                            expected_fp.value_or(Fingerprint{}));
                return;
            }
            const Fingerprint remote_fp = ch->RemoteFingerprint();
            if (expected_fp.has_value() && *expected_fp != Fingerprint{} &&
                remote_fp != *expected_fp) {
                finish_text(TransferStatus::Failed,
                            "Peer identity key does not match discovered fingerprint", remote_fp);
                return;
            }
            auto enc = EncodeMessage(
                TextOfferMessage{.sender_name = local_name, .text = text});
            if (!enc || !ch->Send(*enc).has_value()) {
                finish_text(TransferStatus::Failed, "Failed to send text offer", remote_fp);
                return;
            }
            auto reply = ch->Receive();
            if (!reply) {
                finish_text(TransferStatus::Failed, reply.error().message, remote_fp);
                return;
            }
            auto dec = DecodeMessage(*reply);
            if (!dec) {
                finish_text(TransferStatus::Failed, dec.error().message, remote_fp);
                return;
            }
            if (std::holds_alternative<AcceptMessage>(*dec)) {
                finish_text(TransferStatus::Completed, {}, remote_fp);
            } else if (const auto* decl = std::get_if<DeclineMessage>(&*dec)) {
                finish_text(TransferStatus::Declined, decl->reason, remote_fp);
            } else {
                finish_text(TransferStatus::Failed, "Unexpected reply to text offer", remote_fp);
            }
        });

    return transfer_id;
}

Result<std::uint64_t> Session::SendCustomSources(const Endpoint& target,
                                                 std::optional<Fingerprint> expected_fp,
                                                 std::string peer_name, TransferManifest manifest,
                                                 std::vector<std::unique_ptr<FileSource>> sources) {
    if (!running_.load(std::memory_order_acquire) || !workers_) {
        return MakeError(ErrorCode::InvalidArgument, "Session is not running");
    }

    const std::uint64_t transfer_id = next_id_.fetch_add(1U, std::memory_order_relaxed);
    auto cancel_flag = std::make_shared<std::atomic<bool>>(false);
    auto pause_flag = std::make_shared<std::atomic<bool>>(false);
    const std::size_t file_count = manifest.FileCount();
    const std::uint64_t total_bytes = manifest.TotalBytes();
    const auto entries_copy = manifest.entries;
    auto sources_box =
        std::make_shared<std::vector<std::unique_ptr<FileSource>>>(std::move(sources));

    {
        std::scoped_lock lock(state_mu_);
        transfers_.insert(transfers_.begin(),
                          ActiveTransferRecord{
                              .snapshot =
                                  TransferSnapshot{
                                      .id = transfer_id,
                                      .direction = TransferDirection::Send,
                                      .peer_name = peer_name,
                                      .peer_fingerprint = expected_fp.value_or(Fingerprint{}),
                                      .status = TransferStatus::PendingAccept,
                                      .current_file = {},
                                      .current_file_index = 0,
                                      .file_count = file_count,
                                      .bytes_transferred = 0,
                                      .total_bytes = total_bytes,
                                      .speed_bps = 0.0,
                                      .eta_seconds = -1,
                                      .retry_attempt = 0,
                                      .can_retry = false,
                                      .can_pause = true,
                                      .can_resume = false,
                                      .error_message = {},
                                      .is_text = false,
                                      .text_content = {},
                                      .files = entries_copy,
                                      .saved_paths = {},
                                  },
                              .cancel_flag = cancel_flag,
                              .pause_flag = pause_flag,
                              .target = target,
                              .expected_fp = expected_fp,
                              .source_paths = {},
                              .custom_manifest = manifest,
                              .custom_sources = sources_box,
                          });
        AppendLog(LogLevel::Info, std::format("Sending {} files ({} bytes) to '{}'", file_count,
                                              total_bytes, peer_name));
    }
    PublishSnapshot();

    EnqueueSendCustomSources(transfer_id, target, expected_fp, std::move(peer_name),
                             std::move(manifest), std::move(sources_box));
    return transfer_id;
}

void Session::EnqueueSendCustomSources(
    std::uint64_t transfer_id, Endpoint target, std::optional<Fingerprint> expected_fp,
    std::string peer_name, TransferManifest manifest,
    std::shared_ptr<std::vector<std::unique_ptr<FileSource>>> sources_box) {
    (void)workers_->Enqueue([this, transfer_id, target, expected_fp,
                             peer_name = std::move(peer_name), manifest = std::move(manifest),
                             sources_box = std::move(sources_box)]() mutable {
        DeviceIdentity id;
        std::shared_ptr<std::atomic<bool>> cancel_flag;
        std::shared_ptr<std::atomic<bool>> pause_flag;
        {
            std::scoped_lock lock(state_mu_);
            id = identity_;
            for (const auto& rec : transfers_) {
                if (rec.snapshot.id == transfer_id) {
                    cancel_flag = rec.cancel_flag;
                    pause_flag = rec.pause_flag;
                    break;
                }
            }
        }
        if (!cancel_flag) {
            cancel_flag = std::make_shared<std::atomic<bool>>(false);
        }
        if (!pause_flag) {
            pause_flag = std::make_shared<std::atomic<bool>>(false);
        }

        auto finish_paused = [&]() {
            {
                std::scoped_lock lock(state_mu_);
                for (auto& rec : transfers_) {
                    if (rec.snapshot.id == transfer_id) {
                        rec.snapshot.status = TransferStatus::Paused;
                        rec.snapshot.speed_bps = 0.0;
                        rec.snapshot.eta_seconds = -1;
                        rec.snapshot.retry_attempt = 0;
                        rec.snapshot.can_retry = false;
                        rec.snapshot.can_pause = false;
                        rec.snapshot.can_resume = true;
                        rec.snapshot.error_message.clear();
                        break;
                    }
                }
                AppendLog(LogLevel::Info, std::format("Paused send to '{}'", peer_name));
            }
            PublishSnapshot();
        };

        auto finish_with_error = [&](ErrorCode code, std::string msg, Fingerprint remote_fp) {
            TransferStatus st = TransferStatus::Failed;
            if (code == ErrorCode::Declined) {
                st = TransferStatus::Declined;
            } else if (code == ErrorCode::Cancelled) {
                st = TransferStatus::Cancelled;
            }
            {
                std::scoped_lock lock(state_mu_);
                for (auto& rec : transfers_) {
                    if (rec.snapshot.id == transfer_id) {
                        rec.snapshot.status = st;
                        rec.snapshot.speed_bps = 0.0;
                        rec.snapshot.eta_seconds = -1;
                        rec.snapshot.retry_attempt = 0;
                        rec.snapshot.can_retry = (st == TransferStatus::Failed);
                        rec.snapshot.can_pause = false;
                        rec.snapshot.can_resume = false;
                        rec.snapshot.error_message = msg;
                        if (st != TransferStatus::Failed) {
                            rec.custom_sources.reset();
                        }
                        break;
                    }
                }
                AppendLog(LogLevel::Warning,
                          std::format("Send to '{}' ended: {}", peer_name, msg));
                if (history_store_) {
                    history_store_->Add(HistoryEntry{
                        .id = transfer_id,
                        .direction = TransferDirection::Send,
                        .peer_name = peer_name,
                        .peer_fingerprint = remote_fp,
                        .file_count = manifest.FileCount(),
                        .total_bytes = manifest.TotalBytes(),
                        .status = st,
                        .timestamp_unix = NowUnix(),
                        .summary = std::format("{} files", manifest.FileCount()),
                        .error_message = msg,
                        .is_text = false,
                        .primary_path = {},
                        .text_content = {},
                    });
                }
            }
            PublishSnapshot();
        };

        constexpr std::uint32_t kMaxAutoRetries = 3;
        for (std::uint32_t attempt = 0; attempt <= kMaxAutoRetries; ++attempt) {
            if (cancel_flag->load(std::memory_order_acquire) ||
                !running_.load(std::memory_order_acquire)) {
                finish_with_error(ErrorCode::Cancelled, "Cancelled",
                                  expected_fp.value_or(Fingerprint{}));
                return;
            }
            if (pause_flag->load(std::memory_order_acquire)) {
                finish_paused();
                return;
            }

            Fingerprint remote_fp = expected_fp.value_or(Fingerprint{});
            std::optional<Error> attempt_err;

            auto sock = NativeSocket::CreateTcp(target.ip.IsV6());
            if (!sock) {
                attempt_err = sock.error();
            } else if (auto c = sock->Connect(target); !c) {
                attempt_err = c.error();
            } else {
                auto ch = SecureChannel::Handshake(std::move(*sock), NoiseRole::Initiator,
                                                   id.keypair);
                if (!ch) {
                    attempt_err = ch.error();
                } else {
                    remote_fp = ch->RemoteFingerprint();
                    if (expected_fp.has_value() && *expected_fp != Fingerprint{} &&
                        remote_fp != *expected_fp) {
                        finish_with_error(
                            ErrorCode::CryptoError,
                            "Peer identity key does not match discovered fingerprint", remote_fp);
                        return;
                    }

                    auto last_pub = std::chrono::steady_clock::now();
                    auto on_progress = [&](const TransferProgress& prog) {
                        const auto now = std::chrono::steady_clock::now();
                        if ((now - last_pub) < std::chrono::milliseconds(100) &&
                            prog.bytes_transferred != prog.total_bytes) {
                            return;
                        }
                        last_pub = now;
                        {
                            std::scoped_lock lock(state_mu_);
                            for (auto& rec : transfers_) {
                                if (rec.snapshot.id == transfer_id) {
                                    rec.snapshot.status = TransferStatus::Transferring;
                                    rec.snapshot.peer_fingerprint = remote_fp;
                                    rec.snapshot.current_file = prog.current_file_name;
                                    rec.snapshot.current_file_index = prog.current_file_index;
                                    rec.snapshot.bytes_transferred = prog.bytes_transferred;
                                    rec.snapshot.speed_bps = prog.bytes_per_second;
                                    rec.snapshot.eta_seconds = prog.eta_seconds;
                                    rec.snapshot.retry_attempt = 0;
                                    break;
                                }
                            }
                        }
                        PublishSnapshot();
                    };

                    auto send_res = TransferSender::Send(*ch, manifest, *sources_box, on_progress,
                                                         *cancel_flag, pause_flag.get());
                    if (send_res) {
                        {
                            std::scoped_lock lock(state_mu_);
                            for (auto& rec : transfers_) {
                                if (rec.snapshot.id == transfer_id) {
                                    rec.snapshot.status = TransferStatus::Completed;
                                    rec.snapshot.peer_fingerprint = remote_fp;
                                    rec.snapshot.bytes_transferred = rec.snapshot.total_bytes;
                                    rec.snapshot.speed_bps = 0.0;
                                    rec.snapshot.eta_seconds = -1;
                                    rec.snapshot.retry_attempt = 0;
                                    rec.snapshot.can_retry = false;
                                    rec.snapshot.can_pause = false;
                                    rec.snapshot.can_resume = false;
                                    rec.custom_sources.reset();
                                    break;
                                }
                            }
                            AppendLog(LogLevel::Info,
                                      std::format("Completed send to '{}' ({} files)", peer_name,
                                                  manifest.FileCount()));
                            if (history_store_) {
                                history_store_->Add(HistoryEntry{
                                    .id = transfer_id,
                                    .direction = TransferDirection::Send,
                                    .peer_name = peer_name,
                                    .peer_fingerprint = remote_fp,
                                    .file_count = manifest.FileCount(),
                                    .total_bytes = manifest.TotalBytes(),
                                    .status = TransferStatus::Completed,
                                    .timestamp_unix = NowUnix(),
                                    .summary = std::format("{} files", manifest.FileCount()),
                                    .error_message = {},
                                    .is_text = false,
                                    .primary_path = {},
                                    .text_content = {},
                                });
                            }
                        }
                        PublishSnapshot();
                        return;
                    }
                    attempt_err = send_res.error();
                    if (attempt_err->code == ErrorCode::Paused) {
                        finish_paused();
                        return;
                    }
                }
            }

            const ErrorCode code = attempt_err->code;
            const bool retryable =
                (code == ErrorCode::NetworkError || code == ErrorCode::Timeout) &&
                !cancel_flag->load(std::memory_order_acquire) &&
                !pause_flag->load(std::memory_order_acquire) &&
                running_.load(std::memory_order_acquire) && attempt < kMaxAutoRetries;
            if (!retryable) {
                finish_with_error(code, attempt_err->message, remote_fp);
                return;
            }

            const std::uint32_t next_attempt = attempt + 1;
            {
                std::scoped_lock lock(state_mu_);
                for (auto& rec : transfers_) {
                    if (rec.snapshot.id == transfer_id) {
                        rec.snapshot.status = TransferStatus::Transferring;
                        rec.snapshot.retry_attempt = next_attempt;
                        rec.snapshot.speed_bps = 0.0;
                        rec.snapshot.eta_seconds = -1;
                        rec.snapshot.error_message = attempt_err->message;
                        break;
                    }
                }
                AppendLog(LogLevel::Warning,
                          std::format("Connection lost sending to '{}' ({}); reconnecting ({}/{})",
                                      peer_name, attempt_err->message, next_attempt,
                                      kMaxAutoRetries));
            }
            PublishSnapshot();

            const auto delay = std::chrono::seconds(2 << attempt);
            for (auto waited = std::chrono::milliseconds(0); waited < delay;
                 waited += std::chrono::milliseconds(100)) {
                if (cancel_flag->load(std::memory_order_acquire) ||
                    !running_.load(std::memory_order_acquire)) {
                    finish_with_error(ErrorCode::Cancelled, "Cancelled", remote_fp);
                    return;
                }
                if (pause_flag->load(std::memory_order_acquire)) {
                    finish_paused();
                    return;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
        }
    });
}

void Session::RespondTransfer(std::uint64_t request_id, ReceiveDecision decision) {
    std::shared_ptr<PendingTransferSlot> slot;
    {
        std::scoped_lock lock(state_mu_);
        auto it = pending_transfer_slots_.find(request_id);
        if (it != pending_transfer_slots_.end()) {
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

Result<void> Session::ResumeTransfer(std::uint64_t transfer_id) {
    if (!running_.load(std::memory_order_acquire) || !workers_) {
        return MakeError(ErrorCode::InvalidArgument, "Session is not running");
    }

    Endpoint target{};
    std::optional<Fingerprint> expected_fp;
    std::string peer_name;
    std::vector<std::filesystem::path> source_paths;
    TransferManifest custom_manifest;
    std::shared_ptr<std::vector<std::unique_ptr<FileSource>>> custom_sources;
    {
        std::scoped_lock lock(state_mu_);
        ActiveTransferRecord* found = nullptr;
        for (auto& rec : transfers_) {
            if (rec.snapshot.id == transfer_id) {
                found = &rec;
                break;
            }
        }
        if (found == nullptr) {
            return MakeError(ErrorCode::NotFound, "Transfer not found");
        }
        if (found->snapshot.direction != TransferDirection::Send ||
            found->snapshot.status != TransferStatus::Paused ||
            (found->source_paths.empty() && !found->custom_sources)) {
            return MakeError(ErrorCode::InvalidArgument, "Transfer cannot be resumed");
        }
        found->cancel_flag = std::make_shared<std::atomic<bool>>(false);
        found->pause_flag = std::make_shared<std::atomic<bool>>(false);
        found->snapshot.status = TransferStatus::PendingAccept;
        found->snapshot.speed_bps = 0.0;
        found->snapshot.eta_seconds = -1;
        found->snapshot.retry_attempt = 0;
        found->snapshot.can_retry = false;
        found->snapshot.can_pause = true;
        found->snapshot.can_resume = false;
        found->snapshot.error_message.clear();
        target = found->target;
        expected_fp = found->expected_fp;
        peer_name = found->snapshot.peer_name;
        source_paths = found->source_paths;
        custom_manifest = found->custom_manifest;
        custom_sources = found->custom_sources;
        AppendLog(LogLevel::Info,
                  std::format("Resuming transfer {} to '{}'", transfer_id, peer_name));
    }
    PublishSnapshot();

    if (custom_sources) {
        EnqueueSendCustomSources(transfer_id, target, expected_fp, std::move(peer_name),
                                 std::move(custom_manifest), std::move(custom_sources));
    } else {
        EnqueueSendFiles(transfer_id, target, expected_fp, std::move(peer_name),
                         std::move(source_paths));
    }
    return {};
}

Result<std::uint64_t> Session::RequestPair(const Endpoint& target, std::string peer_name,
                                           std::optional<Fingerprint> expected_fp) {
    if (!running_.load(std::memory_order_acquire) || !workers_) {
        return MakeError(ErrorCode::InvalidArgument, "Session is not running");
    }
    const std::uint64_t req_id = next_id_.fetch_add(1U, std::memory_order_relaxed);
    (void)workers_->Enqueue([this, req_id, target, peer_name, expected_fp]() {
        DeviceIdentity id;
        std::string local_name;
        {
            std::scoped_lock lock(state_mu_);
            id = identity_;
            local_name = settings_.device_name;
        }

        auto sock = NativeSocket::CreateTcp(target.ip.IsV6());
        if (!sock || !sock->Connect(target).has_value()) {
            {
                std::scoped_lock lock(state_mu_);
                AppendLog(LogLevel::Warning,
                          std::format("Failed to connect to '{}' for pairing", peer_name));
            }
            PublishSnapshot();
            return;
        }

        auto ch = SecureChannel::Handshake(std::move(*sock), NoiseRole::Initiator, id.keypair);
        if (!ch) {
            {
                std::scoped_lock lock(state_mu_);
                AppendLog(LogLevel::Warning,
                          std::format("Pair handshake failed: {}", ch.error().message));
            }
            PublishSnapshot();
            return;
        }

        const Fingerprint remote_fp = ch->RemoteFingerprint();
        if (expected_fp.has_value() && *expected_fp != Fingerprint{} && remote_fp != *expected_fp) {
            {
                std::scoped_lock lock(state_mu_);
                AppendLog(LogLevel::Warning,
                          "Pair aborted: peer identity key does not match QR fingerprint");
            }
            PublishSnapshot();
            return;
        }

        auto prop_enc = EncodeMessage(PairProposalMessage{.device_name = local_name});
        if (!prop_enc || !ch->Send(*prop_enc).has_value()) {
            return;
        }
        const std::string code = FormatPairingCode(ch->HandshakeHash());
        auto slot = std::make_shared<PendingPairSlot>();
        {
            std::scoped_lock lock(state_mu_);
            pending_pair_slots_[req_id] = slot;
            pending_requests_.push_back(PendingRequestSnapshot{
                .request_id = req_id,
                .is_pair_request = true,
                .is_text_request = false,
                .trusted = false,
                .peer_name = peer_name,
                .peer_fingerprint = remote_fp,
                .handshake_hash = ch->HandshakeHash(),
                .pairing_code = code,
                .text_content = {},
                .manifest = {},
            });
            AppendLog(LogLevel::Info,
                      std::format("Pairing with '{}' - verify code {}", peer_name, code));
        }
        PublishSnapshot();

        bool local_accepted = false;
        {
            std::unique_lock lk(slot->mu);
            if (slot->cv.wait_for(lk, std::chrono::minutes(2), [&] { return slot->resolved; })) {
                local_accepted = slot->accepted;
            }
        }
        {
            std::scoped_lock lock(state_mu_);
            pending_pair_slots_.erase(req_id);
            std::erase_if(pending_requests_,
                          [&](const PendingRequestSnapshot& r) { return r.request_id == req_id; });
        }

        auto conf_enc = EncodeMessage(PairConfirmMessage{.accepted = local_accepted});
        if (conf_enc) {
            (void)ch->Send(*conf_enc);
        }

        bool peer_accepted = false;
        if (local_accepted) {
            if (auto reply_frame = ch->Receive(); reply_frame.has_value()) {
                if (auto dec = DecodeMessage(*reply_frame); dec.has_value()) {
                    if (const auto* pc = std::get_if<PairConfirmMessage>(&*dec)) {
                        peer_accepted = pc->accepted;
                    }
                }
            }
        }

        {
            std::scoped_lock lock(state_mu_);
            if (local_accepted && peer_accepted && trust_store_) {
                (void)trust_store_->AddOrUpdate(remote_fp, peer_name, NowUnix());
                AppendLog(LogLevel::Info, std::format("Paired with '{}'", peer_name));
            } else {
                AppendLog(LogLevel::Info, std::format("Pairing with '{}' did not complete", peer_name));
            }
        }
        PublishSnapshot();
    });
    return req_id;
}

void Session::RespondPair(std::uint64_t request_id, bool accepted) {
    std::shared_ptr<PendingPairSlot> slot;
    {
        std::scoped_lock lock(state_mu_);
        auto it = pending_pair_slots_.find(request_id);
        if (it != pending_pair_slots_.end()) {
            slot = it->second;
        }
    }
    if (!slot) {
        return;
    }
    {
        std::scoped_lock lk(slot->mu);
        slot->accepted = accepted;
        slot->resolved = true;
    }
    slot->cv.notify_all();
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
        if (!updated.download_dir.empty()) {
            settings_.download_dir = updated.download_dir;
        }
        settings_.stay_discoverable_in_tray = updated.stay_discoverable_in_tray;
        settings_.auto_accept_trusted = updated.auto_accept_trusted;
        settings_.theme_mode = updated.theme_mode;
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

} // namespace pigeon

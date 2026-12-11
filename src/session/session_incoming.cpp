#include "session/session.hpp"

#include "core/encoding.hpp"
#include "protocol/message_codec.hpp"
#include "protocol/secure_channel.hpp"
#include "transfer/file_sink.hpp"
#include "transfer/receiver.hpp"
#include "trust/pairing_code.hpp"

#include <algorithm>
#include <chrono>
#include <format>

namespace pigeon {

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

    if (auto* clip_sync = std::get_if<ClipboardSyncMessage>(&*first)) {
        HandleIncomingClipboardSync(channel, std::move(*clip_sync));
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
        AppendLog(LogLevel::Info,
                  std::format("Incoming offer from '{}' ({}, {})", sender_name,
                              FormatCount(file_count, "file", "files"), FormatBytes(total_bytes)));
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
            std::erase_if(pending_requests_, [&](const PendingRequestSnapshot& r) {
                return r.request_id == transfer_id;
            });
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

    TransferResumeContext recv_resume_ctx{
        .completed_store = completed_resume_store_.get(),
        .sender_cache = nullptr,
        .recv_checkpoint_store = recv_checkpoint_store_.get(),
        .dest_root = download_dir,
        .source_paths = {},
    };
    auto recv_res = TransferReceiver::ReceiveAfterOffer(
        channel, std::move(*offer), download_dir, on_offer, on_progress, *cancel_flag,
        receive_limiter_.get(), &recv_resume_ctx);

    {
        std::scoped_lock lock(state_mu_);
        TransferStatus final_status = TransferStatus::Completed;
        std::string err_msg;
        std::vector<std::filesystem::path> saved;
        if (recv_res.has_value()) {
            saved = std::move(recv_res->saved_paths);
            AppendLog(LogLevel::Info,
                      std::format("Received {} from '{}'",
                                  FormatCount(file_count, "file", "files"), sender_name));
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
                first_saved = PathToUtf8(saved.front());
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
                .summary = FormatCount(file_count, "file", "files"),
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
        RefreshPartialCacheLocked();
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
                      std::format("Incoming text from '{}' ({})", sender_name,
                                  FormatBytes(text_bytes)));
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
            std::erase_if(pending_requests_, [&](const PendingRequestSnapshot& r) {
                return r.request_id == transfer_id;
            });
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
                      std::format("Auto-copied text from '{}' ({})", sender_name,
                                  FormatBytes(text_bytes)));
        } else if (accepted) {
            AppendLog(LogLevel::Info,
                      std::format("Received text from '{}' ({})", sender_name,
                                  FormatBytes(text_bytes)));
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

void Session::HandleIncomingClipboardSync(SecureChannel& channel, ClipboardSyncMessage msg) {
    const Fingerprint remote_fp = channel.RemoteFingerprint();
    bool allowed = false;
    {
        std::scoped_lock lock(state_mu_);
        allowed =
            settings_.clipboard_sync_enabled && trust_store_ && trust_store_->IsTrusted(remote_fp);
    }
    if (!allowed) {
        if (auto enc = EncodeMessage(
                DeclineMessage{.reason = "Clipboard sync disabled or untrusted"});
            enc.has_value()) {
            (void)channel.Send(*enc);
        }
        return;
    }

    const auto computed = ComputeSha256(std::span<const std::uint8_t>(
        reinterpret_cast<const std::uint8_t*>(msg.text.data()), msg.text.size()));
    if (!ConstantTimeEqual(computed, msg.content_sha256)) {
        if (auto enc = EncodeMessage(DeclineMessage{.reason = "Clipboard hash mismatch"});
            enc.has_value()) {
            (void)channel.Send(*enc);
        }
        return;
    }

    bool updated = false;
    {
        std::scoped_lock lock(state_mu_);
        if (!last_clipboard_hash_.has_value() || *last_clipboard_hash_ != computed) {
            last_clipboard_hash_ = computed;
            ++clipboard_sync_seq_;
            clipboard_sync_text_ = std::move(msg.text);
            clipboard_sync_sender_ =
                msg.sender_name.empty() ? std::string("Paired device") : std::move(msg.sender_name);
            updated = true;
        }
    }
    if (auto enc = EncodeMessage(AcceptMessage{}); enc.has_value()) {
        (void)channel.Send(*enc);
    }
    if (updated) {
        PublishSnapshot();
    }
}

} // namespace pigeon

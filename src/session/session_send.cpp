#include "session/session.hpp"

#include "core/encoding.hpp"
#include "protocol/message_codec.hpp"
#include "protocol/secure_channel.hpp"
#include "transfer/sender.hpp"

#include <chrono>
#include <format>
#include <thread>

namespace pigeon {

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
        AppendLog(LogLevel::Info,
                  std::format("Sending {} ({}) to '{}'", FormatCount(file_count, "file", "files"),
                              FormatBytes(total_bytes), peer_name));
    }
    PublishSnapshot();

    EnqueueSendImpl(transfer_id, target, expected_fp, std::move(peer_name), std::move(paths), {},
                    nullptr);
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
        AppendLog(LogLevel::Info,
                  std::format("Sending {} ({}) to '{}'", FormatCount(file_count, "file", "files"),
                              FormatBytes(total_bytes), peer_name));
    }
    PublishSnapshot();

    EnqueueSendImpl(transfer_id, target, expected_fp, std::move(peer_name), {}, std::move(manifest),
                    std::move(sources_box));
    return transfer_id;
}

Result<std::uint64_t> Session::RequeueSendTransfer(std::uint64_t transfer_id, bool is_resume) {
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
        const bool valid_state =
            found->snapshot.direction == TransferDirection::Send &&
            (!found->source_paths.empty() || found->custom_sources != nullptr) &&
            (is_resume ? (found->snapshot.status == TransferStatus::Paused)
                       : (found->snapshot.status != TransferStatus::Completed &&
                          found->snapshot.status != TransferStatus::Transferring &&
                          found->snapshot.status != TransferStatus::PendingAccept));
        if (!valid_state) {
            return MakeError(ErrorCode::InvalidArgument,
                             is_resume ? "Transfer cannot be resumed" : "Transfer cannot be retried");
        }
        found->cancel_flag = std::make_shared<std::atomic<bool>>(false);
        found->pause_flag = std::make_shared<std::atomic<bool>>(false);
        found->snapshot.status = TransferStatus::PendingAccept;
        if (!is_resume) {
            found->snapshot.bytes_transferred = 0;
        }
        found->snapshot.speed_bps = 0.0;
        found->snapshot.eta_seconds = -1;
        found->snapshot.retry_attempt = 0;
        found->snapshot.can_retry = false;
        found->snapshot.can_pause = true;
        found->snapshot.can_resume = false;
        found->snapshot.error_message.clear();
        target = ResolveTargetEndpointLocked(found->target, found->expected_fp);
        found->target = target;
        expected_fp = found->expected_fp;
        peer_name = found->snapshot.peer_name;
        source_paths = found->source_paths;
        custom_manifest = found->custom_manifest;
        custom_sources = found->custom_sources;
        AppendLog(LogLevel::Info,
                  std::format("{} transfer {} to '{}'", is_resume ? "Resuming" : "Retrying",
                              transfer_id, peer_name));
    }
    PublishSnapshot();

    EnqueueSendImpl(transfer_id, target, expected_fp, std::move(peer_name),
                    std::move(source_paths), std::move(custom_manifest), std::move(custom_sources));
    return transfer_id;
}

Result<std::uint64_t> Session::RetryTransfer(std::uint64_t transfer_id) {
    return RequeueSendTransfer(transfer_id, false);
}

Result<void> Session::ResumeTransfer(std::uint64_t transfer_id) {
    auto res = RequeueSendTransfer(transfer_id, true);
    if (!res) {
        return std::unexpected(res.error());
    }
    return {};
}

void Session::EnqueueSendImpl(
    std::uint64_t transfer_id, Endpoint target, std::optional<Fingerprint> expected_fp,
    std::string peer_name, std::vector<std::filesystem::path> paths,
    TransferManifest custom_manifest,
    std::shared_ptr<std::vector<std::unique_ptr<FileSource>>> custom_sources) {
    (void)workers_->Enqueue([this, transfer_id, target, expected_fp,
                             peer_name = std::move(peer_name), paths = std::move(paths),
                             custom_manifest = std::move(custom_manifest),
                             custom_sources = std::move(custom_sources)]() mutable {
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

        const bool using_custom = (custom_sources != nullptr);
        std::optional<BuiltManifest> cached_built;
        if (!using_custom) {
            auto built = BuildManifestFromPaths(paths, local_name);
            if (!built) {
                // Handled inside retry loop if needed, or record error immediately:
                std::scoped_lock lock(state_mu_);
                for (auto& rec : transfers_) {
                    if (rec.snapshot.id == transfer_id) {
                        rec.snapshot.status = TransferStatus::Failed;
                        rec.snapshot.can_pause = false;
                        rec.snapshot.can_retry = true;
                        rec.snapshot.error_message = built.error().message;
                        break;
                    }
                }
                AppendLog(LogLevel::Warning,
                          std::format("Send to '{}' ended: {}", peer_name, built.error().message));
                PublishSnapshot();
                return;
            }
            cached_built = std::move(*built);
        }

        auto upsert_pending_locked = [&](ActiveTransferRecord& rec) {
            if (pending_queue_store_ && !rec.source_paths.empty()) {
                pending_queue_store_->Upsert(PersistedSendItem{
                    .id = rec.snapshot.id,
                    .peer_name = rec.snapshot.peer_name,
                    .peer_fingerprint = rec.snapshot.peer_fingerprint,
                    .last_ip = rec.target.ip.ToString(),
                    .last_port = rec.target.port,
                    .source_paths = rec.source_paths,
                    .file_count = rec.snapshot.file_count,
                    .total_bytes = rec.snapshot.total_bytes,
                    .bytes_transferred = rec.snapshot.bytes_transferred,
                    .created_unix = NowUnix(),
                });
            }
        };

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
                        upsert_pending_locked(rec);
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
            const bool is_shutdown = !running_.load(std::memory_order_acquire);
            {
                std::scoped_lock lock(state_mu_);
                for (auto& rec : transfers_) {
                    if (rec.snapshot.id == transfer_id) {
                        rec.snapshot.status = is_shutdown ? TransferStatus::Paused : st;
                        rec.snapshot.speed_bps = 0.0;
                        rec.snapshot.eta_seconds = -1;
                        rec.snapshot.retry_attempt = 0;
                        rec.snapshot.can_retry =
                            (!is_shutdown && !using_custom && st == TransferStatus::Failed);
                        rec.snapshot.can_pause = false;
                        rec.snapshot.can_resume = (is_shutdown && !using_custom);
                        rec.snapshot.error_message = is_shutdown ? std::string{} : msg;
                        if (pending_queue_store_) {
                            if (is_shutdown || st == TransferStatus::Failed) {
                                upsert_pending_locked(rec);
                            } else {
                                pending_queue_store_->Remove(rec.snapshot.id);
                            }
                        }
                        if (!is_shutdown && st != TransferStatus::Failed) {
                            rec.source_paths.clear();
                        }
                        break;
                    }
                }
                if (!is_shutdown) {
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
                            .summary = FormatCount(file_count, "file", "files"),
                            .error_message = msg,
                            .is_text = false,
                            .primary_path = {},
                            .text_content = {},
                        });
                    }
                }
            }
            PublishSnapshot();
        };

        const TransferManifest& active_manifest =
            using_custom ? custom_manifest : cached_built->manifest;
        const std::size_t file_count = active_manifest.FileCount();
        const std::uint64_t total_bytes = active_manifest.TotalBytes();

        constexpr std::uint32_t kMaxAutoRetries = 3;
        for (std::uint32_t attempt = 0; attempt <= kMaxAutoRetries; ++attempt) {
            if (cancel_flag->load(std::memory_order_acquire) ||
                !running_.load(std::memory_order_acquire)) {
                finish_with_error(ErrorCode::Cancelled, "Cancelled",
                                  expected_fp.value_or(Fingerprint{}), file_count, total_bytes);
                return;
            }

            std::vector<std::unique_ptr<FileSource>> path_sources;
            if (!using_custom) {
                path_sources.reserve(cached_built->file_paths.size());
                for (const auto& p : cached_built->file_paths) {
                    auto src = PathFileSource::Open(p);
                    if (!src) {
                        finish_with_error(src.error().code, src.error().message,
                                          expected_fp.value_or(Fingerprint{}), file_count,
                                          total_bytes);
                        return;
                    }
                    path_sources.push_back(std::make_unique<PathFileSource>(std::move(*src)));
                }
            }
            auto& active_sources = using_custom ? *custom_sources : path_sources;

            Fingerprint remote_fp = expected_fp.value_or(Fingerprint{});
            std::optional<Error> attempt_err;

            auto sock = NativeSocket::CreateTcp(target.ip.IsV6());
            if (!sock) {
                attempt_err = sock.error();
            } else if (auto c = sock->Connect(target); !c) {
                attempt_err = c.error();
            } else {
                auto ch =
                    SecureChannel::Handshake(std::move(*sock), NoiseRole::Initiator, id.keypair);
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

                    TransferResumeContext send_resume_ctx{
                        .completed_store = nullptr,
                        .sender_cache = sender_checkpoint_cache_.get(),
                        .recv_checkpoint_store = nullptr,
                        .dest_root = {},
                        .source_paths = using_custom ? std::vector<std::filesystem::path>{}
                                                     : cached_built->file_paths,
                    };
                    auto send_res = TransferSender::Send(
                        *ch, active_manifest, active_sources, on_progress, *cancel_flag,
                        pause_flag.get(), send_limiter_.get(), &send_resume_ctx);
                    if (send_res) {
                        {
                            std::scoped_lock lock(state_mu_);
                            if (pending_queue_store_) {
                                pending_queue_store_->Remove(transfer_id);
                            }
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
                                    rec.custom_sources.reset();
                                    break;
                                }
                            }
                            AppendLog(LogLevel::Info,
                                      std::format("Completed send to '{}' ({})", peer_name,
                                                  FormatCount(file_count, "file", "files")));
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
                                    .summary = FormatCount(file_count, "file", "files"),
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
                !using_custom && (code == ErrorCode::NetworkError || code == ErrorCode::Timeout) &&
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
                  std::format("Sending text ({}) to '{}'", FormatBytes(text_bytes), peer_name));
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
            auto enc = EncodeMessage(TextOfferMessage{.sender_name = local_name, .text = text});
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

std::vector<std::uint64_t>
Session::SendFilesToPeers(const std::vector<PeerSnapshot>& peers,
                          const std::vector<std::filesystem::path>& paths) {
    std::vector<std::uint64_t> ids;
    ids.reserve(peers.size());
    for (const auto& peer : peers) {
        if (auto res = SendFiles(peer.endpoint, peer.fingerprint, peer.device_name, paths);
            res.has_value()) {
            ids.push_back(*res);
        }
    }
    return ids;
}

std::vector<std::uint64_t> Session::SendTextToPeers(const std::vector<PeerSnapshot>& peers,
                                                    const std::string& text) {
    std::vector<std::uint64_t> ids;
    ids.reserve(peers.size());
    for (const auto& peer : peers) {
        if (auto res = SendText(peer.endpoint, peer.fingerprint, peer.device_name, text);
            res.has_value()) {
            ids.push_back(*res);
        }
    }
    return ids;
}

std::size_t Session::BroadcastClipboard(std::string text) {
    if (!running_.load(std::memory_order_acquire) || !workers_ || text.empty() ||
        text.size() > kMaxTextMessageBytes) {
        return 0U;
    }

    const auto hash = ComputeSha256(std::span<const std::uint8_t>(
        reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));

    DeviceIdentity id;
    std::string local_name;
    std::vector<PeerSnapshot> targets;
    {
        std::scoped_lock lock(state_mu_);
        if (!settings_.clipboard_sync_enabled || !peer_registry_ || !trust_store_) {
            return 0U;
        }
        if (last_clipboard_hash_.has_value() && *last_clipboard_hash_ == hash) {
            return 0U;
        }
        last_clipboard_hash_ = hash;
        id = identity_;
        local_name = settings_.device_name;
        for (const auto& p : peer_registry_->ListPeers()) {
            if (p.tcp_endpoint.port != 0U && trust_store_->IsTrusted(p.fingerprint)) {
                targets.push_back(PeerSnapshot{
                    .fingerprint = p.fingerprint,
                    .device_name = p.device_name,
                    .platform = p.platform,
                    .endpoint = p.tcp_endpoint,
                    .manual = p.manual,
                    .trusted = true,
                });
            }
        }
    }

    if (targets.empty()) {
        return 0U;
    }

    auto enc = EncodeMessage(ClipboardSyncMessage{
        .sender_name = local_name,
        .content_sha256 = hash,
        .text = std::move(text),
    });
    if (!enc) {
        return 0U;
    }
    auto payload = std::make_shared<const std::vector<std::uint8_t>>(std::move(*enc));

    for (const auto& target : targets) {
        (void)workers_->Enqueue([id, target, payload]() {
            auto sock = NativeSocket::CreateTcp(target.endpoint.ip.IsV6());
            if (!sock || !sock->Connect(target.endpoint).has_value()) {
                return;
            }
            auto ch = SecureChannel::Handshake(std::move(*sock), NoiseRole::Initiator, id.keypair,
                                               std::chrono::seconds(5));
            if (!ch || ch->RemoteFingerprint() != target.fingerprint) {
                return;
            }
            if (ch->Send(*payload).has_value()) {
                (void)ch->Receive();
            }
        });
    }
    return targets.size();
}

} // namespace pigeon

#include "transfer/sender.hpp"

#include "crypto/sha256.hpp"
#include "platform/poller.hpp"
#include "protocol/message_codec.hpp"
#include "transfer/block_pipeline.hpp"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <optional>
#include <thread>
#include <unordered_map>

namespace pigeon {

namespace {

[[nodiscard]] Result<void> SendEncodedMessage(SecureChannel& channel, const ProtocolMessage& msg) {
    auto encoded = EncodeMessage(msg);
    if (!encoded) {
        return std::unexpected(encoded.error());
    }
    if (encoded->size() <= SecureChannel::kMaxPlaintext) {
        return channel.Send(*encoded);
    }

    // Large message (e.g. Offer with thousands of files): split into Continuation frames
    constexpr std::size_t kChunkMax = 60U * 1024U;
    std::size_t offset = 0;
    while (offset < encoded->size()) {
        const std::size_t take =
            (encoded->size() - offset) < kChunkMax ? (encoded->size() - offset) : kChunkMax;
        const bool is_last = (offset + take) == encoded->size();
        std::vector<std::uint8_t> frame;
        frame.reserve(2U + take);
        frame.push_back(static_cast<std::uint8_t>(MessageType::Continuation));
        frame.push_back(is_last ? 1U : 0U);
        frame.insert(frame.end(), encoded->begin() + static_cast<std::ptrdiff_t>(offset),
                     encoded->begin() + static_cast<std::ptrdiff_t>(offset + take));
        if (auto res = channel.Send(frame); !res) {
            return std::unexpected(res.error());
        }
        offset += take;
    }
    return {};
}

[[nodiscard]] Result<bool> WaitReadable(SecureChannel& channel,
                                        const std::atomic<bool>& cancel_flag,
                                        std::chrono::milliseconds total_timeout) {
    auto poller = Poller::Create();
    if (!poller) {
        return std::unexpected(poller.error());
    }
    if (auto res = poller->Add(channel.Socket().NativeHandle(), PollEvents::Read); !res) {
        return std::unexpected(res.error());
    }
    const auto deadline = std::chrono::steady_clock::now() + total_timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        if (cancel_flag.load(std::memory_order_acquire)) {
            return false;
        }
        auto events = poller->Poll(std::chrono::milliseconds(100));
        if (!events) {
            return std::unexpected(events.error());
        }
        if (!events->empty()) {
            return true;
        }
    }
    return MakeError(ErrorCode::Timeout, "Timed out waiting for peer response");
}

constexpr std::size_t kIoBlockBytes = 1024U * 1024U;
constexpr std::uint64_t kPipelineThresholdBytes = 2ULL * 1024ULL * 1024ULL;

[[nodiscard]] bool IsPaused(const std::atomic<bool>* pause_flag) noexcept {
    return pause_flag != nullptr && pause_flag->load(std::memory_order_acquire);
}

[[nodiscard]] Result<void> AbortTransfer(SecureChannel& channel, bool paused) {
    (void)channel.Flush();
    if (paused) {
        (void)SendEncodedMessage(channel,
                                 CancelMessage{.reason = std::string(kTransferPausedReason)});
        return MakeError(ErrorCode::Paused, "Transfer paused by sender");
    }
    (void)SendEncodedMessage(channel, CancelMessage{.reason = "Cancelled by sender"});
    return MakeError(ErrorCode::Cancelled, "Transfer cancelled by sender");
}

[[nodiscard]] Result<std::optional<std::pair<std::uint64_t, Sha256>>>
VerifyResumePrefix(FileSource& src, std::uint64_t file_size,
                   const std::unordered_map<std::uint32_t, ResumeHint>& hints_by_file,
                   std::uint32_t file_idx, std::vector<std::byte>& verify_buf,
                   TransferResumeContext* resume_ctx) {
    auto it = hints_by_file.find(file_idx);
    if (it == hints_by_file.end() || it->second.offset == 0U || it->second.offset > file_size) {
        return std::nullopt;
    }
    const ResumeHint& hint = it->second;

    if (resume_ctx != nullptr && resume_ctx->sender_cache != nullptr &&
        file_idx < resume_ctx->source_paths.size()) {
        const auto& src_path = resume_ctx->source_paths[file_idx];
        if (auto mtime = SenderCheckpointCache::FileMtimeNs(src_path); mtime.has_value()) {
            const std::string skey =
                SenderCheckpointCache::ComputeSourceKey(src_path, file_size, *mtime);
            if (auto ckpt = resume_ctx->sender_cache->Get(skey);
                ckpt.has_value() && ckpt->offset == hint.offset &&
                ConstantTimeEqual(ckpt->prefix_sha256, hint.prefix_sha256)) {
                Sha256 restored;
                if (restored.RestoreState(ckpt->midstate)) {
                    return std::make_pair(hint.offset, restored);
                }
            }
        }
    }

    Sha256 prefix_hasher;
    std::uint64_t hashed = 0;
    while (hashed < hint.offset) {
        const std::uint64_t rem = hint.offset - hashed;
        const std::size_t take =
            rem < verify_buf.size() ? static_cast<std::size_t>(rem) : verify_buf.size();
        auto got = src.Read(hashed, std::span<std::byte>(verify_buf.data(), take));
        if (!got || *got == 0U) {
            return std::nullopt;
        }
        prefix_hasher.Update(std::span<const std::uint8_t>(
            reinterpret_cast<const std::uint8_t*>(verify_buf.data()), *got));
        hashed += *got;
    }
    if (hashed != hint.offset) {
        return std::nullopt;
    }
    Sha256 check_copy = prefix_hasher;
    if (!ConstantTimeEqual(check_copy.Finalize(), hint.prefix_sha256)) {
        return std::nullopt;
    }
    return std::make_pair(hint.offset, prefix_hasher);
}

void SaveSenderCheckpoint(TransferResumeContext* resume_ctx, std::uint32_t file_idx,
                          std::uint64_t file_size, std::uint64_t offset, const Sha256& hasher) {
    if (resume_ctx == nullptr || resume_ctx->sender_cache == nullptr ||
        file_idx >= resume_ctx->source_paths.size() || offset == 0U) {
        return;
    }
    const auto& src_path = resume_ctx->source_paths[file_idx];
    if (auto mtime = SenderCheckpointCache::FileMtimeNs(src_path); mtime.has_value()) {
        const std::string skey =
            SenderCheckpointCache::ComputeSourceKey(src_path, file_size, *mtime);
        resume_ctx->sender_cache->Put(skey, offset, hasher.SaveState(), hasher.CurrentDigest());
    }
}

[[nodiscard]] Result<void>
SendBlockChunks(SecureChannel& channel, std::uint32_t file_idx, std::string_view rel_path,
                std::size_t total_files, std::uint64_t total_bytes, const std::uint8_t* data,
                std::size_t len, std::vector<std::uint8_t>& chunk_frame,
                std::uint64_t& bytes_sent, SpeedEstimator& speed_est,
                const ProgressCallback& on_progress, const std::atomic<bool>& cancel_flag,
                const std::atomic<bool>* pause_flag, BandwidthLimiter* limiter) {
    chunk_frame[0] = static_cast<std::uint8_t>(MessageType::FileData);
    chunk_frame[1] = static_cast<std::uint8_t>((file_idx >> 24U) & 0xFFU);
    chunk_frame[2] = static_cast<std::uint8_t>((file_idx >> 16U) & 0xFFU);
    chunk_frame[3] = static_cast<std::uint8_t>((file_idx >> 8U) & 0xFFU);
    chunk_frame[4] = static_cast<std::uint8_t>(file_idx & 0xFFU);

    std::size_t buf_pos = 0;
    while (buf_pos < len) {
        if (cancel_flag.load(std::memory_order_acquire)) {
            return AbortTransfer(channel, false);
        }
        if (IsPaused(pause_flag)) {
            return AbortTransfer(channel, true);
        }
        const std::size_t chunk_len = std::min(kMaxFileChunkBytes, len - buf_pos);
        std::memcpy(chunk_frame.data() + 5U, data + buf_pos, chunk_len);
        if (auto res = channel.SendBuffered(
                std::span<const std::uint8_t>(chunk_frame.data(), 5U + chunk_len));
            !res) {
            return std::unexpected(res.error());
        }

        buf_pos += chunk_len;
        bytes_sent += chunk_len;
        speed_est.AddBytes(chunk_len);

        if (limiter != nullptr) {
            limiter->Throttle(chunk_len, cancel_flag, pause_flag);
        }

        if (on_progress) {
            const std::uint64_t remaining =
                total_bytes > bytes_sent ? (total_bytes - bytes_sent) : 0U;
            on_progress(TransferProgress{
                .current_file_index = file_idx,
                .total_files = total_files,
                .current_file_name = std::string(rel_path),
                .bytes_transferred = bytes_sent,
                .total_bytes = total_bytes,
                .bytes_per_second = speed_est.BytesPerSecond(),
                .eta_seconds = speed_est.EtaSeconds(remaining),
            });
        }
    }
    return {};
}

struct SendWorkItem {
    enum class Kind : std::uint8_t { Resume, Data, FileEnd };
    Kind kind{Kind::Data};
    std::uint32_t file_idx{0};
    std::string_view rel_path;
    std::uint64_t resume_offset{0};
    std::vector<std::uint8_t> data;
    Sha256Digest sha256{};
};

} // namespace

Result<void> TransferSender::Send(SecureChannel& channel, const TransferManifest& manifest,
                                  std::span<const std::unique_ptr<FileSource>> sources,
                                  ProgressCallback on_progress,
                                  const std::atomic<bool>& cancel_flag,
                                  const std::atomic<bool>* pause_flag,
                                  BandwidthLimiter* limiter,
                                  TransferResumeContext* resume_ctx) {
    if (manifest.entries.empty()) {
        return MakeError(ErrorCode::InvalidArgument, "Cannot send empty manifest");
    }
    if (manifest.FileCount() != sources.size()) {
        return MakeError(ErrorCode::InvalidArgument,
                         "FileSource count does not match manifest file count");
    }

    if (auto res = SendEncodedMessage(channel, OfferMessage{.manifest = manifest}); !res) {
        return std::unexpected(res.error());
    }

    // Wait up to 2 minutes for user acceptance while remaining responsive to cancel_flag
    auto ready = WaitReadable(channel, cancel_flag, std::chrono::minutes(2));
    if (!ready) {
        return std::unexpected(ready.error());
    }
    if (!*ready) {
        (void)SendEncodedMessage(channel, CancelMessage{.reason = "Cancelled by sender"});
        return MakeError(ErrorCode::Cancelled, "Transfer cancelled while awaiting acceptance");
    }
    if (IsPaused(pause_flag)) {
        return AbortTransfer(channel, true);
    }

    auto reply_frame = channel.Receive();
    if (!reply_frame) {
        return std::unexpected(reply_frame.error());
    }
    auto reply = DecodeMessage(*reply_frame);
    if (!reply) {
        return std::unexpected(reply.error());
    }
    if (const auto* decl = std::get_if<DeclineMessage>(&*reply)) {
        return MakeError(ErrorCode::Declined,
                         decl->reason.empty() ? "Transfer declined by receiver" : decl->reason);
    }
    if (std::holds_alternative<CancelMessage>(*reply)) {
        return MakeError(ErrorCode::Cancelled, "Transfer cancelled by receiver");
    }
    const auto* accept = std::get_if<AcceptMessage>(&*reply);
    if (accept == nullptr) {
        return MakeError(ErrorCode::ProtocolError, "Expected Accept or Decline after Offer");
    }

    (void)channel.SetTransferTimeouts(std::chrono::seconds(60));

    std::unordered_map<std::uint32_t, ResumeHint> hints_by_file;
    for (const auto& h : accept->resume_hints) {
        hints_by_file.emplace(h.file_index, h);
    }

    const std::uint64_t total_bytes = manifest.TotalBytes();
    const std::size_t total_files = sources.size();
    std::uint64_t bytes_sent = 0;
    SpeedEstimator speed_est;
    std::vector<std::uint8_t> chunk_frame(5U + kMaxFileChunkBytes);

    if (total_bytes >= kPipelineThresholdBytes) {
        constexpr std::size_t kPipelineSlots = 4U;
        BoundedQueue<std::vector<std::uint8_t>> free_q(kPipelineSlots);
        BoundedQueue<SendWorkItem> work_q(kPipelineSlots);
        for (std::size_t i = 0; i < kPipelineSlots; ++i) {
            std::vector<std::uint8_t> buf;
            buf.reserve(kIoBlockBytes);
            (void)free_q.Push(std::move(buf));
        }

        std::optional<Error> producer_err;
        std::jthread producer([&]() {
            std::vector<std::byte> verify_buf;
            if (!hints_by_file.empty()) {
                verify_buf.resize(kIoBlockBytes);
            }
            std::size_t file_idx = 0;
            for (const auto& entry : manifest.entries) {
                if (entry.is_dir) {
                    continue;
                }
                auto& src = *sources[file_idx];
                const auto fidx_u32 = static_cast<std::uint32_t>(file_idx);
                std::uint64_t offset = 0;
                Sha256 hasher;

                if (auto resumed = VerifyResumePrefix(src, entry.size, hints_by_file, fidx_u32,
                                                      verify_buf, resume_ctx);
                    resumed.has_value() && resumed->has_value()) {
                    offset = (*resumed)->first;
                    hasher = (*resumed)->second;
                    if (!work_q.Push(SendWorkItem{
                            .kind = SendWorkItem::Kind::Resume,
                            .file_idx = fidx_u32,
                            .rel_path = entry.relative_path,
                            .resume_offset = offset,
                            .data = {},
                            .sha256 = {},
                        })) {
                        return;
                    }
                }

                std::uint64_t bytes_since_ckpt = 0;
                while (offset < entry.size) {
                    if (cancel_flag.load(std::memory_order_acquire) || IsPaused(pause_flag)) {
                        SaveSenderCheckpoint(resume_ctx, fidx_u32, entry.size, offset, hasher);
                        work_q.Close();
                        return;
                    }
                    std::vector<std::uint8_t> buf;
                    if (!free_q.Pop(buf)) {
                        SaveSenderCheckpoint(resume_ctx, fidx_u32, entry.size, offset, hasher);
                        return;
                    }
                    const std::uint64_t rem = entry.size - offset;
                    const std::size_t to_read =
                        rem < kIoBlockBytes ? static_cast<std::size_t>(rem) : kIoBlockBytes;
                    buf.resize(to_read);
                    auto got = src.Read(
                        offset, std::span<std::byte>(reinterpret_cast<std::byte*>(buf.data()),
                                                     to_read));
                    if (!got) {
                        producer_err = got.error();
                        work_q.Close();
                        return;
                    }
                    if (*got == 0U) {
                        producer_err =
                            Error(ErrorCode::IoError, "Unexpected EOF reading source file");
                        work_q.Close();
                        return;
                    }
                    buf.resize(*got);
                    hasher.Update(buf);
                    offset += *got;
                    bytes_since_ckpt += *got;
                    if (bytes_since_ckpt >= kCheckpointIntervalBytes) {
                        SaveSenderCheckpoint(resume_ctx, fidx_u32, entry.size, offset, hasher);
                        bytes_since_ckpt = 0;
                    }
                    if (!work_q.Push(SendWorkItem{
                            .kind = SendWorkItem::Kind::Data,
                            .file_idx = fidx_u32,
                            .rel_path = entry.relative_path,
                            .data = std::move(buf),
                        })) {
                        return;
                    }
                }

                SaveSenderCheckpoint(resume_ctx, fidx_u32, entry.size, offset, hasher);
                if (!work_q.Push(SendWorkItem{
                        .kind = SendWorkItem::Kind::FileEnd,
                        .file_idx = fidx_u32,
                        .rel_path = entry.relative_path,
                        .resume_offset = 0,
                        .data = {},
                        .sha256 = hasher.Finalize(),
                    })) {
                    return;
                }
                ++file_idx;
            }
            work_q.Close();
        });

        auto abort_pipeline = [&]() {
            free_q.Abort();
            work_q.Abort();
            if (producer.joinable()) {
                producer.join();
            }
        };

        SendWorkItem item;
        while (work_q.Pop(item)) {
            if (cancel_flag.load(std::memory_order_acquire)) {
                abort_pipeline();
                return AbortTransfer(channel, false);
            }
            if (IsPaused(pause_flag)) {
                abort_pipeline();
                return AbortTransfer(channel, true);
            }
            if (item.kind == SendWorkItem::Kind::Resume) {
                if (auto r = SendEncodedMessage(
                        channel, FileResumeMessage{.file_index = item.file_idx,
                                                   .start_offset = item.resume_offset});
                    !r) {
                    abort_pipeline();
                    return std::unexpected(r.error());
                }
                bytes_sent += item.resume_offset;
                if (on_progress) {
                    const std::uint64_t remaining =
                        total_bytes > bytes_sent ? (total_bytes - bytes_sent) : 0U;
                    on_progress(TransferProgress{
                        .current_file_index = item.file_idx,
                        .total_files = total_files,
                        .current_file_name = std::string(item.rel_path),
                        .bytes_transferred = bytes_sent,
                        .total_bytes = total_bytes,
                        .bytes_per_second = speed_est.BytesPerSecond(),
                        .eta_seconds = speed_est.EtaSeconds(remaining),
                    });
                }
            } else if (item.kind == SendWorkItem::Kind::Data) {
                auto send_res = SendBlockChunks(
                    channel, item.file_idx, item.rel_path, total_files, total_bytes,
                    item.data.data(), item.data.size(), chunk_frame, bytes_sent, speed_est,
                    on_progress, cancel_flag, pause_flag, limiter);
                if (!send_res) {
                    abort_pipeline();
                    return std::unexpected(send_res.error());
                }
                item.data.clear();
                (void)free_q.Push(std::move(item.data));
            } else {
                if (auto res = SendEncodedMessage(
                        channel, FileEndMessage{.file_index = item.file_idx,
                                                .sha256 = item.sha256});
                    !res) {
                    abort_pipeline();
                    return std::unexpected(res.error());
                }
            }
        }

        if (producer.joinable()) {
            producer.join();
        }
        if (cancel_flag.load(std::memory_order_acquire)) {
            return AbortTransfer(channel, false);
        }
        if (IsPaused(pause_flag)) {
            return AbortTransfer(channel, true);
        }
        if (producer_err.has_value()) {
            (void)channel.Flush();
            (void)SendEncodedMessage(channel, CancelMessage{.reason = "Source read error"});
            return std::unexpected(*producer_err);
        }
    } else {
        std::vector<std::byte> verify_buf;
        if (!hints_by_file.empty()) {
            verify_buf.resize(kIoBlockBytes);
        }
        std::vector<std::uint8_t> read_buf(kIoBlockBytes);
        std::size_t file_idx = 0;

        for (const auto& entry : manifest.entries) {
            if (entry.is_dir) {
                continue;
            }
            auto& src = *sources[file_idx];
            const auto fidx_u32 = static_cast<std::uint32_t>(file_idx);
            std::uint64_t offset = 0;
            Sha256 hasher;

            if (auto resumed = VerifyResumePrefix(src, entry.size, hints_by_file, fidx_u32,
                                                  verify_buf, resume_ctx);
                resumed.has_value() && resumed->has_value()) {
                if (auto r = SendEncodedMessage(
                        channel, FileResumeMessage{.file_index = fidx_u32,
                                                   .start_offset = (*resumed)->first});
                    !r) {
                    return std::unexpected(r.error());
                }
                hasher = (*resumed)->second;
                offset = (*resumed)->first;
                bytes_sent += (*resumed)->first;
                if (on_progress) {
                    const std::uint64_t remaining =
                        total_bytes > bytes_sent ? (total_bytes - bytes_sent) : 0U;
                    on_progress(TransferProgress{
                        .current_file_index = fidx_u32,
                        .total_files = total_files,
                        .current_file_name = entry.relative_path,
                        .bytes_transferred = bytes_sent,
                        .total_bytes = total_bytes,
                        .bytes_per_second = speed_est.BytesPerSecond(),
                        .eta_seconds = speed_est.EtaSeconds(remaining),
                    });
                }
            }

            std::uint64_t bytes_since_ckpt = 0;
            while (offset < entry.size) {
                if (cancel_flag.load(std::memory_order_acquire)) {
                    SaveSenderCheckpoint(resume_ctx, fidx_u32, entry.size, offset, hasher);
                    return AbortTransfer(channel, false);
                }
                if (IsPaused(pause_flag)) {
                    SaveSenderCheckpoint(resume_ctx, fidx_u32, entry.size, offset, hasher);
                    return AbortTransfer(channel, true);
                }
                const std::uint64_t rem = entry.size - offset;
                const std::size_t to_read =
                    rem < read_buf.size() ? static_cast<std::size_t>(rem) : read_buf.size();
                auto got = src.Read(offset, std::span<std::byte>(
                                                reinterpret_cast<std::byte*>(read_buf.data()),
                                                to_read));
                if (!got) {
                    (void)channel.Flush();
                    (void)SendEncodedMessage(channel, CancelMessage{.reason = "Source read error"});
                    return std::unexpected(got.error());
                }
                if (*got == 0U) {
                    (void)channel.Flush();
                    (void)SendEncodedMessage(channel,
                                             CancelMessage{.reason = "Unexpected source EOF"});
                    return MakeError(ErrorCode::IoError, "Unexpected EOF reading source file");
                }

                hasher.Update(std::span<const std::uint8_t>(read_buf.data(), *got));
                if (auto send_res = SendBlockChunks(
                        channel, fidx_u32, entry.relative_path, total_files, total_bytes,
                        read_buf.data(), *got, chunk_frame, bytes_sent, speed_est, on_progress,
                        cancel_flag, pause_flag, limiter);
                    !send_res) {
                    SaveSenderCheckpoint(resume_ctx, fidx_u32, entry.size, offset, hasher);
                    return std::unexpected(send_res.error());
                }
                offset += *got;
                bytes_since_ckpt += *got;
                if (bytes_since_ckpt >= kCheckpointIntervalBytes) {
                    SaveSenderCheckpoint(resume_ctx, fidx_u32, entry.size, offset, hasher);
                    bytes_since_ckpt = 0;
                }
            }

            SaveSenderCheckpoint(resume_ctx, fidx_u32, entry.size, offset, hasher);
            const auto digest = hasher.Finalize();
            if (auto res = SendEncodedMessage(
                    channel, FileEndMessage{.file_index = fidx_u32, .sha256 = digest});
                !res) {
                return std::unexpected(res.error());
            }
            ++file_idx;
        }
    }

    if (auto res = SendEncodedMessage(channel, DoneMessage{}); !res) {
        return std::unexpected(res.error());
    }

    // Wait for receiver's Done acknowledgement (or Cancel on hash mismatch/receiver abort)
    auto ack_frame = channel.Receive();
    if (!ack_frame) {
        return std::unexpected(ack_frame.error());
    }
    auto ack = DecodeMessage(*ack_frame);
    if (!ack) {
        return std::unexpected(ack.error());
    }
    if (const auto* cancel = std::get_if<CancelMessage>(&*ack)) {
        return MakeError(ErrorCode::Cancelled,
                         cancel->reason.empty() ? "Cancelled by receiver" : cancel->reason);
    }
    if (!std::holds_alternative<DoneMessage>(*ack)) {
        return MakeError(ErrorCode::ProtocolError, "Expected Done acknowledgement from receiver");
    }
    return {};
}

} // namespace pigeon

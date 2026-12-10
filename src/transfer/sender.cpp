#include "transfer/sender.hpp"

#include "crypto/sha256.hpp"
#include "platform/poller.hpp"
#include "protocol/message_codec.hpp"

#include <chrono>
#include <cstring>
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

} // namespace

Result<void> TransferSender::Send(SecureChannel& channel, const TransferManifest& manifest,
                                  std::vector<std::unique_ptr<FileSource>> sources,
                                  ProgressCallback on_progress,
                                  const std::atomic<bool>& cancel_flag) {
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

    std::unordered_map<std::uint32_t, ResumeHint> hints_by_file;
    for (const auto& h : accept->resume_hints) {
        hints_by_file.emplace(h.file_index, h);
    }

    const std::uint64_t total_bytes = manifest.TotalBytes();
    const std::size_t total_files = sources.size();
    std::uint64_t bytes_sent = 0;
    SpeedEstimator speed_est;

    std::vector<std::uint8_t> chunk_frame(5U + kMaxFileChunkBytes);
    std::size_t file_idx = 0;

    for (const auto& entry : manifest.entries) {
        if (entry.is_dir) {
            continue;
        }
        auto& src = *sources[file_idx];
        const std::uint64_t file_size = entry.size;
        std::uint64_t offset = 0;
        Sha256 hasher;

        // Verify optional receiver resume checkpoint prefix before resuming
        if (auto it = hints_by_file.find(static_cast<std::uint32_t>(file_idx));
            it != hints_by_file.end() && it->second.offset > 0U && it->second.offset < file_size) {
            const ResumeHint& hint = it->second;
            Sha256 prefix_hasher;
            std::uint64_t hashed = 0;
            bool read_ok = true;
            std::vector<std::byte> verify_buf(kMaxFileChunkBytes);
            while (hashed < hint.offset) {
                const std::uint64_t rem = hint.offset - hashed;
                const std::size_t take =
                    rem < kMaxFileChunkBytes ? static_cast<std::size_t>(rem) : kMaxFileChunkBytes;
                auto got = src.Read(hashed, std::span<std::byte>(verify_buf.data(), take));
                if (!got || *got == 0U) {
                    read_ok = false;
                    break;
                }
                prefix_hasher.Update(std::span<const std::uint8_t>(
                    reinterpret_cast<const std::uint8_t*>(verify_buf.data()), *got));
                hashed += *got;
            }
            if (read_ok && hashed == hint.offset) {
                Sha256 check_copy = prefix_hasher;
                if (ConstantTimeEqual(check_copy.Finalize(), hint.prefix_sha256)) {
                    if (auto r = SendEncodedMessage(
                            channel, FileResumeMessage{.file_index = static_cast<std::uint32_t>(file_idx),
                                                       .start_offset = hint.offset});
                        !r) {
                        return std::unexpected(r.error());
                    }
                    hasher = prefix_hasher;
                    offset = hint.offset;
                    bytes_sent += hint.offset;
                }
            }
        }

        std::vector<std::uint8_t> read_buf(1024U * 1024U);
        while (offset < file_size) {
            if (cancel_flag.load(std::memory_order_acquire)) {
                (void)SendEncodedMessage(channel, CancelMessage{.reason = "Cancelled by sender"});
                return MakeError(ErrorCode::Cancelled, "Transfer cancelled by sender");
            }
            const std::uint64_t rem = file_size - offset;
            const std::size_t to_read =
                rem < read_buf.size() ? static_cast<std::size_t>(rem) : read_buf.size();
            auto got = src.Read(offset, std::span<std::byte>(
                                            reinterpret_cast<std::byte*>(read_buf.data()), to_read));
            if (!got) {
                (void)SendEncodedMessage(channel, CancelMessage{.reason = "Source read error"});
                return std::unexpected(got.error());
            }
            if (*got == 0U) {
                (void)SendEncodedMessage(channel, CancelMessage{.reason = "Unexpected source EOF"});
                return MakeError(ErrorCode::IoError, "Unexpected EOF reading source file");
            }

            hasher.Update(std::span<const std::uint8_t>(read_buf.data(), *got));

            const auto fidx_u32 = static_cast<std::uint32_t>(file_idx);
            chunk_frame[0] = static_cast<std::uint8_t>(MessageType::FileData);
            chunk_frame[1] = static_cast<std::uint8_t>((fidx_u32 >> 24U) & 0xFFU);
            chunk_frame[2] = static_cast<std::uint8_t>((fidx_u32 >> 16U) & 0xFFU);
            chunk_frame[3] = static_cast<std::uint8_t>((fidx_u32 >> 8U) & 0xFFU);
            chunk_frame[4] = static_cast<std::uint8_t>(fidx_u32 & 0xFFU);

            std::size_t buf_pos = 0;
            while (buf_pos < *got) {
                if (cancel_flag.load(std::memory_order_acquire)) {
                    (void)SendEncodedMessage(channel,
                                             CancelMessage{.reason = "Cancelled by sender"});
                    return MakeError(ErrorCode::Cancelled, "Transfer cancelled by sender");
                }
                const std::size_t chunk_len = std::min(kMaxFileChunkBytes, *got - buf_pos);
                std::memcpy(chunk_frame.data() + 5U, read_buf.data() + buf_pos, chunk_len);
                if (auto res = channel.Send(
                        std::span<const std::uint8_t>(chunk_frame.data(), 5U + chunk_len));
                    !res) {
                    return std::unexpected(res.error());
                }

                buf_pos += chunk_len;
                offset += chunk_len;
                bytes_sent += chunk_len;
                speed_est.AddBytes(chunk_len);

                if (on_progress) {
                    const std::uint64_t remaining =
                        total_bytes > bytes_sent ? (total_bytes - bytes_sent) : 0U;
                    on_progress(TransferProgress{
                        .current_file_index = file_idx,
                        .total_files = total_files,
                        .current_file_name = entry.relative_path,
                        .bytes_transferred = bytes_sent,
                        .total_bytes = total_bytes,
                        .bytes_per_second = speed_est.BytesPerSecond(),
                        .eta_seconds = speed_est.EtaSeconds(remaining),
                    });
                }
            }
        }

        const auto digest = hasher.Finalize();
        if (auto res = SendEncodedMessage(
                channel, FileEndMessage{.file_index = static_cast<std::uint32_t>(file_idx),
                                        .sha256 = digest});
            !res) {
            return std::unexpected(res.error());
        }
        ++file_idx;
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

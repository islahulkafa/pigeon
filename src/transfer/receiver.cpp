#include "transfer/receiver.hpp"

#include "crypto/sha256.hpp"
#include "protocol/message_codec.hpp"
#include "protocol/path_sanitizer.hpp"
#include "transfer/block_pipeline.hpp"

#include <chrono>
#include <format>
#include <optional>
#include <thread>

namespace pigeon {

namespace {

constexpr std::size_t kMaxReassembledOfferBytes = 16U * 1024U * 1024U;

[[nodiscard]] Result<ProtocolMessage> ReceiveDecodedMessage(SecureChannel& channel) {
    auto frame = channel.Receive();
    if (!frame) {
        return std::unexpected(frame.error());
    }
    if (frame->empty()) {
        return MakeError(ErrorCode::ParseError, "Empty protocol frame");
    }
    if ((*frame)[0] != static_cast<std::uint8_t>(MessageType::Continuation)) {
        return DecodeMessage(*frame);
    }

    std::vector<std::uint8_t> combined;
    while (true) {
        if (frame->size() < 2U ||
            (*frame)[0] != static_cast<std::uint8_t>(MessageType::Continuation)) {
            return MakeError(ErrorCode::ProtocolError, "Malformed continuation frame");
        }
        const bool is_last = (*frame)[1] == 1U;
        if (combined.size() + (frame->size() - 2U) > kMaxReassembledOfferBytes) {
            return MakeError(ErrorCode::OutOfRange, "Continuation message exceeds limit");
        }
        combined.insert(combined.end(), frame->begin() + 2, frame->end());
        if (is_last) {
            break;
        }
        frame = channel.Receive();
        if (!frame) {
            return std::unexpected(frame.error());
        }
    }
    return DecodeMessage(combined);
}

void SendControlBestEffort(SecureChannel& channel, const ProtocolMessage& msg) noexcept {
    if (auto encoded = EncodeMessage(msg); encoded.has_value()) {
        auto res = channel.Send(*encoded);
        (void)res;
    }
}

[[nodiscard]] Result<void> SendControl(SecureChannel& channel, const ProtocolMessage& msg) {
    auto encoded = EncodeMessage(msg);
    if (!encoded) {
        return std::unexpected(encoded.error());
    }
    return channel.Send(*encoded);
}

} // namespace

Result<ProtocolMessage> TransferReceiver::ReceiveNextMessage(SecureChannel& channel) {
    return ReceiveDecodedMessage(channel);
}

Result<ReceiveResult> TransferReceiver::Receive(SecureChannel& channel,
                                                const std::filesystem::path& dest_root,
                                                OfferDecisionCallback on_offer,
                                                ProgressCallback on_progress,
                                                const std::atomic<bool>& cancel_flag) {
    auto first_msg = ReceiveDecodedMessage(channel);
    if (!first_msg) {
        return std::unexpected(first_msg.error());
    }
    auto* offer = std::get_if<OfferMessage>(&*first_msg);
    if (offer == nullptr) {
        return MakeError(ErrorCode::ProtocolError, "Expected Offer as first transfer message");
    }
    return ReceiveAfterOffer(channel, std::move(*offer), dest_root, std::move(on_offer),
                             std::move(on_progress), cancel_flag);
}

Result<ReceiveResult> TransferReceiver::ReceiveAfterOffer(SecureChannel& channel,
                                                          OfferMessage offer_msg,
                                                          const std::filesystem::path& dest_root,
                                                          OfferDecisionCallback on_offer,
                                                          ProgressCallback on_progress,
                                                          const std::atomic<bool>& cancel_flag) {
    OfferMessage* offer = &offer_msg;
    if (offer->manifest.entries.empty()) {
        SendControlBestEffort(channel, DeclineMessage{.reason = "Empty offer rejected"});
        return MakeError(ErrorCode::ProtocolError, "Empty transfer offer rejected");
    }

    // Pre-validate every path in the manifest
    std::vector<std::filesystem::path> sanitized_paths;
    sanitized_paths.reserve(offer->manifest.entries.size());
    for (const auto& entry : offer->manifest.entries) {
        auto clean = SanitizeRelativePath(entry.relative_path);
        if (!clean) {
            SendControlBestEffort(channel, DeclineMessage{.reason = "Invalid path in offer"});
            return std::unexpected(clean.error());
        }
        sanitized_paths.push_back(std::move(*clean));
    }

    ReceiveDecision decision = ReceiveDecision::Accept();
    if (on_offer) {
        decision = on_offer(offer->manifest, channel.RemoteFingerprint(), channel.HandshakeHash());
    }
    if (!decision.accepted) {
        SendControlBestEffort(channel, DeclineMessage{.reason = decision.decline_reason});
        return MakeError(ErrorCode::Declined,
                         decision.decline_reason.empty() ? "Transfer declined"
                                                         : decision.decline_reason);
    }

    const std::size_t file_count = offer->manifest.FileCount();
    const bool use_custom_sinks = !decision.custom_sinks.empty();
    if (use_custom_sinks && decision.custom_sinks.size() != file_count) {
        SendControlBestEffort(channel, DeclineMessage{.reason = "Sink configuration mismatch"});
        return MakeError(ErrorCode::InvalidArgument, "Custom sink count mismatches file count");
    }

    // Create directories and open sinks before Accept so resume hints can be advertised
    if (!use_custom_sinks) {
        std::error_code ec;
        std::filesystem::create_directories(dest_root, ec);
        if (ec) {
            return MakeError(ErrorCode::IoError,
                             std::format("Failed to create dest_root: {}", ec.message()));
        }
        for (std::size_t i = 0; i < offer->manifest.entries.size(); ++i) {
            if (offer->manifest.entries.at(i).is_dir) {
                std::filesystem::create_directories(dest_root / sanitized_paths.at(i), ec);
            }
        }
    }

    (void)channel.SetTransferTimeouts(std::chrono::seconds(60));

    std::vector<std::unique_ptr<FileSink>> sinks;
    sinks.reserve(file_count);
    std::vector<Sha256> per_file_hasher(file_count);
    AcceptMessage accept_msg;
    constexpr std::size_t kIoBlockBytes = 1024U * 1024U;
    std::vector<std::byte> prefix_buf(kIoBlockBytes);

    std::size_t open_file_idx = 0;
    for (std::size_t entry_i = 0; entry_i < offer->manifest.entries.size(); ++entry_i) {
        const auto& entry = offer->manifest.entries.at(entry_i);
        if (entry.is_dir) {
            continue;
        }
        std::unique_ptr<FileSink> sink;
        if (use_custom_sinks) {
            sink = std::move(decision.custom_sinks.at(open_file_idx));
        } else {
            const std::string rkey = ComputeResumeKeyHex(
                channel.RemoteFingerprint(), entry.relative_path, entry.size);
            auto created =
                PathFileSink::OpenOrCreateResumable(dest_root, sanitized_paths.at(entry_i), rkey);
            if (!created) {
                SendControlBestEffort(channel, CancelMessage{.reason = "Disk open error"});
                return std::unexpected(created.error());
            }
            sink = std::move(*created);
        }

        const std::uint64_t existing = sink->ExistingSize();
        if (existing > 0U && existing < entry.size) {
            std::uint64_t hashed = 0;
            bool ok = true;
            while (hashed < existing) {
                const std::uint64_t rem = existing - hashed;
                const std::size_t take =
                    rem < prefix_buf.size() ? static_cast<std::size_t>(rem) : prefix_buf.size();
                auto got = sink->ReadPrefix(hashed, std::span<std::byte>(prefix_buf.data(), take));
                if (!got || *got == 0U) {
                    ok = false;
                    break;
                }
                per_file_hasher[open_file_idx].Update(std::span<const std::uint8_t>(
                    reinterpret_cast<const std::uint8_t*>(prefix_buf.data()), *got));
                hashed += *got;
            }
            if (ok && hashed == existing) {
                Sha256 copy = per_file_hasher[open_file_idx];
                accept_msg.resume_hints.push_back(ResumeHint{
                    .file_index = static_cast<std::uint32_t>(open_file_idx),
                    .offset = existing,
                    .prefix_sha256 = copy.Finalize(),
                });
            } else {
                per_file_hasher[open_file_idx] = Sha256{};
            }
        }
        sinks.push_back(std::move(sink));
        ++open_file_idx;
    }

    if (auto res = SendControl(channel, accept_msg); !res) {
        return std::unexpected(res.error());
    }

    auto preserve_remaining = [&](std::size_t from_idx) {
        for (std::size_t k = from_idx; k < sinks.size(); ++k) {
            if (sinks[k]) {
                sinks[k]->PreserveForResume();
            }
        }
    };
    auto abort_remaining = [&](std::size_t from_idx) {
        for (std::size_t k = from_idx; k < sinks.size(); ++k) {
            if (sinks[k]) {
                sinks[k]->Abort();
            }
        }
    };

    ReceiveResult result;
    result.manifest = offer->manifest;
    result.saved_paths.reserve(file_count);

    const std::uint64_t total_bytes = offer->manifest.TotalBytes();
    std::uint64_t bytes_received = 0;
    SpeedEstimator speed_est;
    std::vector<std::uint8_t> rx_plaintext;

    constexpr std::uint64_t kPipelineThresholdBytes = 2ULL * 1024ULL * 1024ULL;
    if (total_bytes >= kPipelineThresholdBytes) {
        struct RecvWorkItem {
            enum class Kind : std::uint8_t { StartFresh, Resume, WriteData, CommitFile };
            Kind kind{Kind::WriteData};
            std::size_t file_idx{0};
            std::uint64_t offset{0};
            Sha256Digest sha256{};
            std::string rel_path;
            std::vector<std::uint8_t> data;
        };

        constexpr std::size_t kPipelineSlots = 4U;
        BoundedQueue<std::vector<std::uint8_t>> free_q(kPipelineSlots);
        BoundedQueue<RecvWorkItem> work_q(kPipelineSlots);
        for (std::size_t i = 0; i < kPipelineSlots; ++i) {
            std::vector<std::uint8_t> buf;
            buf.reserve(kIoBlockBytes);
            (void)free_q.Push(std::move(buf));
        }

        std::optional<Error> writer_err;
        std::jthread writer([&]() {
            RecvWorkItem item;
            while (work_q.Pop(item)) {
                auto& sink = sinks[item.file_idx];
                auto& hasher = per_file_hasher[item.file_idx];
                if (item.kind == RecvWorkItem::Kind::StartFresh) {
                    if (auto sr = sink->SetWriteOffset(0U); !sr) {
                        writer_err = sr.error();
                        free_q.Abort();
                        work_q.Abort();
                        return;
                    }
                    hasher = Sha256{};
                } else if (item.kind == RecvWorkItem::Kind::Resume) {
                    if (auto sr = sink->SetWriteOffset(item.offset); !sr) {
                        writer_err = sr.error();
                        free_q.Abort();
                        work_q.Abort();
                        return;
                    }
                } else if (item.kind == RecvWorkItem::Kind::WriteData) {
                    hasher.Update(item.data);
                    const auto raw = std::as_bytes(std::span<const std::uint8_t>(item.data));
                    if (auto w = sink->Write(raw); !w) {
                        writer_err = w.error();
                        free_q.Abort();
                        work_q.Abort();
                        return;
                    }
                    item.data.clear();
                    (void)free_q.Push(std::move(item.data));
                } else {
                    const auto computed = hasher.Finalize();
                    if (!ConstantTimeEqual(computed, item.sha256)) {
                        writer_err = Error(ErrorCode::HashMismatch,
                                           std::format("SHA-256 mismatch for {}", item.rel_path));
                        free_q.Abort();
                        work_q.Abort();
                        return;
                    }
                    auto committed_path = sink->Commit();
                    if (!committed_path) {
                        writer_err = committed_path.error();
                        free_q.Abort();
                        work_q.Abort();
                        return;
                    }
                    result.saved_paths.push_back(std::move(*committed_path));
                }
            }
        });

        auto abort_pipeline = [&]() {
            free_q.Abort();
            work_q.Abort();
            if (writer.joinable()) {
                writer.join();
            }
        };
        auto drain_pipeline = [&]() {
            work_q.Close();
            if (writer.joinable()) {
                writer.join();
            }
        };

        std::size_t file_idx = 0;
        for (std::size_t entry_i = 0; entry_i < offer->manifest.entries.size(); ++entry_i) {
            const auto& entry = offer->manifest.entries.at(entry_i);
            if (entry.is_dir) {
                continue;
            }
            auto& sink = sinks[file_idx];
            std::uint64_t file_bytes = 0;
            bool file_started = false;
            std::vector<std::uint8_t> write_buf;

            auto flush_cur_buf = [&]() -> bool {
                if (write_buf.empty()) {
                    return true;
                }
                const bool ok = work_q.Push(RecvWorkItem{
                    .kind = RecvWorkItem::Kind::WriteData,
                    .file_idx = file_idx,
                    .offset = 0,
                    .sha256 = {},
                    .rel_path = {},
                    .data = std::move(write_buf),
                });
                write_buf.clear();
                return ok;
            };

            while (true) {
                if (cancel_flag.load(std::memory_order_acquire)) {
                    abort_pipeline();
                    abort_remaining(0U);
                    SendControlBestEffort(channel,
                                          CancelMessage{.reason = "Cancelled by receiver"});
                    return MakeError(ErrorCode::Cancelled, "Transfer cancelled by receiver");
                }

                auto recv_res = channel.ReceiveInto(rx_plaintext);
                if (!recv_res) {
                    drain_pipeline();
                    preserve_remaining(0U);
                    if (writer_err.has_value()) {
                        return std::unexpected(*writer_err);
                    }
                    return std::unexpected(recv_res.error());
                }

                if (rx_plaintext.size() >= 5U &&
                    rx_plaintext[0] == static_cast<std::uint8_t>(MessageType::FileData)) {
                    const std::uint32_t msg_fidx =
                        (static_cast<std::uint32_t>(rx_plaintext[1]) << 24U) |
                        (static_cast<std::uint32_t>(rx_plaintext[2]) << 16U) |
                        (static_cast<std::uint32_t>(rx_plaintext[3]) << 8U) |
                        static_cast<std::uint32_t>(rx_plaintext[4]);
                    if (msg_fidx != file_idx) {
                        abort_pipeline();
                        abort_remaining(0U);
                        return MakeError(ErrorCode::ProtocolError, "Out-of-order file_index");
                    }
                    if (!file_started) {
                        if (!work_q.Push(RecvWorkItem{
                                .kind = RecvWorkItem::Kind::StartFresh,
                                .file_idx = file_idx,
                                .offset = 0,
                                .sha256 = {},
                                .rel_path = {},
                                .data = {},
                            })) {
                            abort_pipeline();
                            abort_remaining(0U);
                            return std::unexpected(
                                writer_err.value_or(Error(ErrorCode::IoError, "Disk write error")));
                        }
                        file_started = true;
                    }
                    const auto data_span = std::span<const std::uint8_t>(rx_plaintext).subspan(5U);
                    if (file_bytes + data_span.size() > entry.size) {
                        abort_pipeline();
                        abort_remaining(0U);
                        return MakeError(ErrorCode::ProtocolError,
                                         "Received data exceeds file size");
                    }
                    if (write_buf.empty() && write_buf.capacity() == 0U) {
                        if (!free_q.Pop(write_buf)) {
                            abort_pipeline();
                            abort_remaining(0U);
                            return std::unexpected(
                                writer_err.value_or(Error(ErrorCode::IoError, "Disk write error")));
                        }
                    }
                    write_buf.insert(write_buf.end(), data_span.begin(), data_span.end());
                    if (write_buf.size() >= kIoBlockBytes) {
                        if (!flush_cur_buf()) {
                            abort_pipeline();
                            abort_remaining(0U);
                            SendControlBestEffort(channel,
                                                  CancelMessage{.reason = "Disk write error"});
                            return std::unexpected(
                                writer_err.value_or(Error(ErrorCode::IoError, "Disk write error")));
                        }
                    }
                    file_bytes += data_span.size();
                    bytes_received += data_span.size();
                    speed_est.AddBytes(data_span.size());

                    if (on_progress) {
                        const std::uint64_t remaining =
                            total_bytes > bytes_received ? (total_bytes - bytes_received) : 0U;
                        on_progress(TransferProgress{
                            .current_file_index = file_idx,
                            .total_files = file_count,
                            .current_file_name = entry.relative_path,
                            .bytes_transferred = bytes_received,
                            .total_bytes = total_bytes,
                            .bytes_per_second = speed_est.BytesPerSecond(),
                            .eta_seconds = speed_est.EtaSeconds(remaining),
                        });
                    }
                    continue;
                }

                auto msg = DecodeMessage(rx_plaintext);
                if (!msg) {
                    drain_pipeline();
                    preserve_remaining(0U);
                    return std::unexpected(msg.error());
                }

                if (const auto* cancel = std::get_if<CancelMessage>(&*msg)) {
                    if (cancel->reason == kTransferPausedReason) {
                        (void)flush_cur_buf();
                        drain_pipeline();
                        preserve_remaining(0U);
                        return MakeError(ErrorCode::Paused, "Transfer paused by sender");
                    }
                    abort_pipeline();
                    abort_remaining(0U);
                    return MakeError(ErrorCode::Cancelled,
                                     cancel->reason.empty() ? "Cancelled by sender"
                                                            : cancel->reason);
                }

                if (const auto* res_msg = std::get_if<FileResumeMessage>(&*msg)) {
                    if (file_started || res_msg->file_index != file_idx ||
                        res_msg->start_offset == 0U ||
                        res_msg->start_offset != sink->ExistingSize() ||
                        res_msg->start_offset >= entry.size) {
                        abort_pipeline();
                        abort_remaining(0U);
                        return MakeError(ErrorCode::ProtocolError, "Invalid FileResume offset");
                    }
                    if (!work_q.Push(RecvWorkItem{
                            .kind = RecvWorkItem::Kind::Resume,
                            .file_idx = file_idx,
                            .offset = res_msg->start_offset,
                            .sha256 = {},
                            .rel_path = {},
                            .data = {},
                        })) {
                        abort_pipeline();
                        abort_remaining(0U);
                        return std::unexpected(
                            writer_err.value_or(Error(ErrorCode::IoError, "Disk write error")));
                    }
                    file_bytes = res_msg->start_offset;
                    bytes_received += res_msg->start_offset;
                    file_started = true;
                    continue;
                }

                if (const auto* fin = std::get_if<FileEndMessage>(&*msg)) {
                    if (!flush_cur_buf()) {
                        abort_pipeline();
                        abort_remaining(0U);
                        SendControlBestEffort(channel, CancelMessage{.reason = "Disk write error"});
                        return std::unexpected(
                            writer_err.value_or(Error(ErrorCode::IoError, "Disk write error")));
                    }
                    if (fin->file_index != file_idx) {
                        abort_pipeline();
                        abort_remaining(0U);
                        return MakeError(ErrorCode::ProtocolError, "Mismatched FileEnd file_index");
                    }
                    if (file_bytes != entry.size) {
                        abort_pipeline();
                        abort_remaining(0U);
                        return MakeError(ErrorCode::ProtocolError,
                                         "FileEnd received before expected byte count");
                    }
                    if (!work_q.Push(RecvWorkItem{
                            .kind = RecvWorkItem::Kind::CommitFile,
                            .file_idx = file_idx,
                            .offset = 0,
                            .sha256 = fin->sha256,
                            .rel_path = entry.relative_path,
                            .data = {},
                        })) {
                        abort_pipeline();
                        abort_remaining(0U);
                        return std::unexpected(
                            writer_err.value_or(Error(ErrorCode::IoError, "Disk write error")));
                    }
                    break;
                }

                abort_pipeline();
                abort_remaining(0U);
                return MakeError(ErrorCode::ProtocolError,
                                 "Unexpected message during file transfer");
            }
            ++file_idx;
        }

        auto done_msg = ReceiveDecodedMessage(channel);
        if (!done_msg) {
            drain_pipeline();
            preserve_remaining(0U);
            if (writer_err.has_value()) {
                return std::unexpected(*writer_err);
            }
            return std::unexpected(done_msg.error());
        }
        if (const auto* cancel = std::get_if<CancelMessage>(&*done_msg)) {
            if (cancel->reason == kTransferPausedReason) {
                drain_pipeline();
                preserve_remaining(0U);
                return MakeError(ErrorCode::Paused, "Transfer paused by sender");
            }
            abort_pipeline();
            abort_remaining(0U);
            return MakeError(ErrorCode::Cancelled,
                             cancel->reason.empty() ? "Cancelled by sender" : cancel->reason);
        }
        if (!std::holds_alternative<DoneMessage>(*done_msg)) {
            abort_pipeline();
            abort_remaining(0U);
            return MakeError(ErrorCode::ProtocolError, "Expected Done after final file");
        }
        drain_pipeline();
        if (writer_err.has_value()) {
            abort_remaining(0U);
            if (writer_err->code == ErrorCode::HashMismatch) {
                SendControlBestEffort(channel, CancelMessage{.reason = "SHA-256 hash mismatch"});
            } else {
                SendControlBestEffort(channel, CancelMessage{.reason = "Disk write error"});
            }
            return std::unexpected(*writer_err);
        }
        if (auto res = SendControl(channel, DoneMessage{}); !res) {
            return std::unexpected(res.error());
        }
        return result;
    }

    std::vector<std::uint8_t> write_buf;
    write_buf.reserve(kIoBlockBytes);

    std::size_t file_idx = 0;
    for (std::size_t entry_i = 0; entry_i < offer->manifest.entries.size(); ++entry_i) {
        const auto& entry = offer->manifest.entries.at(entry_i);
        if (entry.is_dir) {
            continue;
        }

        auto& sink = sinks[file_idx];
        auto& hasher = per_file_hasher[file_idx];
        std::uint64_t file_bytes = 0;
        bool file_started = false;
        write_buf.clear();

        auto flush_write_buf = [&]() -> Result<void> {
            if (write_buf.empty()) {
                return {};
            }
            const auto raw = std::as_bytes(std::span<const std::uint8_t>(write_buf));
            auto w = sink->Write(raw);
            write_buf.clear();
            return w;
        };

        while (true) {
            if (cancel_flag.load(std::memory_order_acquire)) {
                abort_remaining(file_idx);
                SendControlBestEffort(channel, CancelMessage{.reason = "Cancelled by receiver"});
                return MakeError(ErrorCode::Cancelled, "Transfer cancelled by receiver");
            }

            auto recv_res = channel.ReceiveInto(rx_plaintext);
            if (!recv_res) {
                (void)flush_write_buf();
                preserve_remaining(file_idx);
                return std::unexpected(recv_res.error());
            }

            if (rx_plaintext.size() >= 5U &&
                rx_plaintext[0] == static_cast<std::uint8_t>(MessageType::FileData)) {
                const std::uint32_t msg_fidx =
                    (static_cast<std::uint32_t>(rx_plaintext[1]) << 24U) |
                    (static_cast<std::uint32_t>(rx_plaintext[2]) << 16U) |
                    (static_cast<std::uint32_t>(rx_plaintext[3]) << 8U) |
                    static_cast<std::uint32_t>(rx_plaintext[4]);
                if (msg_fidx != file_idx) {
                    abort_remaining(file_idx);
                    return MakeError(ErrorCode::ProtocolError, "Out-of-order file_index");
                }
                if (!file_started) {
                    if (auto sr = sink->SetWriteOffset(0U); !sr) {
                        abort_remaining(file_idx);
                        return std::unexpected(sr.error());
                    }
                    hasher = Sha256{};
                    file_started = true;
                }
                const auto data_span = std::span<const std::uint8_t>(rx_plaintext).subspan(5U);
                if (file_bytes + data_span.size() > entry.size) {
                    abort_remaining(file_idx);
                    return MakeError(ErrorCode::ProtocolError, "Received data exceeds file size");
                }
                hasher.Update(data_span);
                write_buf.insert(write_buf.end(), data_span.begin(), data_span.end());
                if (write_buf.size() >= kIoBlockBytes) {
                    if (auto w = flush_write_buf(); !w) {
                        abort_remaining(file_idx);
                        SendControlBestEffort(channel, CancelMessage{.reason = "Disk write error"});
                        return std::unexpected(w.error());
                    }
                }
                file_bytes += data_span.size();
                bytes_received += data_span.size();
                speed_est.AddBytes(data_span.size());

                if (on_progress) {
                    const std::uint64_t remaining =
                        total_bytes > bytes_received ? (total_bytes - bytes_received) : 0U;
                    on_progress(TransferProgress{
                        .current_file_index = file_idx,
                        .total_files = file_count,
                        .current_file_name = entry.relative_path,
                        .bytes_transferred = bytes_received,
                        .total_bytes = total_bytes,
                        .bytes_per_second = speed_est.BytesPerSecond(),
                        .eta_seconds = speed_est.EtaSeconds(remaining),
                    });
                }
                continue;
            }

            auto msg = DecodeMessage(rx_plaintext);
            if (!msg) {
                (void)flush_write_buf();
                preserve_remaining(file_idx);
                return std::unexpected(msg.error());
            }

            if (const auto* cancel = std::get_if<CancelMessage>(&*msg)) {
                if (cancel->reason == kTransferPausedReason) {
                    (void)flush_write_buf();
                    preserve_remaining(file_idx);
                    return MakeError(ErrorCode::Paused, "Transfer paused by sender");
                }
                abort_remaining(file_idx);
                return MakeError(ErrorCode::Cancelled,
                                 cancel->reason.empty() ? "Cancelled by sender" : cancel->reason);
            }

            if (const auto* res_msg = std::get_if<FileResumeMessage>(&*msg)) {
                if (file_started || res_msg->file_index != file_idx ||
                    res_msg->start_offset == 0U ||
                    res_msg->start_offset != sink->ExistingSize() ||
                    res_msg->start_offset >= entry.size) {
                    abort_remaining(file_idx);
                    return MakeError(ErrorCode::ProtocolError, "Invalid FileResume offset");
                }
                if (auto sr = sink->SetWriteOffset(res_msg->start_offset); !sr) {
                    abort_remaining(file_idx);
                    return std::unexpected(sr.error());
                }
                file_bytes = res_msg->start_offset;
                bytes_received += res_msg->start_offset;
                file_started = true;
                continue;
            }

            if (const auto* fin = std::get_if<FileEndMessage>(&*msg)) {
                if (auto w = flush_write_buf(); !w) {
                    abort_remaining(file_idx);
                    SendControlBestEffort(channel, CancelMessage{.reason = "Disk write error"});
                    return std::unexpected(w.error());
                }
                if (fin->file_index != file_idx) {
                    abort_remaining(file_idx);
                    return MakeError(ErrorCode::ProtocolError, "Mismatched FileEnd file_index");
                }
                if (file_bytes != entry.size) {
                    abort_remaining(file_idx);
                    return MakeError(ErrorCode::ProtocolError,
                                     "FileEnd received before expected byte count");
                }
                const auto computed = hasher.Finalize();
                if (!ConstantTimeEqual(computed, fin->sha256)) {
                    abort_remaining(file_idx);
                    SendControlBestEffort(channel, CancelMessage{.reason = "SHA-256 hash mismatch"});
                    return MakeError(ErrorCode::HashMismatch,
                                     std::format("SHA-256 mismatch for {}", entry.relative_path));
                }
                auto committed_path = sink->Commit();
                if (!committed_path) {
                    abort_remaining(file_idx + 1U);
                    return std::unexpected(committed_path.error());
                }
                result.saved_paths.push_back(std::move(*committed_path));
                break;
            }

            abort_remaining(file_idx);
            return MakeError(ErrorCode::ProtocolError, "Unexpected message during file transfer");
        }

        ++file_idx;
    }

    auto done_msg = ReceiveDecodedMessage(channel);
    if (!done_msg) {
        return std::unexpected(done_msg.error());
    }
    if (!std::holds_alternative<DoneMessage>(*done_msg)) {
        return MakeError(ErrorCode::ProtocolError, "Expected Done after final file");
    }
    if (auto res = SendControl(channel, DoneMessage{}); !res) {
        return std::unexpected(res.error());
    }
    return result;
}

} // namespace pigeon

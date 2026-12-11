#pragma once

#include <atomic>
#include <filesystem>
#include <functional>
#include <memory>
#include <vector>

#include "core/device_info.hpp"
#include "core/result.hpp"
#include "protocol/manifest.hpp"
#include "protocol/message_codec.hpp"
#include "protocol/secure_channel.hpp"
#include "transfer/file_sink.hpp"
#include "transfer/rate_limiter.hpp"
#include "transfer/resume_store.hpp"
#include "transfer/transfer_progress.hpp"

namespace pigeon {

struct ReceiveResult {
    TransferManifest manifest;
    std::vector<std::filesystem::path> saved_paths;
};

struct ReceiveDecision {
    bool accepted{false};
    std::string decline_reason;
    // Optional pre-opened sinks (e.g. Android MediaStore FDs), 1:1 with non-dir manifest entries.
    // If empty, SinkFactory / dest_root is used.
    std::vector<std::unique_ptr<FileSink>> custom_sinks;

    [[nodiscard]] static ReceiveDecision Accept(
        std::vector<std::unique_ptr<FileSink>> sinks = {}) noexcept {
        return ReceiveDecision{true, {}, std::move(sinks)};
    }

    [[nodiscard]] static ReceiveDecision Decline(std::string reason = {}) noexcept {
        return ReceiveDecision{false, std::move(reason), {}};
    }
};

using OfferDecisionCallback =
    std::function<ReceiveDecision(const TransferManifest& manifest, const Fingerprint& sender_fp,
                                  const Sha256Digest& handshake_hash)>;

class TransferReceiver {
public:
    [[nodiscard]] static Result<ProtocolMessage> ReceiveNextMessage(SecureChannel& channel);

    [[nodiscard]] static Result<ReceiveResult>
    Receive(SecureChannel& channel, const std::filesystem::path& dest_root,
            OfferDecisionCallback on_offer, ProgressCallback on_progress,
            const std::atomic<bool>& cancel_flag, BandwidthLimiter* limiter = nullptr,
            TransferResumeContext* resume_ctx = nullptr);

    [[nodiscard]] static Result<ReceiveResult>
    ReceiveAfterOffer(SecureChannel& channel, OfferMessage offer,
                      const std::filesystem::path& dest_root, OfferDecisionCallback on_offer,
                      ProgressCallback on_progress, const std::atomic<bool>& cancel_flag,
                      BandwidthLimiter* limiter = nullptr,
                      TransferResumeContext* resume_ctx = nullptr);
};

} // namespace pigeon

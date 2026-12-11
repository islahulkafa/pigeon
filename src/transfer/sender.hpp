#pragma once

#include <atomic>
#include <memory>
#include <span>
#include <vector>

#include "core/result.hpp"
#include "protocol/manifest.hpp"
#include "protocol/secure_channel.hpp"
#include "transfer/file_source.hpp"
#include "transfer/rate_limiter.hpp"
#include "transfer/resume_store.hpp"
#include "transfer/transfer_progress.hpp"

namespace pigeon {

class TransferSender {
public:
    [[nodiscard]] static Result<void>
    Send(SecureChannel& channel, const TransferManifest& manifest,
         std::span<const std::unique_ptr<FileSource>> sources, ProgressCallback on_progress,
         const std::atomic<bool>& cancel_flag,
         const std::atomic<bool>* pause_flag = nullptr,
         BandwidthLimiter* limiter = nullptr,
         TransferResumeContext* resume_ctx = nullptr);
};

} // namespace pigeon

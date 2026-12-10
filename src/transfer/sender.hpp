#pragma once

#include <atomic>
#include <memory>
#include <vector>

#include "core/result.hpp"
#include "protocol/manifest.hpp"
#include "protocol/secure_channel.hpp"
#include "transfer/file_source.hpp"
#include "transfer/transfer_progress.hpp"

namespace pigeon {

class TransferSender {
public:
    [[nodiscard]] static Result<void>
    Send(SecureChannel& channel, const TransferManifest& manifest,
         std::vector<std::unique_ptr<FileSource>> sources, ProgressCallback on_progress,
         const std::atomic<bool>& cancel_flag);
};

} // namespace pigeon

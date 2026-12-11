#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <variant>
#include <vector>

#include "core/result.hpp"
#include "crypto/sha256.hpp"
#include "protocol/manifest.hpp"

namespace pigeon {

inline constexpr std::size_t kMaxFileChunkBytes = 60U * 1024U;
inline constexpr std::size_t kMaxTextMessageBytes = 60U * 1024U;
inline constexpr std::string_view kTransferPausedReason = "Paused by sender";

enum class MessageType : std::uint8_t {
    Offer = 0x01,
    Accept = 0x02,
    Decline = 0x03,
    FileData = 0x04,
    FileEnd = 0x05,
    Done = 0x06,
    Cancel = 0x07,
    PairProposal = 0x08,
    PairConfirm = 0x09,
    Continuation = 0x0A,
    TextOffer = 0x0B,
    FileResume = 0x0C,
    ClipboardSync = 0x0D
};

struct OfferMessage {
    TransferManifest manifest;
    [[nodiscard]] bool operator==(const OfferMessage&) const = default;
};

struct ResumeHint {
    std::uint32_t file_index{0};
    std::uint64_t offset{0};
    Sha256Digest prefix_sha256{};
    [[nodiscard]] bool operator==(const ResumeHint&) const = default;
};

struct AcceptMessage {
    std::vector<ResumeHint> resume_hints{};
    [[nodiscard]] bool operator==(const AcceptMessage&) const = default;
};

struct DeclineMessage {
    std::string reason;
    [[nodiscard]] bool operator==(const DeclineMessage&) const = default;
};

struct FileDataMessage {
    std::uint32_t file_index{0};
    std::vector<std::uint8_t> data;
    [[nodiscard]] bool operator==(const FileDataMessage&) const = default;
};

struct FileEndMessage {
    std::uint32_t file_index{0};
    Sha256Digest sha256{};
    [[nodiscard]] bool operator==(const FileEndMessage&) const = default;
};

struct DoneMessage {
    [[nodiscard]] bool operator==(const DoneMessage&) const = default;
};

struct CancelMessage {
    std::string reason;
    [[nodiscard]] bool operator==(const CancelMessage&) const = default;
};

struct PairProposalMessage {
    std::string device_name;
    [[nodiscard]] bool operator==(const PairProposalMessage&) const = default;
};

struct PairConfirmMessage {
    bool accepted{false};
    [[nodiscard]] bool operator==(const PairConfirmMessage&) const = default;
};

struct TextOfferMessage {
    std::string sender_name;
    std::string text;
    [[nodiscard]] bool operator==(const TextOfferMessage&) const = default;
};

struct FileResumeMessage {
    std::uint32_t file_index{0};
    std::uint64_t start_offset{0};
    [[nodiscard]] bool operator==(const FileResumeMessage&) const = default;
};

struct ClipboardSyncMessage {
    std::string sender_name;
    Sha256Digest content_sha256{};
    std::string text;
    [[nodiscard]] bool operator==(const ClipboardSyncMessage&) const = default;
};

using ProtocolMessage =
    std::variant<OfferMessage, AcceptMessage, DeclineMessage, FileDataMessage, FileEndMessage,
                 DoneMessage, CancelMessage, PairProposalMessage, PairConfirmMessage,
                 TextOfferMessage, FileResumeMessage, ClipboardSyncMessage>;

[[nodiscard]] Result<std::vector<std::uint8_t>> EncodeMessage(const ProtocolMessage& msg);
[[nodiscard]] Result<ProtocolMessage> DecodeMessage(std::span<const std::uint8_t> bytes);
[[nodiscard]] bool IsHttpUrl(std::string_view text) noexcept;

} // namespace pigeon

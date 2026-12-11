#include "protocol/message_codec.hpp"

#include "protocol/path_sanitizer.hpp"

#include <cstring>
#include <format>
#include <limits>

namespace pigeon {

namespace {

void WriteU16(std::vector<std::uint8_t>& out, std::uint16_t v) {
    out.push_back(static_cast<std::uint8_t>((v >> 8U) & 0xFFU));
    out.push_back(static_cast<std::uint8_t>(v & 0xFFU));
}

void WriteU32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    out.push_back(static_cast<std::uint8_t>((v >> 24U) & 0xFFU));
    out.push_back(static_cast<std::uint8_t>((v >> 16U) & 0xFFU));
    out.push_back(static_cast<std::uint8_t>((v >> 8U) & 0xFFU));
    out.push_back(static_cast<std::uint8_t>(v & 0xFFU));
}

void WriteU64(std::vector<std::uint8_t>& out, std::uint64_t v) {
    for (int i = 7; i >= 0; --i) {
        out.push_back(static_cast<std::uint8_t>((v >> (static_cast<unsigned>(i) * 8U)) & 0xFFU));
    }
}

Result<void> WriteStringU16(std::vector<std::uint8_t>& out, std::string_view s) {
    if (s.size() > std::numeric_limits<std::uint16_t>::max()) {
        return MakeError(ErrorCode::OutOfRange, "String exceeds u16 length limit");
    }
    WriteU16(out, static_cast<std::uint16_t>(s.size()));
    out.insert(out.end(), reinterpret_cast<const std::uint8_t*>(s.data()),
               reinterpret_cast<const std::uint8_t*>(s.data()) + s.size());
    return {};
}

class Reader {
public:
    explicit Reader(std::span<const std::uint8_t> data) noexcept : data_(data) {}

    [[nodiscard]] std::size_t Remaining() const noexcept { return data_.size() - pos_; }

    [[nodiscard]] Result<std::uint8_t> ReadU8() {
        if (Remaining() < 1U) {
            return MakeError(ErrorCode::ParseError, "Unexpected EOF reading u8");
        }
        return data_[pos_++];
    }

    [[nodiscard]] Result<std::uint16_t> ReadU16() {
        if (Remaining() < 2U) {
            return MakeError(ErrorCode::ParseError, "Unexpected EOF reading u16");
        }
        const auto v = static_cast<std::uint16_t>((static_cast<std::uint16_t>(data_[pos_]) << 8U) |
                                                  data_[pos_ + 1U]);
        pos_ += 2U;
        return v;
    }

    [[nodiscard]] Result<std::uint32_t> ReadU32() {
        if (Remaining() < 4U) {
            return MakeError(ErrorCode::ParseError, "Unexpected EOF reading u32");
        }
        const std::uint32_t v = (static_cast<std::uint32_t>(data_[pos_]) << 24U) |
                                (static_cast<std::uint32_t>(data_[pos_ + 1U]) << 16U) |
                                (static_cast<std::uint32_t>(data_[pos_ + 2U]) << 8U) |
                                static_cast<std::uint32_t>(data_[pos_ + 3U]);
        pos_ += 4U;
        return v;
    }

    [[nodiscard]] Result<std::uint64_t> ReadU64() {
        if (Remaining() < 8U) {
            return MakeError(ErrorCode::ParseError, "Unexpected EOF reading u64");
        }
        std::uint64_t v = 0;
        for (std::size_t i = 0; i < 8U; ++i) {
            v = (v << 8U) | data_[pos_ + i];
        }
        pos_ += 8U;
        return v;
    }

    [[nodiscard]] Result<std::string> ReadStringU16() {
        auto len = ReadU16();
        if (!len) {
            return std::unexpected(len.error());
        }
        if (Remaining() < *len) {
            return MakeError(ErrorCode::ParseError, "Unexpected EOF reading string");
        }
        std::string s(reinterpret_cast<const char*>(data_.data() + pos_), *len);
        pos_ += *len;
        return s;
    }

    [[nodiscard]] Result<std::span<const std::uint8_t>> ReadBytes(std::size_t n) {
        if (Remaining() < n) {
            return MakeError(ErrorCode::ParseError, "Unexpected EOF reading bytes");
        }
        const auto slice = data_.subspan(pos_, n);
        pos_ += n;
        return slice;
    }

private:
    std::span<const std::uint8_t> data_;
    std::size_t pos_{0};
};

} // namespace

Result<std::vector<std::uint8_t>> EncodeMessage(const ProtocolMessage& msg) {
    std::vector<std::uint8_t> out;

    if (const auto* offer = std::get_if<OfferMessage>(&msg)) {
        if (offer->manifest.entries.size() > kMaxManifestEntries) {
            return MakeError(ErrorCode::OutOfRange, "Offer exceeds max manifest entries");
        }
        out.reserve(7U + offer->manifest.sender_name.size() +
                    offer->manifest.entries.size() * 32U);
        out.push_back(static_cast<std::uint8_t>(MessageType::Offer));
        if (auto r = WriteStringU16(out, offer->manifest.sender_name); !r) {
            return std::unexpected(r.error());
        }
        WriteU32(out, static_cast<std::uint32_t>(offer->manifest.entries.size()));
        for (const auto& entry : offer->manifest.entries) {
            if (auto r = WriteStringU16(out, entry.relative_path); !r) {
                return std::unexpected(r.error());
            }
            WriteU64(out, entry.size);
            out.push_back(entry.is_dir ? 1U : 0U);
        }
        return out;
    }

    if (const auto* acc = std::get_if<AcceptMessage>(&msg)) {
        out.push_back(static_cast<std::uint8_t>(MessageType::Accept));
        if (!acc->resume_hints.empty()) {
            if (acc->resume_hints.size() > kMaxManifestEntries) {
                return MakeError(ErrorCode::OutOfRange, "Too many resume hints in Accept");
            }
            out.reserve(5U + acc->resume_hints.size() * 44U);
            WriteU32(out, static_cast<std::uint32_t>(acc->resume_hints.size()));
            for (const auto& h : acc->resume_hints) {
                WriteU32(out, h.file_index);
                WriteU64(out, h.offset);
                out.insert(out.end(), h.prefix_sha256.begin(), h.prefix_sha256.end());
            }
        }
        return out;
    }

    if (const auto* dec = std::get_if<DeclineMessage>(&msg)) {
        out.push_back(static_cast<std::uint8_t>(MessageType::Decline));
        if (auto r = WriteStringU16(out, dec->reason); !r) {
            return std::unexpected(r.error());
        }
        return out;
    }

    if (const auto* fd = std::get_if<FileDataMessage>(&msg)) {
        if (fd->data.size() > kMaxFileChunkBytes) {
            return MakeError(ErrorCode::OutOfRange, "FileData chunk exceeds 60 KiB");
        }
        out.reserve(5U + fd->data.size());
        out.push_back(static_cast<std::uint8_t>(MessageType::FileData));
        WriteU32(out, fd->file_index);
        out.insert(out.end(), fd->data.begin(), fd->data.end());
        return out;
    }

    if (const auto* fe = std::get_if<FileEndMessage>(&msg)) {
        out.reserve(1U + 4U + 32U);
        out.push_back(static_cast<std::uint8_t>(MessageType::FileEnd));
        WriteU32(out, fe->file_index);
        out.insert(out.end(), fe->sha256.begin(), fe->sha256.end());
        return out;
    }

    if (std::holds_alternative<DoneMessage>(msg)) {
        out.push_back(static_cast<std::uint8_t>(MessageType::Done));
        return out;
    }

    if (const auto* cancel = std::get_if<CancelMessage>(&msg)) {
        out.push_back(static_cast<std::uint8_t>(MessageType::Cancel));
        if (auto r = WriteStringU16(out, cancel->reason); !r) {
            return std::unexpected(r.error());
        }
        return out;
    }

    if (const auto* pp = std::get_if<PairProposalMessage>(&msg)) {
        out.push_back(static_cast<std::uint8_t>(MessageType::PairProposal));
        if (auto r = WriteStringU16(out, pp->device_name); !r) {
            return std::unexpected(r.error());
        }
        return out;
    }

    if (const auto* pc = std::get_if<PairConfirmMessage>(&msg)) {
        out.push_back(static_cast<std::uint8_t>(MessageType::PairConfirm));
        out.push_back(pc->accepted ? 1U : 0U);
        return out;
    }

    if (const auto* to = std::get_if<TextOfferMessage>(&msg)) {
        if (to->text.empty() || to->text.size() > kMaxTextMessageBytes) {
            return MakeError(ErrorCode::InvalidArgument, "TextOffer payload must be 1..60 KiB");
        }
        out.reserve(5U + to->sender_name.size() + to->text.size());
        out.push_back(static_cast<std::uint8_t>(MessageType::TextOffer));
        if (auto r = WriteStringU16(out, to->sender_name); !r) {
            return std::unexpected(r.error());
        }
        if (auto r = WriteStringU16(out, to->text); !r) {
            return std::unexpected(r.error());
        }
        return out;
    }

    if (const auto* fr = std::get_if<FileResumeMessage>(&msg)) {
        out.reserve(1U + 4U + 8U);
        out.push_back(static_cast<std::uint8_t>(MessageType::FileResume));
        WriteU32(out, fr->file_index);
        WriteU64(out, fr->start_offset);
        return out;
    }

    if (const auto* cs = std::get_if<ClipboardSyncMessage>(&msg)) {
        if (cs->text.empty() || cs->text.size() > kMaxTextMessageBytes) {
            return MakeError(ErrorCode::InvalidArgument,
                             "ClipboardSync payload must be 1..60 KiB");
        }
        out.reserve(5U + 32U + cs->sender_name.size() + cs->text.size());
        out.push_back(static_cast<std::uint8_t>(MessageType::ClipboardSync));
        if (auto r = WriteStringU16(out, cs->sender_name); !r) {
            return std::unexpected(r.error());
        }
        out.insert(out.end(), cs->content_sha256.begin(), cs->content_sha256.end());
        if (auto r = WriteStringU16(out, cs->text); !r) {
            return std::unexpected(r.error());
        }
        return out;
    }

    return MakeError(ErrorCode::InvalidArgument, "Unknown ProtocolMessage variant");
}

Result<ProtocolMessage> DecodeMessage(std::span<const std::uint8_t> bytes) {
    Reader r(bytes);
    auto type_byte = r.ReadU8();
    if (!type_byte) {
        return std::unexpected(type_byte.error());
    }

    switch (static_cast<MessageType>(*type_byte)) {
    case MessageType::Offer: {
        OfferMessage offer;
        auto name = r.ReadStringU16();
        if (!name) {
            return std::unexpected(name.error());
        }
        offer.manifest.sender_name = std::move(*name);
        auto count = r.ReadU32();
        if (!count) {
            return std::unexpected(count.error());
        }
        if (*count > kMaxManifestEntries) {
            return MakeError(ErrorCode::OutOfRange, "Offer exceeds max manifest entries");
        }
        offer.manifest.entries.reserve(*count);
        for (std::uint32_t i = 0; i < *count; ++i) {
            auto rel = r.ReadStringU16();
            if (!rel) {
                return std::unexpected(rel.error());
            }
            auto sanitized = SanitizeRelativePath(*rel);
            if (!sanitized) {
                return std::unexpected(sanitized.error());
            }
            auto sz = r.ReadU64();
            if (!sz) {
                return std::unexpected(sz.error());
            }
            auto is_dir = r.ReadU8();
            if (!is_dir || (*is_dir != 0U && *is_dir != 1U)) {
                return MakeError(ErrorCode::ParseError, "Invalid is_dir flag in Offer");
            }
            offer.manifest.entries.push_back(ManifestEntry{
                .relative_path = std::move(*rel), .size = *sz, .is_dir = (*is_dir == 1U)});
        }
        if (r.Remaining() != 0U) {
            return MakeError(ErrorCode::ParseError, "Trailing bytes in Offer message");
        }
        return ProtocolMessage{std::move(offer)};
    }
    case MessageType::Accept: {
        AcceptMessage acc;
        if (r.Remaining() > 0U) {
            auto count = r.ReadU32();
            if (!count) {
                return std::unexpected(count.error());
            }
            if (*count > kMaxManifestEntries || r.Remaining() != static_cast<std::size_t>(*count) * 44U) {
                return MakeError(ErrorCode::ParseError, "Malformed resume hints in Accept message");
            }
            acc.resume_hints.reserve(*count);
            for (std::uint32_t i = 0; i < *count; ++i) {
                auto idx = r.ReadU32();
                auto off = r.ReadU64();
                auto hash_bytes = r.ReadBytes(32U);
                if (!idx || !off || !hash_bytes) {
                    return MakeError(ErrorCode::ParseError, "Truncated resume hint in Accept");
                }
                Sha256Digest digest{};
                std::memcpy(digest.data(), hash_bytes->data(), 32U);
                acc.resume_hints.push_back(
                    ResumeHint{.file_index = *idx, .offset = *off, .prefix_sha256 = digest});
            }
        }
        return ProtocolMessage{std::move(acc)};
    }
    case MessageType::Decline: {
        auto reason = r.ReadStringU16();
        if (!reason) {
            return std::unexpected(reason.error());
        }
        if (r.Remaining() != 0U) {
            return MakeError(ErrorCode::ParseError, "Trailing bytes in Decline message");
        }
        return ProtocolMessage{DeclineMessage{.reason = std::move(*reason)}};
    }
    case MessageType::FileData: {
        auto idx = r.ReadU32();
        if (!idx) {
            return std::unexpected(idx.error());
        }
        if (r.Remaining() > kMaxFileChunkBytes) {
            return MakeError(ErrorCode::OutOfRange, "FileData chunk exceeds 60 KiB");
        }
        auto chunk = r.ReadBytes(r.Remaining());
        if (!chunk) {
            return std::unexpected(chunk.error());
        }
        return ProtocolMessage{FileDataMessage{
            .file_index = *idx,
            .data = std::vector<std::uint8_t>(chunk->begin(), chunk->end()),
        }};
    }
    case MessageType::FileEnd: {
        auto idx = r.ReadU32();
        if (!idx) {
            return std::unexpected(idx.error());
        }
        auto hash_bytes = r.ReadBytes(32U);
        if (!hash_bytes) {
            return std::unexpected(hash_bytes.error());
        }
        if (r.Remaining() != 0U) {
            return MakeError(ErrorCode::ParseError, "Trailing bytes in FileEnd message");
        }
        Sha256Digest digest{};
        std::memcpy(digest.data(), hash_bytes->data(), 32U);
        return ProtocolMessage{FileEndMessage{.file_index = *idx, .sha256 = digest}};
    }
    case MessageType::Done:
        if (r.Remaining() != 0U) {
            return MakeError(ErrorCode::ParseError, "Trailing bytes in Done message");
        }
        return ProtocolMessage{DoneMessage{}};
    case MessageType::Cancel: {
        auto reason = r.ReadStringU16();
        if (!reason) {
            return std::unexpected(reason.error());
        }
        if (r.Remaining() != 0U) {
            return MakeError(ErrorCode::ParseError, "Trailing bytes in Cancel message");
        }
        return ProtocolMessage{CancelMessage{.reason = std::move(*reason)}};
    }
    case MessageType::PairProposal: {
        auto name = r.ReadStringU16();
        if (!name) {
            return std::unexpected(name.error());
        }
        if (r.Remaining() != 0U) {
            return MakeError(ErrorCode::ParseError, "Trailing bytes in PairProposal message");
        }
        return ProtocolMessage{PairProposalMessage{.device_name = std::move(*name)}};
    }
    case MessageType::PairConfirm: {
        auto flag = r.ReadU8();
        if (!flag || (*flag != 0U && *flag != 1U) || r.Remaining() != 0U) {
            return MakeError(ErrorCode::ParseError, "Invalid PairConfirm message");
        }
        return ProtocolMessage{PairConfirmMessage{.accepted = (*flag == 1U)}};
    }
    case MessageType::TextOffer: {
        auto sender = r.ReadStringU16();
        if (!sender) {
            return std::unexpected(sender.error());
        }
        auto text = r.ReadStringU16();
        if (!text) {
            return std::unexpected(text.error());
        }
        if (text->empty() || text->size() > kMaxTextMessageBytes || r.Remaining() != 0U) {
            return MakeError(ErrorCode::ParseError, "Invalid TextOffer message");
        }
        return ProtocolMessage{
            TextOfferMessage{.sender_name = std::move(*sender), .text = std::move(*text)}};
    }
    case MessageType::FileResume: {
        auto idx = r.ReadU32();
        auto off = r.ReadU64();
        if (!idx || !off || r.Remaining() != 0U) {
            return MakeError(ErrorCode::ParseError, "Invalid FileResume message");
        }
        return ProtocolMessage{FileResumeMessage{.file_index = *idx, .start_offset = *off}};
    }
    case MessageType::ClipboardSync: {
        auto sender = r.ReadStringU16();
        if (!sender) {
            return std::unexpected(sender.error());
        }
        auto hash_bytes = r.ReadBytes(32U);
        if (!hash_bytes) {
            return std::unexpected(hash_bytes.error());
        }
        auto text = r.ReadStringU16();
        if (!text) {
            return std::unexpected(text.error());
        }
        if (text->empty() || text->size() > kMaxTextMessageBytes || r.Remaining() != 0U) {
            return MakeError(ErrorCode::ParseError, "Invalid ClipboardSync message");
        }
        Sha256Digest digest{};
        std::memcpy(digest.data(), hash_bytes->data(), 32U);
        return ProtocolMessage{ClipboardSyncMessage{
            .sender_name = std::move(*sender),
            .content_sha256 = digest,
            .text = std::move(*text),
        }};
    }
    case MessageType::Continuation:
    default:
        return MakeError(ErrorCode::ParseError,
                         std::format("Unknown message type 0x{:02x}", *type_byte));
    }
}

bool IsHttpUrl(std::string_view text) noexcept {
    while (!text.empty() &&
           (text.front() == ' ' || text.front() == '\t' || text.front() == '\r' ||
            text.front() == '\n')) {
        text.remove_prefix(1U);
    }
    while (!text.empty() &&
           (text.back() == ' ' || text.back() == '\t' || text.back() == '\r' ||
            text.back() == '\n')) {
        text.remove_suffix(1U);
    }
    if (text.size() < 8U) {
        return false;
    }
    auto ieq_prefix = [](std::string_view s, std::string_view p) {
        if (s.size() < p.size()) {
            return false;
        }
        for (std::size_t i = 0; i < p.size(); ++i) {
            const char a =
                (s[i] >= 'A' && s[i] <= 'Z') ? static_cast<char>(s[i] - 'A' + 'a') : s[i];
            if (a != p[i]) {
                return false;
            }
        }
        return true;
    };
    const bool has_scheme = ieq_prefix(text, "https://") || ieq_prefix(text, "http://");
    if (!has_scheme) {
        return false;
    }
    const std::size_t scheme_len = ieq_prefix(text, "https://") ? 8U : 7U;
    if (text.size() <= scheme_len) {
        return false;
    }
    for (const char ch : text) {
        const unsigned char uc = static_cast<unsigned char>(ch);
        if (uc <= 0x20U || uc == 0x7FU) {
            return false;
        }
    }
    return true;
}

} // namespace pigeon

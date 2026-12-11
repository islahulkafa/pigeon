#include "session/history_store.hpp"

#include "core/encoding.hpp"
#include "platform/file_io.hpp"

#include <algorithm>
#include <array>
#include <cstring>

namespace pigeon {

namespace {

constexpr std::array<std::uint8_t, 4> kHistMagicV1{'P', 'G', 'H', '1'};
constexpr std::array<std::uint8_t, 4> kHistMagicV2{'P', 'G', 'H', '2'};

void WriteStr(std::vector<std::uint8_t>& out, std::string_view s) {
    const std::size_t n = std::min<std::size_t>(s.size(), 1024U);
    WriteU16Be(out, static_cast<std::uint16_t>(n));
    out.insert(out.end(), reinterpret_cast<const std::uint8_t*>(s.data()),
               reinterpret_cast<const std::uint8_t*>(s.data()) + n);
}

void WriteStrU32(std::vector<std::uint8_t>& out, std::string_view s) {
    const std::size_t n = std::min<std::size_t>(s.size(), 64U * 1024U);
    WriteU32Be(out, static_cast<std::uint32_t>(n));
    out.insert(out.end(), reinterpret_cast<const std::uint8_t*>(s.data()),
               reinterpret_cast<const std::uint8_t*>(s.data()) + n);
}

} // namespace

Result<void> HistoryStore::Load() {
    std::error_code ec;
    if (!std::filesystem::exists(file_path_, ec)) {
        entries_.clear();
        return {};
    }
    auto raw = ReadWholeFile(file_path_, 8U * 1024U * 1024U);
    if (!raw) {
        return std::unexpected(raw.error());
    }
    if (raw->size() < 8U) {
        return MakeError(ErrorCode::ParseError, "Invalid history file size");
    }
    const auto data = std::span<const std::uint8_t>(
        reinterpret_cast<const std::uint8_t*>(raw->data()), raw->size());
    const bool is_v1 = std::memcmp(data.data(), kHistMagicV1.data(), 4U) == 0;
    const bool is_v2 = std::memcmp(data.data(), kHistMagicV2.data(), 4U) == 0;
    if (!is_v1 && !is_v2) {
        return MakeError(ErrorCode::ParseError, "Invalid history magic");
    }

    auto read_u16 = [&](std::size_t& pos) -> std::uint16_t {
        const auto v = ReadU16Be(data.data() + pos);
        pos += 2U;
        return v;
    };
    auto read_u32 = [&](std::size_t& pos) -> std::uint32_t {
        const auto v = ReadU32Be(data.data() + pos);
        pos += 4U;
        return v;
    };
    auto read_u64 = [&](std::size_t& pos) -> std::uint64_t {
        const auto v = ReadU64Be(data.data() + pos);
        pos += 8U;
        return v;
    };

    std::size_t pos = 4U;
    const std::uint32_t count = read_u32(pos);
    std::vector<HistoryEntry> loaded;
    loaded.reserve(std::min<std::size_t>(count, kMaxEntries));

    for (std::uint32_t i = 0; i < count && i < kMaxEntries; ++i) {
        if (pos + 8U + 1U + 32U + 4U + 8U + 1U + 8U + 2U > data.size()) {
            break;
        }
        HistoryEntry e{};
        e.id = read_u64(pos);
        e.direction = static_cast<TransferDirection>(data[pos++]);
        std::memcpy(e.peer_fingerprint.data(), data.data() + pos, 32U);
        pos += 32U;
        e.file_count = read_u32(pos);
        e.total_bytes = read_u64(pos);
        e.status = static_cast<TransferStatus>(data[pos++]);
        e.timestamp_unix = static_cast<std::int64_t>(read_u64(pos));

        auto read_str_val = [&](std::string& dst) -> bool {
            if (pos + 2U > data.size()) {
                return false;
            }
            const std::uint16_t len = read_u16(pos);
            if (pos + len > data.size()) {
                return false;
            }
            dst.assign(reinterpret_cast<const char*>(data.data() + pos), len);
            pos += len;
            return true;
        };
        auto read_str_u32 = [&](std::string& dst) -> bool {
            if (pos + 4U > data.size()) {
                return false;
            }
            const std::uint32_t len = read_u32(pos);
            if (len > 64U * 1024U || pos + len > data.size()) {
                return false;
            }
            dst.assign(reinterpret_cast<const char*>(data.data() + pos), len);
            pos += len;
            return true;
        };
        if (!read_str_val(e.peer_name) || !read_str_val(e.summary) ||
            !read_str_val(e.error_message)) {
            break;
        }
        if (is_v2) {
            if (pos >= data.size()) {
                break;
            }
            e.is_text = (data[pos++] != 0U);
            if (!read_str_val(e.primary_path) || !read_str_u32(e.text_content)) {
                break;
            }
        }
        loaded.push_back(std::move(e));
    }
    entries_ = std::move(loaded);
    return {};
}

Result<void> HistoryStore::SaveAtomic() const {
    std::vector<std::uint8_t> out;
    out.insert(out.end(), kHistMagicV2.begin(), kHistMagicV2.end());
    WriteU32Be(out, static_cast<std::uint32_t>(entries_.size()));
    for (const auto& e : entries_) {
        WriteU64Be(out, e.id);
        out.push_back(static_cast<std::uint8_t>(e.direction));
        out.insert(out.end(), e.peer_fingerprint.begin(), e.peer_fingerprint.end());
        WriteU32Be(out, static_cast<std::uint32_t>(e.file_count));
        WriteU64Be(out, e.total_bytes);
        out.push_back(static_cast<std::uint8_t>(e.status));
        WriteU64Be(out, static_cast<std::uint64_t>(e.timestamp_unix));
        WriteStr(out, e.peer_name);
        WriteStr(out, e.summary);
        WriteStr(out, e.error_message);
        out.push_back(e.is_text ? 1U : 0U);
        WriteStr(out, e.primary_path);
        WriteStrU32(out, e.text_content);
    }

    return AtomicWriteFile(file_path_, std::as_bytes(std::span<const std::uint8_t>(out)));
}

void HistoryStore::Add(HistoryEntry entry) {
    entries_.insert(entries_.begin(), std::move(entry));
    if (entries_.size() > kMaxEntries) {
        entries_.resize(kMaxEntries);
    }
    (void)SaveAtomic();
}

void HistoryStore::Clear() {
    entries_.clear();
    (void)SaveAtomic();
}

} // namespace pigeon

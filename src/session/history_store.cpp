#include "session/history_store.hpp"

#include "platform/file.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <format>

namespace pigeon {

namespace {

constexpr std::array<std::uint8_t, 4> kHistMagicV1{'P', 'G', 'H', '1'};
constexpr std::array<std::uint8_t, 4> kHistMagicV2{'P', 'G', 'H', '2'};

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

void WriteStr(std::vector<std::uint8_t>& out, std::string_view s) {
    const std::size_t n = std::min<std::size_t>(s.size(), 1024U);
    WriteU16(out, static_cast<std::uint16_t>(n));
    out.insert(out.end(), reinterpret_cast<const std::uint8_t*>(s.data()),
               reinterpret_cast<const std::uint8_t*>(s.data()) + n);
}

void WriteStrU32(std::vector<std::uint8_t>& out, std::string_view s) {
    const std::size_t n = std::min<std::size_t>(s.size(), 64U * 1024U);
    WriteU32(out, static_cast<std::uint32_t>(n));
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
    auto f = NativeFile::OpenReadOnly(file_path_);
    if (!f) {
        return std::unexpected(f.error());
    }
    auto sz = f->Size();
    if (!sz || *sz < 8U || *sz > 8U * 1024U * 1024U) {
        return MakeError(ErrorCode::ParseError, "Invalid history file size");
    }
    std::vector<std::uint8_t> data(static_cast<std::size_t>(*sz));
    std::size_t got = 0;
    while (got < data.size()) {
        auto n = f->ReadAt(got, std::span<std::byte>(reinterpret_cast<std::byte*>(data.data() + got),
                                                     data.size() - got));
        if (!n || *n == 0U) {
            return MakeError(ErrorCode::IoError, "Short read on history file");
        }
        got += *n;
    }
    const bool is_v1 = std::memcmp(data.data(), kHistMagicV1.data(), 4U) == 0;
    const bool is_v2 = std::memcmp(data.data(), kHistMagicV2.data(), 4U) == 0;
    if (!is_v1 && !is_v2) {
        return MakeError(ErrorCode::ParseError, "Invalid history magic");
    }

    auto read_u16 = [&](std::size_t& pos) -> std::uint16_t {
        const auto v =
            static_cast<std::uint16_t>((static_cast<std::uint16_t>(data[pos]) << 8U) | data[pos + 1U]);
        pos += 2U;
        return v;
    };
    auto read_u32 = [&](std::size_t& pos) -> std::uint32_t {
        const std::uint32_t v = (static_cast<std::uint32_t>(data[pos]) << 24U) |
                                (static_cast<std::uint32_t>(data[pos + 1U]) << 16U) |
                                (static_cast<std::uint32_t>(data[pos + 2U]) << 8U) |
                                static_cast<std::uint32_t>(data[pos + 3U]);
        pos += 4U;
        return v;
    };
    auto read_u64 = [&](std::size_t& pos) -> std::uint64_t {
        std::uint64_t v = 0;
        for (int b = 0; b < 8; ++b) {
            v = (v << 8U) | data[pos++];
        }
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

        auto read_str = [&]() -> bool {
            if (pos + 2U > data.size()) {
                return false;
            }
            const std::uint16_t len = read_u16(pos);
            if (pos + len > data.size()) {
                return false;
            }
            pos += len;
            return true;
        };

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
        (void)read_str;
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
    WriteU32(out, static_cast<std::uint32_t>(entries_.size()));
    for (const auto& e : entries_) {
        WriteU64(out, e.id);
        out.push_back(static_cast<std::uint8_t>(e.direction));
        out.insert(out.end(), e.peer_fingerprint.begin(), e.peer_fingerprint.end());
        WriteU32(out, static_cast<std::uint32_t>(e.file_count));
        WriteU64(out, e.total_bytes);
        out.push_back(static_cast<std::uint8_t>(e.status));
        WriteU64(out, static_cast<std::uint64_t>(e.timestamp_unix));
        WriteStr(out, e.peer_name);
        WriteStr(out, e.summary);
        WriteStr(out, e.error_message);
        out.push_back(e.is_text ? 1U : 0U);
        WriteStr(out, e.primary_path);
        WriteStrU32(out, e.text_content);
    }

    auto tmp = file_path_;
    tmp += ".tmp";
    {
        auto f = NativeFile::CreateTruncated(tmp, true);
        if (!f) {
            return std::unexpected(f.error());
        }
        std::size_t written = 0;
        while (written < out.size()) {
            auto n = f->WriteAt(written,
                                std::span<const std::byte>(
                                    reinterpret_cast<const std::byte*>(out.data() + written),
                                    out.size() - written));
            if (!n) {
                return std::unexpected(n.error());
            }
            written += *n;
        }
        if (auto fl = f->Flush(); !fl) {
            return std::unexpected(fl.error());
        }
    }
    std::error_code ec;
    std::filesystem::rename(tmp, file_path_, ec);
    if (ec) {
        std::filesystem::remove(tmp, ec);
        return MakeError(ErrorCode::IoError,
                         std::format("Atomic rename of history failed: {}", ec.message()));
    }
    return {};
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

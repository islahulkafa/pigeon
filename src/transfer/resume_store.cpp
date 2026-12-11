#include "transfer/resume_store.hpp"

#include "core/encoding.hpp"
#include "platform/file_io.hpp"
#include "transfer/checkpoint_codec.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <format>
#include <sstream>
#include <vector>

namespace pigeon {

namespace {

[[nodiscard]] bool HexDecodeInto(std::string_view hex, std::span<std::uint8_t> out) noexcept {
    auto bytes = HexDecode(hex);
    if (!bytes || bytes->size() != out.size()) {
        return false;
    }
    std::memcpy(out.data(), bytes->data(), out.size());
    return true;
}

[[nodiscard]] std::string EscapeTabNewline(std::string_view in) { return TsvEscape(in); }

[[nodiscard]] std::string UnescapeTabNewline(std::string_view in) {
    return TsvUnescape(in).value_or(std::string(in));
}

[[nodiscard]] std::vector<std::string_view> SplitTabs(std::string_view line) {
    return SplitTsvLine(line);
}

[[nodiscard]] Result<std::string> ReadTextFile(const std::filesystem::path& path) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        return std::string{};
    }
    auto raw = ReadWholeFile(path, 8ULL * 1024ULL * 1024ULL);
    if (!raw) {
        return std::unexpected(raw.error());
    }
    return std::string(reinterpret_cast<const char*>(raw->data()), raw->size());
}

[[nodiscard]] Result<void> WriteTextFileAtomic(const std::filesystem::path& path,
                                               std::string_view body) {
    return AtomicWriteFile(
        path, std::span<const std::byte>(reinterpret_cast<const std::byte*>(body.data()),
                                         body.size()));
}

} // namespace

Result<void> SavePartialCheckpoint(const std::filesystem::path& dest_root,
                                   std::string_view resume_key, const PartialCheckpoint& ckpt) {
    if (dest_root.empty() || resume_key.empty()) {
        return MakeError(ErrorCode::InvalidArgument, "Empty dest_root or resume_key");
    }
    const auto ckpt_path = dest_root / ".pigeon-partial" / std::format("{}.ckpt", resume_key);
    const auto raw = EncodeCheckpointBinary(ckpt);
    return AtomicWriteFile(ckpt_path, std::as_bytes(std::span<const std::uint8_t>(raw)));
}

std::optional<PartialCheckpoint> LoadPartialCheckpoint(const std::filesystem::path& dest_root,
                                                       std::string_view resume_key) noexcept {
    if (dest_root.empty() || resume_key.empty()) {
        return std::nullopt;
    }
    const auto ckpt_path = dest_root / ".pigeon-partial" / std::format("{}.ckpt", resume_key);
    auto raw = ReadWholeFile(ckpt_path, kCkptBinarySize);
    if (!raw || raw->size() != kCkptBinarySize) {
        return std::nullopt;
    }
    return DecodeCheckpointBinary(
        std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(raw->data()),
                                      raw->size()));
}

void RemovePartialCheckpoint(const std::filesystem::path& dest_root,
                             std::string_view resume_key) noexcept {
    if (dest_root.empty() || resume_key.empty()) {
        return;
    }
    std::error_code ec;
    const auto ckpt_path = dest_root / ".pigeon-partial" / std::format("{}.ckpt", resume_key);
    std::filesystem::remove(ckpt_path, ec);
}

Result<void> CheckpointStore::Load() {
    auto text = ReadTextFile(file_path_);
    if (!text) {
        return std::unexpected(text.error());
    }
    std::scoped_lock lock(mu_);
    entries_.clear();
    std::istringstream iss(*text);
    std::string line;
    const std::int64_t now = NowUnixSeconds();
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const auto cols = SplitTabs(line);
        if (cols.size() != 4U) {
            continue;
        }
        const std::int64_t updated = std::strtoll(std::string(cols[1]).c_str(), nullptr, 10);
        if ((now - updated) > kTtlSeconds) {
            continue;
        }
        std::array<std::uint8_t, kCkptBinarySize> bin{};
        if (!HexDecodeInto(cols[3], bin)) {
            continue;
        }
        auto ckpt = DecodeCheckpointBinary(bin);
        if (!ckpt) {
            continue;
        }
        entries_.emplace(std::string(cols[0]), Entry{.ckpt = *ckpt, .updated_unix = updated});
    }
    return {};
}

Result<void> CheckpointStore::SaveAtomic() const {
    std::string body;
    {
        std::scoped_lock lock(mu_);
        for (const auto& [k, v] : entries_) {
            const auto bin = EncodeCheckpointBinary(v.ckpt);
            body += std::format("{}\t{}\t{}\t{}\n", k, v.updated_unix, v.ckpt.offset,
                                HexEncode(bin));
        }
    }
    return WriteTextFileAtomic(file_path_, body);
}

void CheckpointStore::PruneLocked(std::int64_t now_unix) noexcept {
    std::erase_if(entries_, [&](const auto& kv) {
        return (now_unix - kv.second.updated_unix) > kTtlSeconds;
    });
    while (entries_.size() > kMaxEntries) {
        auto oldest = std::min_element(entries_.begin(), entries_.end(),
                                       [](const auto& a, const auto& b) {
                                           return a.second.updated_unix < b.second.updated_unix;
                                       });
        entries_.erase(oldest);
    }
}

void CheckpointStore::Put(std::string resume_key, const PartialCheckpoint& ckpt) {
    {
        std::scoped_lock lock(mu_);
        const std::int64_t now = NowUnixSeconds();
        entries_[std::move(resume_key)] = Entry{.ckpt = ckpt, .updated_unix = now};
        PruneLocked(now);
    }
    (void)SaveAtomic();
}

std::optional<PartialCheckpoint> CheckpointStore::Get(std::string_view resume_key) const {
    std::scoped_lock lock(mu_);
    auto it = entries_.find(std::string(resume_key));
    if (it == entries_.end()) {
        return std::nullopt;
    }
    if ((NowUnixSeconds() - it->second.updated_unix) > kTtlSeconds) {
        return std::nullopt;
    }
    return it->second.ckpt;
}

void CheckpointStore::Remove(std::string_view resume_key) {
    bool erased = false;
    {
        std::scoped_lock lock(mu_);
        erased = entries_.erase(std::string(resume_key)) > 0U;
    }
    if (erased) {
        (void)SaveAtomic();
    }
}

void CheckpointStore::Clear() {
    {
        std::scoped_lock lock(mu_);
        entries_.clear();
    }
    (void)SaveAtomic();
}

Result<void> CompletedResumeStore::Load() {
    auto text = ReadTextFile(file_path_);
    if (!text) {
        return std::unexpected(text.error());
    }
    std::scoped_lock lock(mu_);
    entries_.clear();
    std::istringstream iss(*text);
    std::string line;
    const std::int64_t now = NowUnixSeconds();
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const auto cols = SplitTabs(line);
        if (cols.size() != 5U) {
            continue;
        }
        const std::int64_t completed = std::strtoll(std::string(cols[4]).c_str(), nullptr, 10);
        if ((now - completed) > kTtlSeconds) {
            continue;
        }
        Sha256Digest sha{};
        if (!HexDecodeInto(cols[3], sha)) {
            continue;
        }
        CompletedResumeEntry e;
        e.final_path = Utf8ToPath(UnescapeTabNewline(cols[1]));
        e.file_size = std::strtoull(std::string(cols[2]).c_str(), nullptr, 10);
        e.full_sha256 = sha;
        e.completed_unix = completed;
        entries_.emplace(std::string(cols[0]), std::move(e));
    }
    return {};
}

Result<void> CompletedResumeStore::SaveAtomic() const {
    std::string body;
    {
        std::scoped_lock lock(mu_);
        for (const auto& [k, v] : entries_) {
            body += std::format("{}\t{}\t{}\t{}\t{}\n", k,
                                EscapeTabNewline(PathToUtf8(v.final_path)), v.file_size,
                                HexEncode(v.full_sha256), v.completed_unix);
        }
    }
    return WriteTextFileAtomic(file_path_, body);
}

void CompletedResumeStore::PruneLocked(std::int64_t now_unix) noexcept {
    std::erase_if(entries_, [&](const auto& kv) {
        return (now_unix - kv.second.completed_unix) > kTtlSeconds;
    });
    while (entries_.size() > kMaxEntries) {
        auto oldest = std::min_element(entries_.begin(), entries_.end(),
                                       [](const auto& a, const auto& b) {
                                           return a.second.completed_unix <
                                                  b.second.completed_unix;
                                       });
        entries_.erase(oldest);
    }
}

void CompletedResumeStore::Record(std::string resume_key, std::filesystem::path final_path,
                                  std::uint64_t file_size, const Sha256Digest& full_sha256) {
    {
        std::scoped_lock lock(mu_);
        const std::int64_t now = NowUnixSeconds();
        entries_[std::move(resume_key)] = CompletedResumeEntry{
            .final_path = std::move(final_path),
            .file_size = file_size,
            .full_sha256 = full_sha256,
            .completed_unix = now,
        };
        PruneLocked(now);
    }
    (void)SaveAtomic();
}

std::optional<CompletedResumeEntry>
CompletedResumeStore::LookupValid(std::string_view resume_key, std::uint64_t expected_size,
                                  bool verify_disk_file) const {
    std::scoped_lock lock(mu_);
    auto it = entries_.find(std::string(resume_key));
    if (it == entries_.end()) {
        return std::nullopt;
    }
    if ((NowUnixSeconds() - it->second.completed_unix) > kTtlSeconds) {
        return std::nullopt;
    }
    if (it->second.file_size != expected_size) {
        return std::nullopt;
    }
    if (verify_disk_file) {
        std::error_code ec;
        if (!std::filesystem::exists(it->second.final_path, ec) ||
            !std::filesystem::is_regular_file(it->second.final_path, ec)) {
            return std::nullopt;
        }
        const auto disk_sz = std::filesystem::file_size(it->second.final_path, ec);
        if (ec || disk_sz != expected_size) {
            return std::nullopt;
        }
    }
    return it->second;
}

void CompletedResumeStore::Remove(std::string_view resume_key) {
    bool erased = false;
    {
        std::scoped_lock lock(mu_);
        erased = entries_.erase(std::string(resume_key)) > 0U;
    }
    if (erased) {
        (void)SaveAtomic();
    }
}

void CompletedResumeStore::Clear() {
    {
        std::scoped_lock lock(mu_);
        entries_.clear();
    }
    (void)SaveAtomic();
}

std::string SenderCheckpointCache::ComputeSourceKey(const std::filesystem::path& path,
                                                    std::uint64_t size, std::int64_t mtime_ns) {
    Sha256 hasher;
    const std::string utf8 = PathToUtf8(path);
    hasher.Update(std::span<const std::uint8_t>(
        reinterpret_cast<const std::uint8_t*>(utf8.data()), utf8.size()));
    std::vector<std::uint8_t> meta;
    meta.reserve(16U);
    WriteU64Le(meta, size);
    WriteU64Le(meta, static_cast<std::uint64_t>(mtime_ns));
    hasher.Update(meta);
    const auto d = hasher.Finalize();
    return HexEncode(std::span<const std::uint8_t>(d.data(), 16U));
}

std::optional<std::int64_t>
SenderCheckpointCache::FileMtimeNs(const std::filesystem::path& path) noexcept {
    std::error_code ec;
    const auto ft = std::filesystem::last_write_time(path, ec);
    if (ec) {
        return std::nullopt;
    }
    return std::chrono::duration_cast<std::chrono::nanoseconds>(ft.time_since_epoch()).count();
}

Result<void> SenderCheckpointCache::Load() {
    auto text = ReadTextFile(file_path_);
    if (!text) {
        return std::unexpected(text.error());
    }
    std::scoped_lock lock(mu_);
    entries_.clear();
    std::istringstream iss(*text);
    std::string line;
    const std::int64_t now = NowUnixSeconds();
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const auto cols = SplitTabs(line);
        if (cols.size() != 3U) {
            continue;
        }
        const std::int64_t updated = std::strtoll(std::string(cols[1]).c_str(), nullptr, 10);
        if ((now - updated) > kTtlSeconds) {
            continue;
        }
        std::array<std::uint8_t, kCkptBinarySize> bin{};
        if (!HexDecodeInto(cols[2], bin)) {
            continue;
        }
        auto ckpt = DecodeCheckpointBinary(bin);
        if (!ckpt) {
            continue;
        }
        entries_.emplace(std::string(cols[0]), SenderCheckpointEntry{
                                                   .offset = ckpt->offset,
                                                   .midstate = ckpt->midstate,
                                                   .prefix_sha256 = ckpt->prefix_sha256,
                                                   .updated_unix = updated,
                                               });
    }
    return {};
}

Result<void> SenderCheckpointCache::SaveAtomic() const {
    std::string body;
    {
        std::scoped_lock lock(mu_);
        for (const auto& [k, v] : entries_) {
            const PartialCheckpoint ckpt{
                .offset = v.offset,
                .midstate = v.midstate,
                .prefix_sha256 = v.prefix_sha256,
            };
            body += std::format("{}\t{}\t{}\n", k, v.updated_unix,
                                HexEncode(EncodeCheckpointBinary(ckpt)));
        }
    }
    return WriteTextFileAtomic(file_path_, body);
}

void SenderCheckpointCache::PruneLocked(std::int64_t now_unix) noexcept {
    std::erase_if(entries_, [&](const auto& kv) {
        return (now_unix - kv.second.updated_unix) > kTtlSeconds;
    });
    while (entries_.size() > kMaxEntries) {
        auto oldest = std::min_element(entries_.begin(), entries_.end(),
                                       [](const auto& a, const auto& b) {
                                           return a.second.updated_unix < b.second.updated_unix;
                                       });
        entries_.erase(oldest);
    }
}

void SenderCheckpointCache::Put(std::string source_key, std::uint64_t offset,
                                const Sha256State& midstate, const Sha256Digest& prefix_sha256) {
    {
        std::scoped_lock lock(mu_);
        const std::int64_t now = NowUnixSeconds();
        entries_[std::move(source_key)] = SenderCheckpointEntry{
            .offset = offset,
            .midstate = midstate,
            .prefix_sha256 = prefix_sha256,
            .updated_unix = now,
        };
        PruneLocked(now);
    }
    (void)SaveAtomic();
}

std::optional<SenderCheckpointEntry>
SenderCheckpointCache::Get(std::string_view source_key) const {
    std::scoped_lock lock(mu_);
    auto it = entries_.find(std::string(source_key));
    if (it == entries_.end()) {
        return std::nullopt;
    }
    if ((NowUnixSeconds() - it->second.updated_unix) > kTtlSeconds) {
        return std::nullopt;
    }
    return it->second;
}

void SenderCheckpointCache::Clear() {
    {
        std::scoped_lock lock(mu_);
        entries_.clear();
    }
    (void)SaveAtomic();
}

} // namespace pigeon

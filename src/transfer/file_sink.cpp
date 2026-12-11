#include "transfer/file_sink.hpp"

#include "crypto/sha256.hpp"
#include "protocol/path_sanitizer.hpp"

#include <atomic>
#include <format>

namespace pigeon {

namespace {

std::atomic<std::uint64_t> g_part_counter{1};

} // namespace

std::string ComputeResumeKeyHex(const Fingerprint& sender_fp, std::string_view rel_path,
                                std::uint64_t size) {
    Sha256 hasher;
    hasher.Update(sender_fp);
    const std::uint8_t sep = '|';
    hasher.Update(std::span<const std::uint8_t>(&sep, 1U));
    hasher.Update(std::span<const std::uint8_t>(
        reinterpret_cast<const std::uint8_t*>(rel_path.data()), rel_path.size()));
    std::array<std::uint8_t, 8> sz_bytes{};
    for (int i = 0; i < 8; ++i) {
        sz_bytes[static_cast<std::size_t>(i)] =
            static_cast<std::uint8_t>((size >> (static_cast<unsigned>(7 - i) * 8U)) & 0xFFU);
    }
    hasher.Update(sz_bytes);
    const auto digest = hasher.Finalize();
    std::string hex;
    hex.reserve(32U);
    for (std::size_t i = 0; i < 16U; ++i) {
        hex += std::format("{:02x}", digest[i]);
    }
    return hex;
}

void PruneStalePartials(const std::filesystem::path& dest_root,
                        std::chrono::hours max_age) noexcept {
    std::error_code ec;
    const auto partial_dir = dest_root / ".pigeon-partial";
    if (!std::filesystem::exists(partial_dir, ec)) {
        return;
    }
    const auto now = std::filesystem::file_time_type::clock::now();
    for (const auto& entry : std::filesystem::directory_iterator(partial_dir, ec)) {
        if (!entry.is_regular_file(ec)) {
            continue;
        }
        const auto mtime = entry.last_write_time(ec);
        if (!ec && (now - mtime) > max_age) {
            std::filesystem::remove(entry.path(), ec);
        }
    }
    if (std::filesystem::is_empty(partial_dir, ec)) {
        std::filesystem::remove(partial_dir, ec);
    }
}

PartialCacheStats InspectPartialCache(const std::filesystem::path& dest_root) noexcept {
    PartialCacheStats stats{};
    std::error_code ec;
    const auto partial_dir = dest_root / ".pigeon-partial";
    if (!std::filesystem::exists(partial_dir, ec)) {
        return stats;
    }
    for (const auto& entry : std::filesystem::directory_iterator(partial_dir, ec)) {
        if (!entry.is_regular_file(ec)) {
            continue;
        }
        const auto sz = entry.file_size(ec);
        if (!ec) {
            stats.total_bytes += sz;
        }
        if (entry.path().extension() == ".part") {
            ++stats.file_count;
        }
    }
    return stats;
}

void ClearPartialCache(const std::filesystem::path& dest_root) noexcept {
    std::error_code ec;
    const auto partial_dir = dest_root / ".pigeon-partial";
    if (std::filesystem::exists(partial_dir, ec)) {
        std::filesystem::remove_all(partial_dir, ec);
    }
}

Result<std::unique_ptr<PathFileSink>>
PathFileSink::Create(const std::filesystem::path& dest_root,
                     const std::filesystem::path& sanitized_rel_path) {
    const auto desired = dest_root / sanitized_rel_path;
    const std::uint64_t seq = g_part_counter.fetch_add(1U, std::memory_order_relaxed);
    std::u8string part_name = desired.filename().u8string();
    const std::string suffix = std::format(".pigeon.{}.part", seq);
    part_name.append(suffix.begin(), suffix.end());
    const auto part_path = desired.parent_path() / std::filesystem::path(part_name);

    auto file = NativeFile::CreateTruncated(part_path, true);
    if (!file) {
        return std::unexpected(file.error());
    }
    return std::unique_ptr<PathFileSink>(
        new PathFileSink(std::move(*file), part_path, desired, 0U));
}

Result<std::unique_ptr<PathFileSink>>
PathFileSink::OpenOrCreateResumable(const std::filesystem::path& dest_root,
                                    const std::filesystem::path& sanitized_rel_path,
                                    std::string_view resume_key) {
    const auto desired = dest_root / sanitized_rel_path;
    const auto partial_dir = dest_root / ".pigeon-partial";
    const auto part_path = partial_dir / std::format("{}.part", resume_key);

    auto file = NativeFile::OpenReadWrite(part_path, true);
    if (!file) {
        return std::unexpected(file.error());
    }
    auto sz = file->Size();
    const std::uint64_t existing = sz.has_value() ? *sz : 0U;
    return std::unique_ptr<PathFileSink>(
        new PathFileSink(std::move(*file), part_path, desired, existing));
}

PathFileSink::~PathFileSink() noexcept {
    if (!committed_ && !aborted_ && !preserved_) {
        Abort();
    }
}

Result<std::size_t> PathFileSink::ReadPrefix(std::uint64_t offset,
                                             std::span<std::byte> out) const {
    return file_.ReadAt(offset, out);
}

Result<void> PathFileSink::SetWriteOffset(std::uint64_t offset) {
    if (offset == 0U && existing_size_ > 0U) {
        if (auto r = file_.SetLength(0U); !r) {
            return std::unexpected(r.error());
        }
        existing_size_ = 0U;
    }
    offset_ = offset;
    return {};
}

Result<void> PathFileSink::TruncateTo(std::uint64_t size) {
    if (auto r = file_.SetLength(size); !r) {
        return std::unexpected(r.error());
    }
    existing_size_ = size;
    if (offset_ > size) {
        offset_ = size;
    }
    return {};
}

Result<void> PathFileSink::Write(std::span<const std::byte> data) {
    if (committed_ || aborted_ || preserved_) {
        return MakeError(ErrorCode::InvalidArgument, "Write on closed PathFileSink");
    }
    std::size_t written = 0;
    while (written < data.size()) {
        auto res = file_.WriteAt(offset_, data.subspan(written));
        if (!res) {
            return std::unexpected(res.error());
        }
        if (*res == 0U) {
            return MakeError(ErrorCode::IoError, "Zero-byte write to file sink");
        }
        offset_ += *res;
        written += *res;
    }
    return {};
}

Result<std::filesystem::path> PathFileSink::Commit() {
    if (committed_ || aborted_ || preserved_) {
        return MakeError(ErrorCode::InvalidArgument, "Commit on already finalized PathFileSink");
    }
    if (auto flush = file_.Flush(); !flush) {
        Abort();
        return std::unexpected(flush.error());
    }
    file_.Close();

    std::error_code ec;
    std::filesystem::create_directories(desired_path_.parent_path(), ec);
    const auto final_path = ResolveCollisionPath(desired_path_);
    std::filesystem::rename(part_path_, final_path, ec);
    if (ec) {
        Abort();
        return MakeError(ErrorCode::IoError,
                         std::format("Failed to rename partial file: {}", ec.message()));
    }
    const auto partial_dir = part_path_.parent_path();
    if (partial_dir.filename() == ".pigeon-partial" &&
        std::filesystem::is_empty(partial_dir, ec)) {
        std::filesystem::remove(partial_dir, ec);
    }
    committed_ = true;
    return final_path;
}

void PathFileSink::PreserveForResume() noexcept {
    if (aborted_ || committed_ || preserved_) {
        return;
    }
    preserved_ = true;
    (void)file_.Flush();
    file_.Close();
}

void PathFileSink::Abort() noexcept {
    if (aborted_ || committed_) {
        return;
    }
    aborted_ = true;
    file_.Close();
    std::error_code ec;
    std::filesystem::remove(part_path_, ec);
    auto ckpt_path = part_path_;
    ckpt_path.replace_extension(".ckpt");
    std::filesystem::remove(ckpt_path, ec);
    const auto partial_dir = part_path_.parent_path();
    if (partial_dir.filename() == ".pigeon-partial" &&
        std::filesystem::is_empty(partial_dir, ec)) {
        std::filesystem::remove(partial_dir, ec);
    }
}

#ifndef _WIN32
Result<std::unique_ptr<FdFileSink>>
FdFileSink::FromOwnedFd(int fd, std::filesystem::path display_path) {
    auto file = NativeFile::FromOwnedFd(fd);
    if (!file) {
        return std::unexpected(file.error());
    }
    auto sz = file->Size();
    const std::uint64_t existing = sz.has_value() ? *sz : 0U;
    return std::unique_ptr<FdFileSink>(
        new FdFileSink(std::move(*file), std::move(display_path), existing));
}

FdFileSink::~FdFileSink() noexcept {
    if (!committed_ && !preserved_) {
        Abort();
    }
}

Result<std::size_t> FdFileSink::ReadPrefix(std::uint64_t offset, std::span<std::byte> out) const {
    return file_.ReadAt(offset, out);
}

Result<void> FdFileSink::SetWriteOffset(std::uint64_t offset) {
    if (offset == 0U && existing_size_ > 0U) {
        if (auto r = file_.SetLength(0U); !r) {
            return std::unexpected(r.error());
        }
        existing_size_ = 0U;
    }
    offset_ = offset;
    return {};
}

Result<void> FdFileSink::TruncateTo(std::uint64_t size) {
    if (auto r = file_.SetLength(size); !r) {
        return std::unexpected(r.error());
    }
    existing_size_ = size;
    if (offset_ > size) {
        offset_ = size;
    }
    return {};
}

Result<void> FdFileSink::Write(std::span<const std::byte> data) {
    std::size_t written = 0;
    while (written < data.size()) {
        auto res = file_.WriteAt(offset_, data.subspan(written));
        if (!res) {
            return std::unexpected(res.error());
        }
        offset_ += *res;
        written += *res;
    }
    return {};
}

Result<std::filesystem::path> FdFileSink::Commit() {
    if (auto flush = file_.Flush(); !flush) {
        return std::unexpected(flush.error());
    }
    file_.Close();
    committed_ = true;
    return display_path_;
}

void FdFileSink::PreserveForResume() noexcept {
    if (committed_ || preserved_) {
        return;
    }
    preserved_ = true;
    (void)file_.Flush();
    file_.Close();
}

void FdFileSink::Abort() noexcept { file_.Close(); }
#endif

} // namespace pigeon

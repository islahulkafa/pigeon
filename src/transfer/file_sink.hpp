#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <string_view>

#include "core/device_info.hpp"
#include "core/result.hpp"
#include "platform/file.hpp"

namespace pigeon {

class FileSink {
public:
    virtual ~FileSink() = default;
    [[nodiscard]] virtual std::uint64_t ExistingSize() const noexcept { return 0; }
    [[nodiscard]] virtual Result<std::size_t> ReadPrefix(std::uint64_t offset,
                                                         std::span<std::byte> out) const {
        (void)offset;
        (void)out;
        return std::size_t{0};
    }
    [[nodiscard]] virtual Result<void> SetWriteOffset(std::uint64_t offset) {
        (void)offset;
        return {};
    }
    [[nodiscard]] virtual Result<void> TruncateTo(std::uint64_t size) {
        (void)size;
        return {};
    }
    [[nodiscard]] virtual Result<void> Write(std::span<const std::byte> data) = 0;
    [[nodiscard]] virtual Result<std::filesystem::path> Commit() = 0;
    virtual void PreserveForResume() noexcept { Abort(); }
    virtual void Abort() noexcept = 0;
};

struct PartialCacheStats {
    std::size_t file_count{0};
    std::uint64_t total_bytes{0};
};

[[nodiscard]] std::string ComputeResumeKeyHex(const Fingerprint& sender_fp,
                                              std::string_view rel_path,
                                              std::uint64_t size);
void PruneStalePartials(const std::filesystem::path& dest_root,
                        std::chrono::hours max_age = std::chrono::hours(24)) noexcept;
[[nodiscard]] PartialCacheStats InspectPartialCache(const std::filesystem::path& dest_root) noexcept;
void ClearPartialCache(const std::filesystem::path& dest_root) noexcept;

class PathFileSink final : public FileSink {
public:
    [[nodiscard]] static Result<std::unique_ptr<PathFileSink>>
    Create(const std::filesystem::path& dest_root, const std::filesystem::path& sanitized_rel_path);

    [[nodiscard]] static Result<std::unique_ptr<PathFileSink>>
    OpenOrCreateResumable(const std::filesystem::path& dest_root,
                          const std::filesystem::path& sanitized_rel_path,
                          std::string_view resume_key);

    ~PathFileSink() noexcept override;

    PathFileSink(const PathFileSink&) = delete;
    PathFileSink& operator=(const PathFileSink&) = delete;

    [[nodiscard]] std::uint64_t ExistingSize() const noexcept override { return existing_size_; }
    [[nodiscard]] Result<std::size_t> ReadPrefix(std::uint64_t offset,
                                                 std::span<std::byte> out) const override;
    [[nodiscard]] Result<void> SetWriteOffset(std::uint64_t offset) override;
    [[nodiscard]] Result<void> TruncateTo(std::uint64_t size) override;
    [[nodiscard]] Result<void> Write(std::span<const std::byte> data) override;
    [[nodiscard]] Result<std::filesystem::path> Commit() override;
    void PreserveForResume() noexcept override;
    void Abort() noexcept override;

private:
    PathFileSink(NativeFile file, std::filesystem::path part_path,
                 std::filesystem::path desired_path, std::uint64_t existing_size) noexcept
        : file_(std::move(file)), part_path_(std::move(part_path)),
          desired_path_(std::move(desired_path)), existing_size_(existing_size) {}

    NativeFile file_;
    std::filesystem::path part_path_;
    std::filesystem::path desired_path_;
    std::uint64_t existing_size_{0};
    std::uint64_t offset_{0};
    bool committed_{false};
    bool aborted_{false};
    bool preserved_{false};
};

#ifndef _WIN32
class FdFileSink final : public FileSink {
public:
    [[nodiscard]] static Result<std::unique_ptr<FdFileSink>>
    FromOwnedFd(int fd, std::filesystem::path display_path);

    ~FdFileSink() noexcept override;

    [[nodiscard]] std::uint64_t ExistingSize() const noexcept override { return existing_size_; }
    [[nodiscard]] Result<std::size_t> ReadPrefix(std::uint64_t offset,
                                                 std::span<std::byte> out) const override;
    [[nodiscard]] Result<void> SetWriteOffset(std::uint64_t offset) override;
    [[nodiscard]] Result<void> TruncateTo(std::uint64_t size) override;
    [[nodiscard]] Result<void> Write(std::span<const std::byte> data) override;
    [[nodiscard]] Result<std::filesystem::path> Commit() override;
    void PreserveForResume() noexcept override;
    void Abort() noexcept override;

private:
    FdFileSink(NativeFile file, std::filesystem::path display_path,
               std::uint64_t existing_size) noexcept
        : file_(std::move(file)), display_path_(std::move(display_path)),
          existing_size_(existing_size) {}

    NativeFile file_;
    std::filesystem::path display_path_;
    std::uint64_t existing_size_{0};
    std::uint64_t offset_{0};
    bool committed_{false};
    bool preserved_{false};
};
#endif

} // namespace pigeon

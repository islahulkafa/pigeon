#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "core/result.hpp"
#include "crypto/sha256.hpp"

namespace pigeon {

inline constexpr std::uint64_t kCheckpointIntervalBytes = 16ULL * 1024ULL * 1024ULL;

struct PartialCheckpoint {
    std::uint64_t offset{0};
    Sha256State midstate{};
    Sha256Digest prefix_sha256{};
};

[[nodiscard]] Result<void> SavePartialCheckpoint(const std::filesystem::path& dest_root,
                                                 std::string_view resume_key,
                                                 const PartialCheckpoint& ckpt);
[[nodiscard]] std::optional<PartialCheckpoint>
LoadPartialCheckpoint(const std::filesystem::path& dest_root, std::string_view resume_key) noexcept;
void RemovePartialCheckpoint(const std::filesystem::path& dest_root,
                             std::string_view resume_key) noexcept;

class CheckpointStore {
public:
    explicit CheckpointStore(std::filesystem::path file_path)
        : file_path_(std::move(file_path)) {}

    [[nodiscard]] Result<void> Load();
    [[nodiscard]] Result<void> SaveAtomic() const;

    void Put(std::string resume_key, const PartialCheckpoint& ckpt);
    [[nodiscard]] std::optional<PartialCheckpoint> Get(std::string_view resume_key) const;
    void Remove(std::string_view resume_key);
    void Clear();

private:
    struct Entry {
        PartialCheckpoint ckpt;
        std::int64_t updated_unix{0};
    };

    static constexpr std::size_t kMaxEntries = 512U;
    static constexpr std::int64_t kTtlSeconds = 24 * 3600;

    void PruneLocked(std::int64_t now_unix) noexcept;

    mutable std::mutex mu_;
    std::filesystem::path file_path_;
    std::unordered_map<std::string, Entry> entries_;
};

struct CompletedResumeEntry {
    std::filesystem::path final_path;
    std::uint64_t file_size{0};
    Sha256Digest full_sha256{};
    std::int64_t completed_unix{0};
};

class CompletedResumeStore {
public:
    explicit CompletedResumeStore(std::filesystem::path file_path)
        : file_path_(std::move(file_path)) {}

    [[nodiscard]] Result<void> Load();
    [[nodiscard]] Result<void> SaveAtomic() const;

    void Record(std::string resume_key, std::filesystem::path final_path, std::uint64_t file_size,
                const Sha256Digest& full_sha256);
    [[nodiscard]] std::optional<CompletedResumeEntry>
    LookupValid(std::string_view resume_key, std::uint64_t expected_size,
                bool verify_disk_file = true) const;
    void Remove(std::string_view resume_key);
    void Clear();

private:
    static constexpr std::size_t kMaxEntries = 2048U;
    static constexpr std::int64_t kTtlSeconds = 24 * 3600;

    void PruneLocked(std::int64_t now_unix) noexcept;

    mutable std::mutex mu_;
    std::filesystem::path file_path_;
    std::unordered_map<std::string, CompletedResumeEntry> entries_;
};

struct SenderCheckpointEntry {
    std::uint64_t offset{0};
    Sha256State midstate{};
    Sha256Digest prefix_sha256{};
    std::int64_t updated_unix{0};
};

class SenderCheckpointCache {
public:
    explicit SenderCheckpointCache(std::filesystem::path file_path)
        : file_path_(std::move(file_path)) {}

    [[nodiscard]] static std::string ComputeSourceKey(const std::filesystem::path& path,
                                                      std::uint64_t size,
                                                      std::int64_t mtime_ns);
    [[nodiscard]] static std::optional<std::int64_t> FileMtimeNs(
        const std::filesystem::path& path) noexcept;

    [[nodiscard]] Result<void> Load();
    [[nodiscard]] Result<void> SaveAtomic() const;

    void Put(std::string source_key, std::uint64_t offset, const Sha256State& midstate,
             const Sha256Digest& prefix_sha256);
    [[nodiscard]] std::optional<SenderCheckpointEntry> Get(std::string_view source_key) const;
    void Clear();

private:
    static constexpr std::size_t kMaxEntries = 2048U;
    static constexpr std::int64_t kTtlSeconds = 24 * 3600;

    void PruneLocked(std::int64_t now_unix) noexcept;

    mutable std::mutex mu_;
    std::filesystem::path file_path_;
    std::unordered_map<std::string, SenderCheckpointEntry> entries_;
};

struct TransferResumeContext {
    CompletedResumeStore* completed_store{nullptr};
    SenderCheckpointCache* sender_cache{nullptr};
    CheckpointStore* recv_checkpoint_store{nullptr};
    std::filesystem::path dest_root;
    std::vector<std::filesystem::path> source_paths;
};

} // namespace pigeon

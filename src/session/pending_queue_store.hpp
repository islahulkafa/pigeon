#pragma once

#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

#include "core/device_info.hpp"
#include "core/result.hpp"

namespace pigeon {

struct PersistedSendItem {
    std::uint64_t id{0};
    std::string peer_name;
    Fingerprint peer_fingerprint{};
    std::string last_ip;
    std::uint16_t last_port{0};
    std::vector<std::filesystem::path> source_paths;
    std::size_t file_count{0};
    std::uint64_t total_bytes{0};
    std::uint64_t bytes_transferred{0};
    std::int64_t created_unix{0};
};

class PendingQueueStore {
public:
    explicit PendingQueueStore(std::filesystem::path file_path)
        : file_path_(std::move(file_path)) {}

    [[nodiscard]] Result<void> Load();
    [[nodiscard]] Result<void> SaveAtomic() const;

    void Upsert(PersistedSendItem item);
    void Remove(std::uint64_t id);
    void Clear();
    [[nodiscard]] std::vector<PersistedSendItem> Items() const;

private:
    static constexpr std::size_t kMaxItems = 128U;
    static constexpr std::int64_t kMaxAgeSeconds = 7 * 24 * 3600;

    void PruneLocked(std::int64_t now_unix) noexcept;

    mutable std::mutex mu_;
    std::filesystem::path file_path_;
    std::vector<PersistedSendItem> items_;
};

} // namespace pigeon

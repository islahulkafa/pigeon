#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "core/device_info.hpp"
#include "core/result.hpp"

namespace pigeon {

enum class TransferDirection : std::uint8_t { Send = 0, Receive = 1 };

enum class TransferStatus : std::uint8_t {
    PendingAccept = 0,
    Transferring = 1,
    Completed = 2,
    Declined = 3,
    Cancelled = 4,
    Failed = 5,
    Paused = 6
};

struct HistoryEntry {
    std::uint64_t id{0};
    TransferDirection direction{TransferDirection::Receive};
    std::string peer_name;
    Fingerprint peer_fingerprint{};
    std::size_t file_count{0};
    std::uint64_t total_bytes{0};
    TransferStatus status{TransferStatus::Completed};
    std::int64_t timestamp_unix{0};
    std::string summary;
    std::string error_message;
    bool is_text{false};
    std::string primary_path;
    std::string text_content;
};

class HistoryStore {
public:
    explicit HistoryStore(std::filesystem::path file_path) : file_path_(std::move(file_path)) {}

    [[nodiscard]] Result<void> Load();
    [[nodiscard]] Result<void> SaveAtomic() const;

    void Add(HistoryEntry entry);
    void Clear();
    [[nodiscard]] const std::vector<HistoryEntry>& Entries() const noexcept { return entries_; }

private:
    static constexpr std::size_t kMaxEntries = 500U;
    std::filesystem::path file_path_;
    std::vector<HistoryEntry> entries_;
};

} // namespace pigeon

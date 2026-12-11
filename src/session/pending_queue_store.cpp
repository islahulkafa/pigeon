#include "session/pending_queue_store.hpp"

#include "core/encoding.hpp"
#include "platform/file_io.hpp"

#include <algorithm>
#include <cstring>
#include <cstdlib>
#include <format>
#include <sstream>

namespace pigeon {

namespace {

[[nodiscard]] std::string EscapePipeField(std::string_view in) {
    std::string out = TsvEscape(in);
    std::string final_out;
    final_out.reserve(out.size());
    for (char c : out) {
        if (c == '|') {
            final_out += "\\p";
        } else {
            final_out.push_back(c);
        }
    }
    return final_out;
}

[[nodiscard]] std::string UnescapePipeField(std::string_view in) {
    std::string out;
    out.reserve(in.size());
    for (std::size_t i = 0; i < in.size(); ++i) {
        if (in[i] == '\\' && i + 1U < in.size()) {
            const char next = in[++i];
            if (next == 't') {
                out.push_back('\t');
            } else if (next == 'n') {
                out.push_back('\n');
            } else if (next == 'r') {
                out.push_back('\r');
            } else if (next == 'p') {
                out.push_back('|');
            } else {
                out.push_back(next);
            }
        } else {
            out.push_back(in[i]);
        }
    }
    return out;
}

[[nodiscard]] std::vector<std::string_view> SplitBy(std::string_view s, char delim) {
    if (delim == '\t') {
        return SplitTsvLine(s);
    }
    std::vector<std::string_view> out;
    std::size_t pos = 0;
    while (pos <= s.size()) {
        const std::size_t next = s.find(delim, pos);
        if (next == std::string_view::npos) {
            out.push_back(s.substr(pos));
            break;
        }
        out.push_back(s.substr(pos, next - pos));
        pos = next + 1U;
    }
    return out;
}

[[nodiscard]] std::optional<Fingerprint> DecodeFingerprintHex(std::string_view hex) noexcept {
    auto bytes = HexDecode(hex);
    Fingerprint fp{};
    if (!bytes || bytes->size() != fp.size()) {
        return std::nullopt;
    }
    std::memcpy(fp.data(), bytes->data(), fp.size());
    return fp;
}

[[nodiscard]] bool AllSourcesExist(const std::vector<std::filesystem::path>& paths) noexcept {
    if (paths.empty()) {
        return false;
    }
    std::error_code ec;
    for (const auto& p : paths) {
        if (!std::filesystem::exists(p, ec)) {
            return false;
        }
    }
    return true;
}

} // namespace

Result<void> PendingQueueStore::Load() {
    std::error_code ec;
    if (!std::filesystem::exists(file_path_, ec)) {
        std::scoped_lock lock(mu_);
        items_.clear();
        return {};
    }
    auto raw = ReadWholeFile(file_path_, 4ULL * 1024ULL * 1024ULL);
    if (!raw) {
        return std::unexpected(raw.error());
    }
    const std::string text(reinterpret_cast<const char*>(raw->data()), raw->size());

    std::scoped_lock lock(mu_);
    items_.clear();
    const auto now = static_cast<std::int64_t>(NowUnixSeconds());
    std::istringstream iss(text);
    std::string line;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const auto cols = SplitBy(line, '\t');
        if (cols.size() != 10U) {
            continue;
        }
        PersistedSendItem item;
        item.id = std::strtoull(std::string(cols[0]).c_str(), nullptr, 10);
        item.peer_name = UnescapePipeField(cols[1]);
        if (auto fp = DecodeFingerprintHex(cols[2]); fp.has_value()) {
            item.peer_fingerprint = *fp;
        }
        item.last_ip = std::string(cols[3]);
        item.last_port =
            static_cast<std::uint16_t>(std::strtoul(std::string(cols[4]).c_str(), nullptr, 10));
        item.file_count =
            static_cast<std::size_t>(std::strtoull(std::string(cols[5]).c_str(), nullptr, 10));
        item.total_bytes = std::strtoull(std::string(cols[6]).c_str(), nullptr, 10);
        item.bytes_transferred = std::strtoull(std::string(cols[7]).c_str(), nullptr, 10);
        item.created_unix = std::strtoll(std::string(cols[8]).c_str(), nullptr, 10);
        for (const auto raw_p : SplitBy(cols[9], '|')) {
            if (!raw_p.empty()) {
                item.source_paths.push_back(Utf8ToPath(UnescapePipeField(raw_p)));
            }
        }
        if ((now - item.created_unix) > kMaxAgeSeconds || !AllSourcesExist(item.source_paths)) {
            continue;
        }
        items_.push_back(std::move(item));
    }
    PruneLocked(now);
    return {};
}

Result<void> PendingQueueStore::SaveAtomic() const {
    std::string body;
    {
        std::scoped_lock lock(mu_);
        for (const auto& item : items_) {
            std::string paths_joined;
            for (std::size_t i = 0; i < item.source_paths.size(); ++i) {
                if (i > 0U) {
                    paths_joined.push_back('|');
                }
                paths_joined += EscapePipeField(PathToUtf8(item.source_paths[i]));
            }
            body += std::format("{}\t{}\t{}\t{}\t{}\t{}\t{}\t{}\t{}\t{}\n", item.id,
                                EscapePipeField(item.peer_name),
                                FingerprintToHex(item.peer_fingerprint), item.last_ip,
                                item.last_port, item.file_count, item.total_bytes,
                                item.bytes_transferred, item.created_unix, paths_joined);
        }
    }
    return AtomicWriteFile(
        file_path_, std::span<const std::byte>(reinterpret_cast<const std::byte*>(body.data()),
                                               body.size()));
}

void PendingQueueStore::PruneLocked(std::int64_t now_unix) noexcept {
    std::erase_if(items_, [&](const PersistedSendItem& item) {
        return (now_unix - item.created_unix) > kMaxAgeSeconds ||
               !AllSourcesExist(item.source_paths);
    });
    if (items_.size() > kMaxItems) {
        items_.resize(kMaxItems);
    }
}

void PendingQueueStore::Upsert(PersistedSendItem item) {
    {
        std::scoped_lock lock(mu_);
        std::erase_if(items_, [&](const PersistedSendItem& x) { return x.id == item.id; });
        if (item.created_unix == 0) {
            item.created_unix = NowUnixSeconds();
        }
        items_.insert(items_.begin(), std::move(item));
        PruneLocked(NowUnixSeconds());
    }
    (void)SaveAtomic();
}

void PendingQueueStore::Remove(std::uint64_t id) {
    bool changed = false;
    {
        std::scoped_lock lock(mu_);
        changed = std::erase_if(items_, [&](const PersistedSendItem& x) { return x.id == id; }) > 0U;
    }
    if (changed) {
        (void)SaveAtomic();
    }
}

void PendingQueueStore::Clear() {
    {
        std::scoped_lock lock(mu_);
        items_.clear();
    }
    (void)SaveAtomic();
}

std::vector<PersistedSendItem> PendingQueueStore::Items() const {
    std::scoped_lock lock(mu_);
    return items_;
}

} // namespace pigeon

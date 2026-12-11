#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <vector>

#include "core/result.hpp"
#include "transfer/file_source.hpp"

namespace pigeon {

class Crc32 {
public:
    void Update(std::span<const std::uint8_t> data) noexcept {
        static constexpr auto kTable = []() consteval {
            std::array<std::uint32_t, 256> t{};
            for (std::uint32_t i = 0; i < 256U; ++i) {
                std::uint32_t c = i;
                for (int k = 0; k < 8; ++k) {
                    c = (c & 1U) != 0U ? (0xEDB88320U ^ (c >> 1U)) : (c >> 1U);
                }
                t[i] = c;
            }
            return t;
        }();
        std::uint32_t crc = crc_;
        for (const std::uint8_t b : data) {
            crc = (crc >> 8U) ^ kTable[(crc ^ b) & 0xFFU];
        }
        crc_ = crc;
    }

    [[nodiscard]] std::uint32_t Value() const noexcept { return crc_ ^ 0xFFFFFFFFU; }

private:
    std::uint32_t crc_{0xFFFFFFFFU};
};

struct ZipEntryInput {
    std::string archive_path;
    FileSource* source{nullptr};
};

namespace detail {

inline void AppendLe16(std::vector<std::uint8_t>& out, std::uint16_t v) {
    out.push_back(static_cast<std::uint8_t>(v & 0xFFU));
    out.push_back(static_cast<std::uint8_t>((v >> 8U) & 0xFFU));
}

inline void AppendLe32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    out.push_back(static_cast<std::uint8_t>(v & 0xFFU));
    out.push_back(static_cast<std::uint8_t>((v >> 8U) & 0xFFU));
    out.push_back(static_cast<std::uint8_t>((v >> 16U) & 0xFFU));
    out.push_back(static_cast<std::uint8_t>((v >> 24U) & 0xFFU));
}

} // namespace detail

[[nodiscard]] inline Result<void>
StreamStoreZip(std::span<const ZipEntryInput> entries,
               const std::function<Result<void>(std::span<const std::uint8_t>)>& write_chunk,
               const std::atomic<bool>& cancel_flag) {
    struct CentralDirEntry {
        std::string name;
        std::uint32_t crc32{0};
        std::uint32_t size{0};
        std::uint32_t local_header_offset{0};
    };

    std::vector<CentralDirEntry> cd_entries;
    cd_entries.reserve(entries.size());

    std::uint64_t stream_offset = 0;
    std::vector<std::byte> read_buf(64U * 1024U);

    for (const auto& entry : entries) {
        if (cancel_flag.load(std::memory_order_acquire)) {
            return MakeError(ErrorCode::Cancelled, "ZIP stream cancelled");
        }
        if (entry.source == nullptr) {
            continue;
        }
        const std::uint64_t fsize = entry.source->Size();
        const std::uint32_t fsize32 = static_cast<std::uint32_t>(fsize);
        const std::uint16_t name_len = static_cast<std::uint16_t>(entry.archive_path.size());
        const std::uint32_t local_off32 = static_cast<std::uint32_t>(stream_offset);

        std::vector<std::uint8_t> lfh;
        lfh.reserve(30U + name_len);
        detail::AppendLe32(lfh, 0x04034B50U);
        detail::AppendLe16(lfh, 20U);
        detail::AppendLe16(lfh, 0x0808U); // UTF-8 filename + bit 3 data descriptor
        detail::AppendLe16(lfh, 0U);      // Store (no compression)
        detail::AppendLe16(lfh, 0U);
        detail::AppendLe16(lfh, 0x5421U);
        detail::AppendLe32(lfh, 0U); // CRC-32 in data descriptor
        detail::AppendLe32(lfh, 0U);
        detail::AppendLe32(lfh, 0U);
        detail::AppendLe16(lfh, name_len);
        detail::AppendLe16(lfh, 0U);
        lfh.insert(lfh.end(), entry.archive_path.begin(), entry.archive_path.end());

        if (auto w = write_chunk(lfh); !w) {
            return std::unexpected(w.error());
        }
        stream_offset += lfh.size();

        Crc32 crc;
        std::uint64_t off = 0;
        while (off < fsize) {
            if (cancel_flag.load(std::memory_order_acquire)) {
                return MakeError(ErrorCode::Cancelled, "ZIP stream cancelled");
            }
            const std::uint64_t rem = fsize - off;
            const std::size_t take =
                rem < read_buf.size() ? static_cast<std::size_t>(rem) : read_buf.size();
            auto got = entry.source->Read(off, std::span<std::byte>(read_buf.data(), take));
            if (!got) {
                return std::unexpected(got.error());
            }
            if (*got == 0U) {
                return MakeError(ErrorCode::IoError, "Unexpected EOF streaming ZIP entry");
            }
            const auto bytes_u8 = std::span<const std::uint8_t>(
                reinterpret_cast<const std::uint8_t*>(read_buf.data()), *got);
            crc.Update(bytes_u8);
            if (auto w = write_chunk(bytes_u8); !w) {
                return std::unexpected(w.error());
            }
            off += *got;
            stream_offset += *got;
        }

        const std::uint32_t crc_val = crc.Value();
        std::vector<std::uint8_t> dd;
        dd.reserve(16U);
        detail::AppendLe32(dd, 0x08074B50U);
        detail::AppendLe32(dd, crc_val);
        detail::AppendLe32(dd, fsize32);
        detail::AppendLe32(dd, fsize32);
        if (auto w = write_chunk(dd); !w) {
            return std::unexpected(w.error());
        }
        stream_offset += dd.size();

        cd_entries.push_back(CentralDirEntry{
            .name = entry.archive_path,
            .crc32 = crc_val,
            .size = fsize32,
            .local_header_offset = local_off32,
        });
    }

    const std::uint32_t cd_offset32 = static_cast<std::uint32_t>(stream_offset);
    std::vector<std::uint8_t> cd_all;
    for (const auto& e : cd_entries) {
        const std::uint16_t name_len = static_cast<std::uint16_t>(e.name.size());
        detail::AppendLe32(cd_all, 0x02014B50U);
        detail::AppendLe16(cd_all, 20U);
        detail::AppendLe16(cd_all, 20U);
        detail::AppendLe16(cd_all, 0x0808U);
        detail::AppendLe16(cd_all, 0U);
        detail::AppendLe16(cd_all, 0U);
        detail::AppendLe16(cd_all, 0x5421U);
        detail::AppendLe32(cd_all, e.crc32);
        detail::AppendLe32(cd_all, e.size);
        detail::AppendLe32(cd_all, e.size);
        detail::AppendLe16(cd_all, name_len);
        detail::AppendLe16(cd_all, 0U);
        detail::AppendLe16(cd_all, 0U);
        detail::AppendLe16(cd_all, 0U);
        detail::AppendLe16(cd_all, 0U);
        detail::AppendLe32(cd_all, 0U);
        detail::AppendLe32(cd_all, e.local_header_offset);
        cd_all.insert(cd_all.end(), e.name.begin(), e.name.end());
    }

    const std::uint32_t cd_size32 = static_cast<std::uint32_t>(cd_all.size());
    const std::uint16_t count16 = static_cast<std::uint16_t>(cd_entries.size());
    detail::AppendLe32(cd_all, 0x06054B50U);
    detail::AppendLe16(cd_all, 0U);
    detail::AppendLe16(cd_all, 0U);
    detail::AppendLe16(cd_all, count16);
    detail::AppendLe16(cd_all, count16);
    detail::AppendLe32(cd_all, cd_size32);
    detail::AppendLe32(cd_all, cd_offset32);
    detail::AppendLe16(cd_all, 0U);

    return write_chunk(cd_all);
}

} // namespace pigeon

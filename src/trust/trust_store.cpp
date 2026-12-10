#include "trust/trust_store.hpp"

#include "crypto/sha256.hpp"
#include "platform/file.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <format>

namespace pigeon {

namespace {

constexpr std::array<std::uint8_t, 4> kTrustMagic{'P', 'G', 'T', '1'};

void AppendU16(std::vector<std::uint8_t>& out, std::uint16_t v) {
    out.push_back(static_cast<std::uint8_t>((v >> 8U) & 0xFFU));
    out.push_back(static_cast<std::uint8_t>(v & 0xFFU));
}

void AppendU32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    out.push_back(static_cast<std::uint8_t>((v >> 24U) & 0xFFU));
    out.push_back(static_cast<std::uint8_t>((v >> 16U) & 0xFFU));
    out.push_back(static_cast<std::uint8_t>((v >> 8U) & 0xFFU));
    out.push_back(static_cast<std::uint8_t>(v & 0xFFU));
}

void AppendU64(std::vector<std::uint8_t>& out, std::uint64_t v) {
    for (int i = 7; i >= 0; --i) {
        out.push_back(static_cast<std::uint8_t>((v >> (static_cast<unsigned>(i) * 8U)) & 0xFFU));
    }
}

} // namespace

Result<void> TrustStore::Load() {
    std::error_code ec;
    if (!std::filesystem::exists(file_path_, ec)) {
        devices_.clear();
        return {};
    }

    auto f = NativeFile::OpenReadOnly(file_path_);
    if (!f) {
        return std::unexpected(f.error());
    }
    auto sz = f->Size();
    if (!sz) {
        return std::unexpected(sz.error());
    }
    if (*sz < 4U + 4U + 32U || *sz > 4U * 1024U * 1024U) {
        return MakeError(ErrorCode::ParseError, "TrustStore file size invalid");
    }

    std::vector<std::uint8_t> data(static_cast<std::size_t>(*sz));
    std::size_t read = 0;
    while (read < data.size()) {
        auto n = f->ReadAt(read, std::span<std::byte>(reinterpret_cast<std::byte*>(data.data() + read),
                                                      data.size() - read));
        if (!n || *n == 0U) {
            return MakeError(ErrorCode::IoError, "Short read on TrustStore");
        }
        read += *n;
    }

    const auto payload = std::span<const std::uint8_t>(data.data(), data.size() - 32U);
    const auto stored_hash = std::span<const std::uint8_t>(data.data() + data.size() - 32U, 32U);
    const auto computed_hash = ComputeSha256(payload);
    if (!ConstantTimeEqual(computed_hash, stored_hash)) {
        return MakeError(ErrorCode::HashMismatch, "TrustStore checksum mismatch (torn/corrupt file)");
    }

    if (std::memcmp(payload.data(), kTrustMagic.data(), 4U) != 0) {
        return MakeError(ErrorCode::ParseError, "TrustStore magic mismatch");
    }

    const std::uint32_t count = (static_cast<std::uint32_t>(payload[4]) << 24U) |
                                (static_cast<std::uint32_t>(payload[5]) << 16U) |
                                (static_cast<std::uint32_t>(payload[6]) << 8U) |
                                static_cast<std::uint32_t>(payload[7]);

    std::size_t pos = 8U;
    std::vector<TrustedDevice> loaded;
    loaded.reserve(count);

    for (std::uint32_t i = 0; i < count; ++i) {
        if (pos + 32U + 8U + 2U > payload.size()) {
            return MakeError(ErrorCode::ParseError, "Truncated TrustStore entry");
        }
        TrustedDevice dev{};
        std::memcpy(dev.fingerprint.data(), payload.data() + pos, 32U);
        pos += 32U;

        std::uint64_t ts = 0;
        for (int b = 0; b < 8; ++b) {
            ts = (ts << 8U) | payload[pos++];
        }
        dev.paired_unix_sec = static_cast<std::int64_t>(ts);

        const std::uint16_t name_len = static_cast<std::uint16_t>(
            (static_cast<std::uint16_t>(payload[pos]) << 8U) | payload[pos + 1U]);
        pos += 2U;
        if (pos + name_len > payload.size()) {
            return MakeError(ErrorCode::ParseError, "Truncated TrustStore device name");
        }
        dev.display_name.assign(reinterpret_cast<const char*>(payload.data() + pos), name_len);
        pos += name_len;
        loaded.push_back(std::move(dev));
    }

    if (pos != payload.size()) {
        return MakeError(ErrorCode::ParseError, "Trailing bytes in TrustStore");
    }

    devices_ = std::move(loaded);
    return {};
}

Result<void> TrustStore::SaveAtomic() const {
    std::vector<std::uint8_t> buf;
    buf.insert(buf.end(), kTrustMagic.begin(), kTrustMagic.end());
    AppendU32(buf, static_cast<std::uint32_t>(devices_.size()));

    for (const auto& dev : devices_) {
        buf.insert(buf.end(), dev.fingerprint.begin(), dev.fingerprint.end());
        AppendU64(buf, static_cast<std::uint64_t>(dev.paired_unix_sec));
        const std::size_t nlen = std::min<std::size_t>(dev.display_name.size(), 256U);
        AppendU16(buf, static_cast<std::uint16_t>(nlen));
        buf.insert(buf.end(), reinterpret_cast<const std::uint8_t*>(dev.display_name.data()),
                   reinterpret_cast<const std::uint8_t*>(dev.display_name.data()) + nlen);
    }

    const auto hash = ComputeSha256(buf);
    buf.insert(buf.end(), hash.begin(), hash.end());

    auto tmp = file_path_;
    tmp += ".tmp";
    {
        auto f = NativeFile::CreateTruncated(tmp, true);
        if (!f) {
            return std::unexpected(f.error());
        }
        std::size_t written = 0;
        while (written < buf.size()) {
            auto n = f->WriteAt(written,
                                std::span<const std::byte>(
                                    reinterpret_cast<const std::byte*>(buf.data() + written),
                                    buf.size() - written));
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
                         std::format("Atomic rename of TrustStore failed: {}", ec.message()));
    }
    return {};
}

bool TrustStore::IsTrusted(const Fingerprint& fp) const noexcept {
    return std::ranges::any_of(devices_, [&](const TrustedDevice& d) { return d.fingerprint == fp; });
}

std::optional<TrustedDevice> TrustStore::Find(const Fingerprint& fp) const {
    for (const auto& d : devices_) {
        if (d.fingerprint == fp) {
            return d;
        }
    }
    return std::nullopt;
}

Result<void> TrustStore::AddOrUpdate(const Fingerprint& fp, std::string display_name,
                                     std::int64_t paired_unix_sec) {
    bool updated = false;
    for (auto& d : devices_) {
        if (d.fingerprint == fp) {
            d.display_name = std::move(display_name);
            d.paired_unix_sec = paired_unix_sec;
            updated = true;
            break;
        }
    }
    if (!updated) {
        devices_.push_back(TrustedDevice{
            .fingerprint = fp,
            .display_name = std::move(display_name),
            .paired_unix_sec = paired_unix_sec,
        });
    }
    return SaveAtomic();
}

Result<bool> TrustStore::Remove(const Fingerprint& fp) {
    const auto removed = std::erase_if(devices_, [&](const TrustedDevice& d) {
        return d.fingerprint == fp;
    });
    if (removed == 0U) {
        return false;
    }
    if (auto res = SaveAtomic(); !res) {
        return std::unexpected(res.error());
    }
    return true;
}

} // namespace pigeon

#include "trust/trust_store.hpp"

#include "core/encoding.hpp"
#include "crypto/sha256.hpp"
#include "platform/file_io.hpp"

#include <algorithm>
#include <array>
#include <cstring>

namespace pigeon {

namespace {

constexpr std::array<std::uint8_t, 4> kTrustMagic{'P', 'G', 'T', '1'};

} // namespace

Result<void> TrustStore::Load() {
    std::error_code ec;
    if (!std::filesystem::exists(file_path_, ec)) {
        devices_.clear();
        return {};
    }

    auto raw = ReadWholeFile(file_path_, 4U * 1024U * 1024U);
    if (!raw) {
        return std::unexpected(raw.error());
    }
    if (raw->size() < 4U + 4U + 32U) {
        return MakeError(ErrorCode::ParseError, "TrustStore file size invalid");
    }

    const auto* raw_ptr = reinterpret_cast<const std::uint8_t*>(raw->data());
    const auto payload = std::span<const std::uint8_t>(raw_ptr, raw->size() - 32U);
    const auto stored_hash = std::span<const std::uint8_t>(raw_ptr + raw->size() - 32U, 32U);
    const auto computed_hash = ComputeSha256(payload);
    if (!ConstantTimeEqual(computed_hash, stored_hash)) {
        return MakeError(ErrorCode::HashMismatch, "TrustStore checksum mismatch (torn/corrupt file)");
    }

    if (std::memcmp(payload.data(), kTrustMagic.data(), 4U) != 0) {
        return MakeError(ErrorCode::ParseError, "TrustStore magic mismatch");
    }

    const std::uint32_t count = ReadU32Be(payload.data() + 4U);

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

        dev.paired_unix_sec = static_cast<std::int64_t>(ReadU64Be(payload.data() + pos));
        pos += 8U;

        const std::uint16_t name_len = ReadU16Be(payload.data() + pos);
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
    WriteU32Be(buf, static_cast<std::uint32_t>(devices_.size()));

    for (const auto& dev : devices_) {
        buf.insert(buf.end(), dev.fingerprint.begin(), dev.fingerprint.end());
        WriteU64Be(buf, static_cast<std::uint64_t>(dev.paired_unix_sec));
        const std::size_t nlen = std::min<std::size_t>(dev.display_name.size(), 256U);
        WriteU16Be(buf, static_cast<std::uint16_t>(nlen));
        buf.insert(buf.end(), reinterpret_cast<const std::uint8_t*>(dev.display_name.data()),
                   reinterpret_cast<const std::uint8_t*>(dev.display_name.data()) + nlen);
    }

    const auto hash = ComputeSha256(buf);
    buf.insert(buf.end(), hash.begin(), hash.end());

    return AtomicWriteFile(file_path_, std::as_bytes(std::span<const std::uint8_t>(buf)));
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

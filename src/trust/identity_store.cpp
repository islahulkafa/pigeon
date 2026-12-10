#include "trust/identity_store.hpp"

#include "crypto/sha256.hpp"
#include "platform/file.hpp"

#include <cstring>
#include <format>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <dpapi.h>
#else
#include <sys/stat.h>
#endif

namespace pigeon {

namespace {

Result<std::vector<std::uint8_t>> ReadAllBytes(const std::filesystem::path& path) {
    auto f = NativeFile::OpenReadOnly(path);
    if (!f) {
        return std::unexpected(f.error());
    }
    auto sz = f->Size();
    if (!sz) {
        return std::unexpected(sz.error());
    }
    if (*sz > 65536U) {
        return MakeError(ErrorCode::ParseError, "Identity file unexpectedly large");
    }
    std::vector<std::uint8_t> buf(static_cast<std::size_t>(*sz));
    std::size_t read = 0;
    while (read < buf.size()) {
        auto n = f->ReadAt(read, std::span<std::byte>(reinterpret_cast<std::byte*>(buf.data() + read),
                                                      buf.size() - read));
        if (!n || *n == 0U) {
            return MakeError(ErrorCode::IoError, "Short read on identity file");
        }
        read += *n;
    }
    return buf;
}

Result<void> WriteAtomicBytes(const std::filesystem::path& path,
                              std::span<const std::uint8_t> bytes) {
    auto tmp = path;
    tmp += ".tmp";
    {
        auto f = NativeFile::CreateTruncated(tmp, true);
        if (!f) {
            return std::unexpected(f.error());
        }
        std::size_t written = 0;
        while (written < bytes.size()) {
            auto n = f->WriteAt(written,
                                std::span<const std::byte>(
                                    reinterpret_cast<const std::byte*>(bytes.data() + written),
                                    bytes.size() - written));
            if (!n) {
                return std::unexpected(n.error());
            }
            written += *n;
        }
        if (auto fl = f->Flush(); !fl) {
            return std::unexpected(fl.error());
        }
    }
#ifndef _WIN32
    (void)::chmod(tmp.c_str(), 0600);
#endif
    std::error_code ec;
    std::filesystem::rename(tmp, path, ec);
    if (ec) {
        std::filesystem::remove(tmp, ec);
        return MakeError(ErrorCode::IoError,
                         std::format("Atomic rename of identity failed: {}", ec.message()));
    }
    return {};
}

} // namespace

Result<DeviceIdentity> IdentityStore::FromRawPrivateKey(std::span<const std::uint8_t> raw_32_bytes) {
    if (raw_32_bytes.size() != 32U) {
        return MakeError(ErrorCode::InvalidArgument, "Private key must be 32 bytes");
    }
    DeviceIdentity id{};
    std::memcpy(id.keypair.private_key.data(), raw_32_bytes.data(), 32U);
    id.keypair.private_key[0] &= 248U;
    id.keypair.private_key[31] &= 127U;
    id.keypair.private_key[31] |= 64U;
    id.keypair.public_key = X25519PublicKey(id.keypair.private_key);
    id.fingerprint = ComputeSha256(id.keypair.public_key);
    return id;
}

Result<DeviceIdentity> IdentityStore::CreateEphemeral() {
    auto kp = GenerateX25519Keypair();
    if (!kp) {
        return std::unexpected(kp.error());
    }
    return DeviceIdentity{.keypair = *kp, .fingerprint = ComputeSha256(kp->public_key)};
}

Result<DeviceIdentity> IdentityStore::LoadOrCreate(const std::filesystem::path& data_dir) {
    const auto path = data_dir / "identity.dat";
    std::error_code ec;
    if (std::filesystem::exists(path, ec)) {
        auto blob = ReadAllBytes(path);
        if (!blob) {
            return std::unexpected(blob.error());
        }
#ifdef _WIN32
        DATA_BLOB in_blob{};
        in_blob.pbData = blob->data();
        in_blob.cbData = static_cast<DWORD>(blob->size());
        DATA_BLOB out_blob{};
        if (CryptUnprotectData(&in_blob, nullptr, nullptr, nullptr, nullptr,
                               CRYPTPROTECT_UI_FORBIDDEN, &out_blob) == FALSE) {
            return MakeError(ErrorCode::CryptoError,
                             std::format("CryptUnprotectData failed (Win32 {})", GetLastError()));
        }
        auto res = FromRawPrivateKey(std::span<const std::uint8_t>(out_blob.pbData, out_blob.cbData));
        SecureZero(std::span<std::uint8_t>(out_blob.pbData, out_blob.cbData));
        LocalFree(out_blob.pbData);
        return res;
#else
        return FromRawPrivateKey(*blob);
#endif
    }

    auto created = CreateEphemeral();
    if (!created) {
        return std::unexpected(created.error());
    }

#ifdef _WIN32
    DATA_BLOB in_blob{};
    in_blob.pbData = created->keypair.private_key.data();
    in_blob.cbData = static_cast<DWORD>(created->keypair.private_key.size());
    DATA_BLOB out_blob{};
    if (CryptProtectData(&in_blob, L"Pigeon Identity Key", nullptr, nullptr, nullptr,
                         CRYPTPROTECT_UI_FORBIDDEN, &out_blob) == FALSE) {
        return MakeError(ErrorCode::CryptoError,
                         std::format("CryptProtectData failed (Win32 {})", GetLastError()));
    }
    const auto write_res = WriteAtomicBytes(
        path, std::span<const std::uint8_t>(out_blob.pbData, out_blob.cbData));
    LocalFree(out_blob.pbData);
    if (!write_res) {
        return std::unexpected(write_res.error());
    }
#else
    if (auto write_res = WriteAtomicBytes(path, created->keypair.private_key); !write_res) {
        return std::unexpected(write_res.error());
    }
#endif
    return created;
}

} // namespace pigeon

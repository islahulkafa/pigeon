#include "trust/identity_store.hpp"

#include "crypto/sha256.hpp"
#include "platform/file_io.hpp"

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
    std::error_code ec;
    std::filesystem::create_directories(data_dir, ec);
#ifndef _WIN32
    (void)::chmod(data_dir.c_str(), 0700);
#endif
    const auto path = data_dir / "identity.dat";
    if (std::filesystem::exists(path, ec)) {
#ifndef _WIN32
        (void)::chmod(path.c_str(), 0600);
#endif
        auto blob = ReadWholeFile(path, 65536U);
        if (!blob) {
            return std::unexpected(blob.error());
        }
#ifdef _WIN32
        DATA_BLOB in_blob{};
        in_blob.pbData = reinterpret_cast<BYTE*>(blob->data());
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
        return FromRawPrivateKey(std::span<const std::uint8_t>(
            reinterpret_cast<const std::uint8_t*>(blob->data()), blob->size()));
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
    const auto write_res = AtomicWriteFile(
        path, std::span<const std::byte>(reinterpret_cast<const std::byte*>(out_blob.pbData),
                                         out_blob.cbData),
        true);
    LocalFree(out_blob.pbData);
    if (!write_res) {
        return std::unexpected(write_res.error());
    }
#else
    if (auto write_res = AtomicWriteFile(
            path, std::as_bytes(std::span<const std::uint8_t>(created->keypair.private_key)), true);
        !write_res) {
        return std::unexpected(write_res.error());
    }
#endif
    return created;
}

} // namespace pigeon

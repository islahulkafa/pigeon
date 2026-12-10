#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <vector>

#include "core/device_info.hpp"
#include "core/result.hpp"
#include "crypto/x25519.hpp"

namespace pigeon {

struct DeviceIdentity {
    X25519Keypair keypair{};
    Fingerprint fingerprint{};
};

class IdentityStore {
public:
    [[nodiscard]] static Result<DeviceIdentity>
    LoadOrCreate(const std::filesystem::path& data_dir);

    // For Android Keystore-wrapped or externally persisted private key blobs
    [[nodiscard]] static Result<DeviceIdentity>
    FromRawPrivateKey(std::span<const std::uint8_t> raw_32_bytes);
    [[nodiscard]] static Result<DeviceIdentity> CreateEphemeral();
};

} // namespace pigeon

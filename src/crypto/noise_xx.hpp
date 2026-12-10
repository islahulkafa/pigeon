#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "core/result.hpp"
#include "crypto/chacha20_poly1305.hpp"
#include "crypto/sha256.hpp"
#include "crypto/x25519.hpp"

namespace pigeon {

enum class NoiseRole : std::uint8_t { Initiator = 0, Responder = 1 };

struct NoiseCipherState {
    AeadKey key{};
    std::uint64_t nonce{0};
    bool has_key{false};

    static constexpr std::uint64_t kMaxNonce = (1ULL << 32U) - 1ULL;

    void InitializeKey(const AeadKey& k) noexcept;
    [[nodiscard]] Result<void>
    EncryptWithAdInto(std::span<const std::uint8_t> ad, std::span<const std::uint8_t> plaintext,
                      std::vector<std::uint8_t>& out, std::size_t out_offset = 0);
    [[nodiscard]] Result<std::size_t>
    EncryptWithAdAppend(std::span<const std::uint8_t> ad, std::span<const std::uint8_t> plaintext,
                        std::vector<std::uint8_t>& out, std::size_t header_bytes = 0);
    [[nodiscard]] Result<void>
    DecryptWithAdInto(std::span<const std::uint8_t> ad, std::span<const std::uint8_t> ciphertext,
                      std::vector<std::uint8_t>& out);
    [[nodiscard]] Result<std::vector<std::uint8_t>>
    EncryptWithAd(std::span<const std::uint8_t> ad, std::span<const std::uint8_t> plaintext);
    [[nodiscard]] Result<std::vector<std::uint8_t>>
    DecryptWithAd(std::span<const std::uint8_t> ad, std::span<const std::uint8_t> ciphertext);
};

struct NoiseSessionState {
    NoiseCipherState send_cipher;
    NoiseCipherState recv_cipher;
    Sha256Digest handshake_hash{};
    X25519Key remote_static_key{};
};

class NoiseHandshake {
public:
    NoiseHandshake(NoiseRole role, const X25519Keypair& local_static,
                   std::span<const std::uint8_t> prologue = {},
                   std::optional<X25519Keypair> fixed_ephemeral = std::nullopt);
    ~NoiseHandshake() noexcept;

    NoiseHandshake(const NoiseHandshake&) = delete;
    NoiseHandshake& operator=(const NoiseHandshake&) = delete;
    NoiseHandshake(NoiseHandshake&&) noexcept = default;
    NoiseHandshake& operator=(NoiseHandshake&&) noexcept = default;

    [[nodiscard]] bool IsComplete() const noexcept { return step_ == 3U; }
    [[nodiscard]] bool IsMyTurnToWrite() const noexcept;

    [[nodiscard]] Result<std::vector<std::uint8_t>>
    WriteMessage(std::span<const std::uint8_t> payload = {});
    [[nodiscard]] Result<std::vector<std::uint8_t>>
    ReadMessage(std::span<const std::uint8_t> message);

    [[nodiscard]] Result<NoiseSessionState> Finish();

private:
    void MixHash(std::span<const std::uint8_t> data) noexcept;
    void MixKey(std::span<const std::uint8_t> ikm) noexcept;
    [[nodiscard]] Result<std::vector<std::uint8_t>>
    EncryptAndHash(std::span<const std::uint8_t> plaintext);
    [[nodiscard]] Result<std::vector<std::uint8_t>>
    DecryptAndHash(std::span<const std::uint8_t> ciphertext);
    [[nodiscard]] Result<X25519Keypair> EnsureEphemeral();
    [[nodiscard]] Result<std::vector<std::uint8_t>>
    WriteMsg0(std::span<const std::uint8_t> payload);
    [[nodiscard]] Result<std::vector<std::uint8_t>>
    WriteMsg1(std::span<const std::uint8_t> payload);
    [[nodiscard]] Result<std::vector<std::uint8_t>>
    WriteMsg2(std::span<const std::uint8_t> payload);
    [[nodiscard]] Result<std::vector<std::uint8_t>>
    ReadMsg0(std::span<const std::uint8_t> message);
    [[nodiscard]] Result<std::vector<std::uint8_t>>
    ReadMsg1(std::span<const std::uint8_t> message);
    [[nodiscard]] Result<std::vector<std::uint8_t>>
    ReadMsg2(std::span<const std::uint8_t> message);

    NoiseRole role_;
    X25519Keypair local_static_;
    std::optional<X25519Keypair> local_ephemeral_;
    std::optional<X25519Key> remote_ephemeral_;
    std::optional<X25519Key> remote_static_;
    std::array<std::uint8_t, 32> ck_{};
    Sha256Digest h_{};
    NoiseCipherState cipher_;
    std::uint8_t step_{0};
};

} // namespace pigeon

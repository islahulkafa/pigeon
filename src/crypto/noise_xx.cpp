#include "crypto/noise_xx.hpp"

#include "crypto/hmac_hkdf.hpp"

#include <cstring>
#include <string_view>

namespace pigeon {

namespace {

constexpr std::string_view kNoiseProtocolName = "Noise_XX_25519_ChaChaPoly_SHA256";
static_assert(kNoiseProtocolName.size() == 32U);

} // namespace

void NoiseCipherState::InitializeKey(const AeadKey& k) noexcept {
    key = k;
    nonce = 0;
    has_key = true;
}

Result<void> NoiseCipherState::EncryptWithAdInto(std::span<const std::uint8_t> ad,
                                                 std::span<const std::uint8_t> plaintext,
                                                 std::vector<std::uint8_t>& out,
                                                 std::size_t out_offset) {
    if (!has_key) {
        out.resize(out_offset + plaintext.size());
        if (!plaintext.empty()) {
            std::memcpy(out.data() + out_offset, plaintext.data(), plaintext.size());
        }
        return {};
    }
    if (nonce >= kMaxNonce) {
        return MakeError(ErrorCode::CryptoError, "Noise cipher nonce exhausted");
    }
    const std::size_t ct_len = plaintext.size() + kAeadTagSize;
    out.resize(out_offset + ct_len);
    AeadEncryptInto(key, NoiseNonce(nonce), ad, plaintext,
                    std::span<std::uint8_t>(out.data() + out_offset, ct_len));
    ++nonce;
    return {};
}

Result<std::size_t> NoiseCipherState::EncryptWithAdAppend(std::span<const std::uint8_t> ad,
                                                          std::span<const std::uint8_t> plaintext,
                                                          std::vector<std::uint8_t>& out,
                                                          std::size_t header_bytes) {
    const std::size_t start = out.size();
    if (auto res = EncryptWithAdInto(ad, plaintext, out, start + header_bytes); !res) {
        out.resize(start);
        return std::unexpected(res.error());
    }
    return out.size() - (start + header_bytes);
}

Result<void> NoiseCipherState::DecryptWithAdInto(std::span<const std::uint8_t> ad,
                                                 std::span<const std::uint8_t> ciphertext,
                                                 std::vector<std::uint8_t>& out) {
    if (!has_key) {
        out.assign(ciphertext.begin(), ciphertext.end());
        return {};
    }
    if (nonce >= kMaxNonce) {
        return MakeError(ErrorCode::CryptoError, "Noise cipher nonce exhausted");
    }
    if (ciphertext.size() < kAeadTagSize) {
        return MakeError(ErrorCode::HashMismatch, "Ciphertext shorter than Poly1305 tag");
    }
    out.resize(ciphertext.size() - kAeadTagSize);
    auto res = AeadDecryptInto(key, NoiseNonce(nonce), ad, ciphertext, out);
    if (!res) {
        return std::unexpected(res.error());
    }
    ++nonce;
    return {};
}

Result<std::vector<std::uint8_t>>
NoiseCipherState::EncryptWithAd(std::span<const std::uint8_t> ad,
                                std::span<const std::uint8_t> plaintext) {
    std::vector<std::uint8_t> out;
    if (auto res = EncryptWithAdInto(ad, plaintext, out, 0U); !res) {
        return std::unexpected(res.error());
    }
    return out;
}

Result<std::vector<std::uint8_t>>
NoiseCipherState::DecryptWithAd(std::span<const std::uint8_t> ad,
                                std::span<const std::uint8_t> ciphertext) {
    std::vector<std::uint8_t> out;
    if (auto res = DecryptWithAdInto(ad, ciphertext, out); !res) {
        return std::unexpected(res.error());
    }
    return out;
}

NoiseHandshake::NoiseHandshake(NoiseRole role, const X25519Keypair& local_static,
                               std::span<const std::uint8_t> prologue,
                               std::optional<X25519Keypair> fixed_ephemeral)
    : role_(role), local_static_(local_static), local_ephemeral_(fixed_ephemeral) {
    std::memcpy(h_.data(), kNoiseProtocolName.data(), 32U);
    ck_ = h_;
    MixHash(prologue);
}

NoiseHandshake::~NoiseHandshake() noexcept {
    SecureZero(local_static_.private_key);
    if (local_ephemeral_.has_value()) {
        SecureZero(local_ephemeral_->private_key);
    }
    SecureZero(ck_);
    SecureZero(cipher_.key);
}

bool NoiseHandshake::IsMyTurnToWrite() const noexcept {
    if (step_ >= 3U) {
        return false;
    }
    if (role_ == NoiseRole::Initiator) {
        return step_ == 0U || step_ == 2U;
    }
    return step_ == 1U;
}

void NoiseHandshake::MixHash(std::span<const std::uint8_t> data) noexcept {
    Sha256 sha;
    sha.Update(h_);
    sha.Update(data);
    h_ = sha.Finalize();
}

void NoiseHandshake::MixKey(std::span<const std::uint8_t> ikm) noexcept {
    const auto out = NoiseHkdf2(ck_, ikm);
    ck_ = out.first;
    cipher_.InitializeKey(out.second);
}

Result<std::vector<std::uint8_t>>
NoiseHandshake::EncryptAndHash(std::span<const std::uint8_t> plaintext) {
    auto ct = cipher_.EncryptWithAd(h_, plaintext);
    if (!ct) {
        return std::unexpected(ct.error());
    }
    MixHash(*ct);
    return ct;
}

Result<std::vector<std::uint8_t>>
NoiseHandshake::DecryptAndHash(std::span<const std::uint8_t> ciphertext) {
    auto pt = cipher_.DecryptWithAd(h_, ciphertext);
    if (!pt) {
        return std::unexpected(pt.error());
    }
    MixHash(ciphertext);
    return pt;
}

Result<X25519Keypair> NoiseHandshake::EnsureEphemeral() {
    if (!local_ephemeral_.has_value()) {
        auto e = GenerateX25519Keypair();
        if (!e) {
            return std::unexpected(e.error());
        }
        local_ephemeral_ = *e;
    }
    return *local_ephemeral_;
}

Result<std::vector<std::uint8_t>> NoiseHandshake::WriteMsg0(std::span<const std::uint8_t> payload) {
    auto ephem = EnsureEphemeral();
    if (!ephem) {
        return std::unexpected(ephem.error());
    }
    std::vector<std::uint8_t> msg(ephem->public_key.begin(), ephem->public_key.end());
    MixHash(ephem->public_key);

    auto enc_payload = EncryptAndHash(payload);
    if (!enc_payload) {
        return std::unexpected(enc_payload.error());
    }
    msg.insert(msg.end(), enc_payload->begin(), enc_payload->end());
    step_ = 1U;
    return msg;
}

Result<std::vector<std::uint8_t>> NoiseHandshake::WriteMsg1(std::span<const std::uint8_t> payload) {
    if (!remote_ephemeral_.has_value()) {
        return MakeError(ErrorCode::ProtocolError, "Missing remote ephemeral key");
    }
    const X25519Key re = *remote_ephemeral_;
    auto ephem = EnsureEphemeral();
    if (!ephem) {
        return std::unexpected(ephem.error());
    }
    std::vector<std::uint8_t> msg(ephem->public_key.begin(), ephem->public_key.end());
    MixHash(ephem->public_key);

    auto ee = X25519(ephem->private_key, re);
    if (IsAllZeroKey(ee)) {
        return MakeError(ErrorCode::CryptoError, "Invalid X25519 ee shared secret");
    }
    MixKey(ee);
    SecureZero(ee);

    auto enc_s = EncryptAndHash(local_static_.public_key);
    if (!enc_s) {
        return std::unexpected(enc_s.error());
    }
    msg.insert(msg.end(), enc_s->begin(), enc_s->end());

    auto es = X25519(local_static_.private_key, re);
    if (IsAllZeroKey(es)) {
        return MakeError(ErrorCode::CryptoError, "Invalid X25519 es shared secret");
    }
    MixKey(es);
    SecureZero(es);

    auto enc_payload = EncryptAndHash(payload);
    if (!enc_payload) {
        return std::unexpected(enc_payload.error());
    }
    msg.insert(msg.end(), enc_payload->begin(), enc_payload->end());
    step_ = 2U;
    return msg;
}

Result<std::vector<std::uint8_t>> NoiseHandshake::WriteMsg2(std::span<const std::uint8_t> payload) {
    if (!remote_ephemeral_.has_value()) {
        return MakeError(ErrorCode::ProtocolError, "Missing remote ephemeral key");
    }
    const X25519Key re = *remote_ephemeral_;
    auto enc_s = EncryptAndHash(local_static_.public_key);
    if (!enc_s) {
        return std::unexpected(enc_s.error());
    }
    std::vector<std::uint8_t> msg(enc_s->begin(), enc_s->end());

    auto se = X25519(local_static_.private_key, re);
    if (IsAllZeroKey(se)) {
        return MakeError(ErrorCode::CryptoError, "Invalid X25519 se shared secret");
    }
    MixKey(se);
    SecureZero(se);

    auto enc_payload = EncryptAndHash(payload);
    if (!enc_payload) {
        return std::unexpected(enc_payload.error());
    }
    msg.insert(msg.end(), enc_payload->begin(), enc_payload->end());
    step_ = 3U;
    return msg;
}

Result<std::vector<std::uint8_t>>
NoiseHandshake::WriteMessage(std::span<const std::uint8_t> payload) {
    if (!IsMyTurnToWrite()) {
        return MakeError(ErrorCode::ProtocolError, "Noise WriteMessage called out of turn");
    }
    if (step_ == 0U) {
        return WriteMsg0(payload);
    }
    if (step_ == 1U) {
        return WriteMsg1(payload);
    }
    return WriteMsg2(payload);
}

Result<std::vector<std::uint8_t>> NoiseHandshake::ReadMsg0(std::span<const std::uint8_t> message) {
    if (message.size() < 32U) {
        return MakeError(ErrorCode::ProtocolError, "Noise msg0 truncated");
    }
    X25519Key re{};
    std::memcpy(re.data(), message.data(), 32U);
    remote_ephemeral_ = re;
    MixHash(re);

    auto pt = DecryptAndHash(message.subspan(32U));
    if (!pt) {
        return std::unexpected(pt.error());
    }
    step_ = 1U;
    return pt;
}

Result<std::vector<std::uint8_t>> NoiseHandshake::ReadMsg1(std::span<const std::uint8_t> message) {
    if (!local_ephemeral_.has_value()) {
        return MakeError(ErrorCode::ProtocolError, "Missing local ephemeral key");
    }
    const X25519Keypair ephem = *local_ephemeral_;
    constexpr std::size_t kMinLen = 32U + 32U + kAeadTagSize + kAeadTagSize;
    if (message.size() < kMinLen) {
        return MakeError(ErrorCode::ProtocolError, "Noise msg1 truncated");
    }
    X25519Key re{};
    std::memcpy(re.data(), message.data(), 32U);
    remote_ephemeral_ = re;
    MixHash(re);

    auto ee = X25519(ephem.private_key, re);
    if (IsAllZeroKey(ee)) {
        return MakeError(ErrorCode::CryptoError, "Invalid X25519 ee shared secret");
    }
    MixKey(ee);
    SecureZero(ee);

    auto rs_pt = DecryptAndHash(message.subspan(32U, 32U + kAeadTagSize));
    if (!rs_pt) {
        return std::unexpected(rs_pt.error());
    }
    X25519Key rs{};
    std::memcpy(rs.data(), rs_pt->data(), 32U);
    remote_static_ = rs;

    auto es = X25519(ephem.private_key, rs);
    if (IsAllZeroKey(es)) {
        return MakeError(ErrorCode::CryptoError, "Invalid X25519 es shared secret");
    }
    MixKey(es);
    SecureZero(es);

    auto payload = DecryptAndHash(message.subspan(32U + 32U + kAeadTagSize));
    if (!payload) {
        return std::unexpected(payload.error());
    }
    step_ = 2U;
    return payload;
}

Result<std::vector<std::uint8_t>> NoiseHandshake::ReadMsg2(std::span<const std::uint8_t> message) {
    if (!local_ephemeral_.has_value()) {
        return MakeError(ErrorCode::ProtocolError, "Missing local ephemeral key");
    }
    const X25519Keypair ephem = *local_ephemeral_;
    constexpr std::size_t kMinLen = 32U + kAeadTagSize + kAeadTagSize;
    if (message.size() < kMinLen) {
        return MakeError(ErrorCode::ProtocolError, "Noise msg2 truncated");
    }
    auto rs_pt = DecryptAndHash(message.subspan(0U, 32U + kAeadTagSize));
    if (!rs_pt) {
        return std::unexpected(rs_pt.error());
    }
    X25519Key rs{};
    std::memcpy(rs.data(), rs_pt->data(), 32U);
    remote_static_ = rs;

    auto se = X25519(ephem.private_key, rs);
    if (IsAllZeroKey(se)) {
        return MakeError(ErrorCode::CryptoError, "Invalid X25519 se shared secret");
    }
    MixKey(se);
    SecureZero(se);

    auto payload = DecryptAndHash(message.subspan(32U + kAeadTagSize));
    if (!payload) {
        return std::unexpected(payload.error());
    }
    step_ = 3U;
    return payload;
}

Result<std::vector<std::uint8_t>>
NoiseHandshake::ReadMessage(std::span<const std::uint8_t> message) {
    if (step_ >= 3U || IsMyTurnToWrite()) {
        return MakeError(ErrorCode::ProtocolError, "Noise ReadMessage called out of turn");
    }
    if (step_ == 0U) {
        return ReadMsg0(message);
    }
    if (step_ == 1U) {
        return ReadMsg1(message);
    }
    return ReadMsg2(message);
}

Result<NoiseSessionState> NoiseHandshake::Finish() {
    if (!IsComplete() || !remote_static_.has_value()) {
        return MakeError(ErrorCode::ProtocolError, "Noise handshake is not complete");
    }
    const auto split = NoiseHkdf2(ck_, {});
    NoiseSessionState session{};
    if (role_ == NoiseRole::Initiator) {
        session.send_cipher.InitializeKey(split.first);
        session.recv_cipher.InitializeKey(split.second);
    } else {
        session.recv_cipher.InitializeKey(split.first);
        session.send_cipher.InitializeKey(split.second);
    }
    session.handshake_hash = h_;
    session.remote_static_key = *remote_static_;
    SecureZero(ck_);
    return session;
}

} // namespace pigeon

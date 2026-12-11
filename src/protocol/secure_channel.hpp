#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "core/device_info.hpp"
#include "core/result.hpp"
#include "crypto/noise_xx.hpp"
#include "platform/socket.hpp"

namespace pigeon {

class SecureChannel {
public:
    static constexpr std::size_t kMaxFrameCiphertext = 65535U;
    static constexpr std::size_t kMaxPlaintext = kMaxFrameCiphertext - kAeadTagSize;

    SecureChannel() noexcept = default;
    ~SecureChannel() noexcept = default;

    SecureChannel(const SecureChannel&) = delete;
    SecureChannel& operator=(const SecureChannel&) = delete;
    SecureChannel(SecureChannel&&) noexcept = default;
    SecureChannel& operator=(SecureChannel&&) noexcept = default;

    [[nodiscard]] static Result<SecureChannel>
    Handshake(NativeSocket socket, NoiseRole role, const X25519Keypair& local_static,
              std::chrono::milliseconds timeout = std::chrono::milliseconds(10000));

    [[nodiscard]] Result<void> Send(std::span<const std::uint8_t> plaintext);
    [[nodiscard]] Result<void> SendBuffered(std::span<const std::uint8_t> plaintext);
    [[nodiscard]] Result<void> Flush();
    [[nodiscard]] Result<void> ReceiveInto(std::vector<std::uint8_t>& plaintext_out);
    [[nodiscard]] Result<std::vector<std::uint8_t>> Receive();

    [[nodiscard]] Result<void>
    SetTransferTimeouts(std::chrono::milliseconds timeout = std::chrono::milliseconds(60000));

    void Close() noexcept { socket_.Close(); }
    [[nodiscard]] bool IsOpen() const noexcept { return socket_.IsValid(); }

    [[nodiscard]] const X25519Key& RemoteStaticKey() const noexcept {
        return state_.remote_static_key;
    }
    [[nodiscard]] const Fingerprint& RemoteFingerprint() const noexcept {
        return remote_fp_;
    }
    [[nodiscard]] const Sha256Digest& HandshakeHash() const noexcept {
        return state_.handshake_hash;
    }
    [[nodiscard]] NativeSocket& Socket() noexcept { return socket_; }

private:
    SecureChannel(NativeSocket socket, NoiseSessionState state) noexcept
        : socket_(std::move(socket)), state_(std::move(state)),
          remote_fp_(ComputeSha256(state_.remote_static_key)) {}

    [[nodiscard]] static Result<void> WriteExact(NativeSocket& sock,
                                                 std::span<const std::uint8_t> data);
    [[nodiscard]] static Result<void> ReadExact(NativeSocket& sock, std::span<std::uint8_t> out);
    [[nodiscard]] static Result<void> WriteFrame(NativeSocket& sock,
                                                 std::span<const std::uint8_t> frame);
    [[nodiscard]] static Result<std::vector<std::uint8_t>> ReadFrame(NativeSocket& sock);

    [[nodiscard]] Result<void> ReadBufferedExact(std::span<std::uint8_t> out);

    NativeSocket socket_;
    NoiseSessionState state_{};
    Fingerprint remote_fp_{};
    std::vector<std::uint8_t> tx_batch_buf_;
    std::vector<std::uint8_t> rx_frame_buf_;
    std::vector<std::uint8_t> rx_stream_buf_;
    std::size_t rx_stream_pos_{0};
    std::size_t rx_stream_end_{0};
};

} // namespace pigeon

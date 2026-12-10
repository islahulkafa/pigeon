#include "protocol/secure_channel.hpp"

#include <array>
#include <cstring>

namespace pigeon {

Result<void> SecureChannel::WriteExact(NativeSocket& sock, std::span<const std::uint8_t> data) {
    std::size_t written = 0;
    while (written < data.size()) {
        const auto slice = std::span<const std::byte>(
            reinterpret_cast<const std::byte*>(data.data() + written), data.size() - written);
        auto res = sock.Send(slice);
        if (!res) {
            return std::unexpected(res.error());
        }
        if (res->closed) {
            return MakeError(ErrorCode::NetworkError, "Peer closed connection during write");
        }
        if (res->bytes == 0U) {
            return MakeError(ErrorCode::NetworkError, "Zero-byte write on blocking socket");
        }
        written += res->bytes;
    }
    return {};
}

Result<void> SecureChannel::ReadExact(NativeSocket& sock, std::span<std::uint8_t> out) {
    std::size_t read = 0;
    while (read < out.size()) {
        const auto slice = std::span<std::byte>(reinterpret_cast<std::byte*>(out.data() + read),
                                                out.size() - read);
        auto res = sock.Recv(slice);
        if (!res) {
            return std::unexpected(res.error());
        }
        if (res->closed) {
            return MakeError(ErrorCode::NetworkError, "Peer closed connection unexpectedly");
        }
        if (res->bytes == 0U) {
            return MakeError(ErrorCode::NetworkError, "Zero-byte read on blocking socket");
        }
        read += res->bytes;
    }
    return {};
}

Result<void> SecureChannel::WriteFrame(NativeSocket& sock, std::span<const std::uint8_t> frame) {
    if (frame.size() > kMaxFrameCiphertext) {
        return MakeError(ErrorCode::OutOfRange, "Frame exceeds 65535-byte Noise transport limit");
    }
    const std::array<std::uint8_t, 2> hdr{
        static_cast<std::uint8_t>((frame.size() >> 8U) & 0xFFU),
        static_cast<std::uint8_t>(frame.size() & 0xFFU),
    };
    if (auto res = WriteExact(sock, hdr); !res) {
        return std::unexpected(res.error());
    }
    return WriteExact(sock, frame);
}

Result<std::vector<std::uint8_t>> SecureChannel::ReadFrame(NativeSocket& sock) {
    std::array<std::uint8_t, 2> hdr{};
    if (auto res = ReadExact(sock, hdr); !res) {
        return std::unexpected(res.error());
    }
    const std::size_t len = (static_cast<std::size_t>(hdr[0]) << 8U) | hdr[1];
    std::vector<std::uint8_t> buf(len);
    if (len > 0U) {
        if (auto res = ReadExact(sock, buf); !res) {
            return std::unexpected(res.error());
        }
    }
    return buf;
}

Result<SecureChannel> SecureChannel::Handshake(NativeSocket socket, NoiseRole role,
                                               const X25519Keypair& local_static,
                                               std::chrono::milliseconds timeout) {
    if (!socket.IsValid()) {
        return MakeError(ErrorCode::InvalidArgument, "Invalid socket for SecureChannel");
    }
    (void)socket.SetNonBlocking(false);
    (void)socket.SetNoDelay(true);
    (void)socket.SetBufferSizes(1024 * 1024, 1024 * 1024);
    if (auto res = socket.SetRecvTimeout(timeout); !res) {
        return std::unexpected(res.error());
    }
    if (auto res = socket.SetSendTimeout(timeout); !res) {
        return std::unexpected(res.error());
    }

    NoiseHandshake hs(role, local_static);
    while (!hs.IsComplete()) {
        if (hs.IsMyTurnToWrite()) {
            auto msg = hs.WriteMessage();
            if (!msg) {
                return std::unexpected(msg.error());
            }
            if (auto res = WriteFrame(socket, *msg); !res) {
                return std::unexpected(res.error());
            }
        } else {
            auto frame = ReadFrame(socket);
            if (!frame) {
                return std::unexpected(frame.error());
            }
            auto payload = hs.ReadMessage(*frame);
            if (!payload) {
                return std::unexpected(payload.error());
            }
        }
    }

    auto state = hs.Finish();
    if (!state) {
        return std::unexpected(state.error());
    }
    return SecureChannel(std::move(socket), std::move(*state));
}

Result<void> SecureChannel::Send(std::span<const std::uint8_t> plaintext) {
    if (!socket_.IsValid()) {
        return MakeError(ErrorCode::NetworkError, "SecureChannel is closed");
    }
    if (plaintext.size() > kMaxPlaintext) {
        return MakeError(ErrorCode::OutOfRange, "Plaintext exceeds max Noise frame size");
    }
    if (auto enc = state_.send_cipher.EncryptWithAdInto({}, plaintext, tx_frame_buf_, 2U); !enc) {
        Close();
        return std::unexpected(enc.error());
    }
    const std::size_t ct_len = tx_frame_buf_.size() - 2U;
    if (ct_len > kMaxFrameCiphertext) {
        Close();
        return MakeError(ErrorCode::OutOfRange, "Frame exceeds 65535-byte Noise transport limit");
    }
    tx_frame_buf_[0] = static_cast<std::uint8_t>((ct_len >> 8U) & 0xFFU);
    tx_frame_buf_[1] = static_cast<std::uint8_t>(ct_len & 0xFFU);
    auto res = WriteExact(socket_, tx_frame_buf_);
    if (!res) {
        Close();
        return std::unexpected(res.error());
    }
    return {};
}

Result<void> SecureChannel::ReceiveInto(std::vector<std::uint8_t>& plaintext_out) {
    if (!socket_.IsValid()) {
        return MakeError(ErrorCode::NetworkError, "SecureChannel is closed");
    }
    std::array<std::uint8_t, 2> hdr{};
    if (auto res = ReadExact(socket_, hdr); !res) {
        Close();
        return std::unexpected(res.error());
    }
    const std::size_t len = (static_cast<std::size_t>(hdr[0]) << 8U) | hdr[1];
    rx_frame_buf_.resize(len);
    if (len > 0U) {
        if (auto res = ReadExact(socket_, rx_frame_buf_); !res) {
            Close();
            return std::unexpected(res.error());
        }
    }
    if (auto dec = state_.recv_cipher.DecryptWithAdInto({}, rx_frame_buf_, plaintext_out); !dec) {
        Close();
        return std::unexpected(dec.error());
    }
    return {};
}

Result<std::vector<std::uint8_t>> SecureChannel::Receive() {
    std::vector<std::uint8_t> pt;
    if (auto res = ReceiveInto(pt); !res) {
        return std::unexpected(res.error());
    }
    return pt;
}

} // namespace pigeon

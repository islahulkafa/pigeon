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
    (void)socket.SetKeepAlive(true);
    (void)socket.SetBufferSizes(4 * 1024 * 1024, 4 * 1024 * 1024);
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

Result<void> SecureChannel::SetTransferTimeouts(std::chrono::milliseconds timeout) {
    if (!socket_.IsValid()) {
        return MakeError(ErrorCode::NetworkError, "SecureChannel is closed");
    }
    if (auto res = socket_.SetRecvTimeout(timeout); !res) {
        return std::unexpected(res.error());
    }
    return socket_.SetSendTimeout(timeout);
}

Result<void> SecureChannel::SendBuffered(std::span<const std::uint8_t> plaintext) {
    if (!socket_.IsValid()) {
        return MakeError(ErrorCode::NetworkError, "SecureChannel is closed");
    }
    if (plaintext.size() > kMaxPlaintext) {
        return MakeError(ErrorCode::OutOfRange, "Plaintext exceeds max Noise frame size");
    }
    if (tx_batch_buf_.capacity() == 0U) {
        tx_batch_buf_.reserve(512U * 1024U + 65536U);
    }
    const std::size_t frame_start = tx_batch_buf_.size();
    auto enc = state_.send_cipher.EncryptWithAdAppend({}, plaintext, tx_batch_buf_, 2U);
    if (!enc) {
        Close();
        return std::unexpected(enc.error());
    }
    const std::size_t ct_len = *enc;
    if (ct_len > kMaxFrameCiphertext) {
        tx_batch_buf_.resize(frame_start);
        Close();
        return MakeError(ErrorCode::OutOfRange, "Frame exceeds 65535-byte Noise transport limit");
    }
    tx_batch_buf_[frame_start] = static_cast<std::uint8_t>((ct_len >> 8U) & 0xFFU);
    tx_batch_buf_[frame_start + 1U] = static_cast<std::uint8_t>(ct_len & 0xFFU);
    if (tx_batch_buf_.size() >= 512U * 1024U) {
        return Flush();
    }
    return {};
}

Result<void> SecureChannel::Flush() {
    if (tx_batch_buf_.empty()) {
        return {};
    }
    if (!socket_.IsValid()) {
        tx_batch_buf_.clear();
        return MakeError(ErrorCode::NetworkError, "SecureChannel is closed");
    }
    auto res = WriteExact(socket_, tx_batch_buf_);
    tx_batch_buf_.clear();
    if (!res) {
        Close();
        return std::unexpected(res.error());
    }
    return {};
}

Result<void> SecureChannel::Send(std::span<const std::uint8_t> plaintext) {
    if (auto res = SendBuffered(plaintext); !res) {
        return std::unexpected(res.error());
    }
    return Flush();
}

Result<void> SecureChannel::ReadBufferedExact(std::span<std::uint8_t> out) {
    constexpr std::size_t kRxBufSize = 512U * 1024U;
    if (rx_stream_buf_.empty()) {
        rx_stream_buf_.resize(kRxBufSize);
    }
    std::size_t copied = 0;
    while (copied < out.size()) {
        if (rx_stream_pos_ < rx_stream_end_) {
            const std::size_t avail = rx_stream_end_ - rx_stream_pos_;
            const std::size_t take = (out.size() - copied) < avail ? (out.size() - copied) : avail;
            std::memcpy(out.data() + copied, rx_stream_buf_.data() + rx_stream_pos_, take);
            rx_stream_pos_ += take;
            copied += take;
            continue;
        }
        rx_stream_pos_ = 0;
        rx_stream_end_ = 0;
        const auto dst = std::span<std::byte>(
            reinterpret_cast<std::byte*>(rx_stream_buf_.data()), rx_stream_buf_.size());
        auto res = socket_.Recv(dst);
        if (!res) {
            return std::unexpected(res.error());
        }
        if (res->closed) {
            return MakeError(ErrorCode::NetworkError, "Peer closed connection unexpectedly");
        }
        if (res->bytes == 0U) {
            return MakeError(ErrorCode::NetworkError, "Zero-byte read on blocking socket");
        }
        rx_stream_end_ = res->bytes;
    }
    return {};
}

Result<void> SecureChannel::ReceiveInto(std::vector<std::uint8_t>& plaintext_out) {
    if (!socket_.IsValid()) {
        return MakeError(ErrorCode::NetworkError, "SecureChannel is closed");
    }
    std::array<std::uint8_t, 2> hdr{};
    if (auto res = ReadBufferedExact(hdr); !res) {
        Close();
        return std::unexpected(res.error());
    }
    const std::size_t len = (static_cast<std::size_t>(hdr[0]) << 8U) | hdr[1];
    std::span<const std::uint8_t> frame_span;
    if (len == 0U) {
        frame_span = {};
    } else if (rx_stream_end_ - rx_stream_pos_ >= len) {
        frame_span = std::span<const std::uint8_t>(rx_stream_buf_.data() + rx_stream_pos_, len);
        rx_stream_pos_ += len;
    } else {
        rx_frame_buf_.resize(len);
        if (auto res = ReadBufferedExact(rx_frame_buf_); !res) {
            Close();
            return std::unexpected(res.error());
        }
        frame_span = rx_frame_buf_;
    }
    if (auto dec = state_.recv_cipher.DecryptWithAdInto({}, frame_span, plaintext_out); !dec) {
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

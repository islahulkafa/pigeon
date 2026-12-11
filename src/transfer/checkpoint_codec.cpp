#include "transfer/checkpoint_codec.hpp"

#include "core/encoding.hpp"

#include <algorithm>
#include <cstring>

namespace pigeon {

namespace {

constexpr std::array<std::uint8_t, 4> kCkptMagic = {'P', 'G', 'C', 'K'};
constexpr std::uint8_t kCkptVersion = 1U;

void WriteLe32Ptr(std::uint8_t* dst, std::uint32_t v) noexcept {
    dst[0] = static_cast<std::uint8_t>(v & 0xFFU);
    dst[1] = static_cast<std::uint8_t>((v >> 8U) & 0xFFU);
    dst[2] = static_cast<std::uint8_t>((v >> 16U) & 0xFFU);
    dst[3] = static_cast<std::uint8_t>((v >> 24U) & 0xFFU);
}

void WriteLe64Ptr(std::uint8_t* dst, std::uint64_t v) noexcept {
    for (std::size_t i = 0; i < 8U; ++i) {
        dst[i] = static_cast<std::uint8_t>((v >> (i * 8U)) & 0xFFU);
    }
}

} // namespace

std::array<std::uint8_t, kCkptBinarySize>
EncodeCheckpointBinary(const PartialCheckpoint& ckpt) noexcept {
    std::array<std::uint8_t, kCkptBinarySize> buf{};
    std::size_t pos = 0;
    std::memcpy(buf.data() + pos, kCkptMagic.data(), 4U);
    pos += 4U;
    buf[pos++] = kCkptVersion;
    WriteLe64Ptr(buf.data() + pos, ckpt.offset);
    pos += 8U;
    for (std::size_t i = 0; i < 8U; ++i) {
        WriteLe32Ptr(buf.data() + pos, ckpt.midstate.state[i]);
        pos += 4U;
    }
    std::memcpy(buf.data() + pos, ckpt.midstate.buffer.data(), 64U);
    pos += 64U;
    buf[pos++] = ckpt.midstate.buffer_len;
    WriteLe64Ptr(buf.data() + pos, ckpt.midstate.total_bytes);
    pos += 8U;
    std::memcpy(buf.data() + pos, ckpt.prefix_sha256.data(), 32U);
    return buf;
}

std::optional<PartialCheckpoint>
DecodeCheckpointBinary(std::span<const std::uint8_t> buf) noexcept {
    if (buf.size() != kCkptBinarySize) {
        return std::nullopt;
    }
    if (!std::equal(kCkptMagic.begin(), kCkptMagic.end(), buf.begin()) || buf[4] != kCkptVersion) {
        return std::nullopt;
    }
    PartialCheckpoint ckpt{};
    std::size_t pos = 5U;
    ckpt.offset = ReadU64Le(buf.data() + pos);
    pos += 8U;
    for (std::size_t i = 0; i < 8U; ++i) {
        ckpt.midstate.state[i] = ReadU32Le(buf.data() + pos);
        pos += 4U;
    }
    std::memcpy(ckpt.midstate.buffer.data(), buf.data() + pos, 64U);
    pos += 64U;
    ckpt.midstate.buffer_len = buf[pos++];
    ckpt.midstate.total_bytes = ReadU64Le(buf.data() + pos);
    pos += 8U;
    std::memcpy(ckpt.prefix_sha256.data(), buf.data() + pos, 32U);
    if (ckpt.midstate.buffer_len >= Sha256::kBlockSize ||
        ckpt.midstate.total_bytes != ckpt.offset) {
        return std::nullopt;
    }
    return ckpt;
}

} // namespace pigeon

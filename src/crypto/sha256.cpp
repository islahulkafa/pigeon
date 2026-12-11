#include "crypto/sha256.hpp"

#include <array>
#include <bit>
#include <cstring>

#if defined(__x86_64__) || defined(_M_X64)
#include <immintrin.h>
#if defined(_WIN32)
#include <intrin.h>
#else
#include <cpuid.h>
#endif
#elif defined(__aarch64__) && defined(__linux__)
#include <arm_neon.h>
#include <sys/auxv.h>
#ifndef HWCAP_SHA2
#define HWCAP_SHA2 (1UL << 6)
#endif
#endif

namespace pigeon {

namespace {

constexpr std::array<std::uint32_t, 64> kSha256K = {
    0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U, 0x3956c25bU, 0x59f111f1U, 0x923f82a4U,
    0xab1c5ed5U, 0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U, 0x72be5d74U, 0x80deb1feU,
    0x9bdc06a7U, 0xc19bf174U, 0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU, 0x2de92c6fU,
    0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU, 0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U,
    0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U, 0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU,
    0x53380d13U, 0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U, 0xa2bfe8a1U, 0xa81a664bU,
    0xc24b8b70U, 0xc76c51a3U, 0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U, 0x19a4c116U,
    0x1e376c08U, 0x2748774cU, 0x34b0bcb5U, 0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
    0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U, 0x90befffaU, 0xa4506cebU, 0xbef9a3f7U,
    0xc67178f2U};

[[nodiscard]] constexpr std::uint32_t LoadBe32(const std::uint8_t* p) noexcept {
    return (static_cast<std::uint32_t>(p[0]) << 24U) | (static_cast<std::uint32_t>(p[1]) << 16U) |
           (static_cast<std::uint32_t>(p[2]) << 8U) | static_cast<std::uint32_t>(p[3]);
}

constexpr void StoreBe32(std::uint8_t* p, std::uint32_t v) noexcept {
    p[0] = static_cast<std::uint8_t>((v >> 24U) & 0xFFU);
    p[1] = static_cast<std::uint8_t>((v >> 16U) & 0xFFU);
    p[2] = static_cast<std::uint8_t>((v >> 8U) & 0xFFU);
    p[3] = static_cast<std::uint8_t>(v & 0xFFU);
}

#if (defined(__x86_64__) || defined(_M_X64)) && !defined(_MSC_VER)
[[nodiscard]] bool DetectShaNi() noexcept {
    int info1[4]{};
    int info7[4]{};
#if defined(_WIN32)
    __cpuidex(info1, 1, 0);
    __cpuidex(info7, 7, 0);
#else
    __cpuid_count(1, 0, info1[0], info1[1], info1[2], info1[3]);
    __cpuid_count(7, 0, info7[0], info7[1], info7[2], info7[3]);
#endif
    const bool has_sse41 = (static_cast<std::uint32_t>(info1[2]) & (1U << 19U)) != 0U;
    const bool has_sha = (static_cast<std::uint32_t>(info7[1]) & (1U << 29U)) != 0U;
    return has_sse41 && has_sha;
}

__attribute__((target("sha,sse4.1"))) void
ProcessBlocksShaNi(std::array<std::uint32_t, 8>& state, const std::uint8_t* data,
                   std::size_t block_count) noexcept {
    const __m128i shuf_mask = _mm_set_epi64x(0x0c0d0e0f08090a0bLL, 0x0405060700010203LL);
    __m128i s0 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(state.data()));
    __m128i s1 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(state.data() + 4U));
    __m128i tmp = _mm_shuffle_epi32(s0, 0xB1);
    s1 = _mm_shuffle_epi32(s1, 0x1B);
    __m128i abef = _mm_alignr_epi8(tmp, s1, 8);
    __m128i cdgh = _mm_blend_epi16(s1, tmp, 0xF0);

    for (std::size_t b = 0; b < block_count; ++b) {
        const std::uint8_t* blk = data + (b * 64U);
        const __m128i abef_save = abef;
        const __m128i cdgh_save = cdgh;

        __m128i msg0 = _mm_shuffle_epi8(
            _mm_loadu_si128(reinterpret_cast<const __m128i*>(blk + 0U)), shuf_mask);
        __m128i msg = _mm_add_epi32(
            msg0, _mm_loadu_si128(reinterpret_cast<const __m128i*>(kSha256K.data() + 0U)));
        cdgh = _mm_sha256rnds2_epu32(cdgh, abef, msg);
        abef = _mm_sha256rnds2_epu32(abef, cdgh, _mm_shuffle_epi32(msg, 0x0E));

        __m128i msg1 = _mm_shuffle_epi8(
            _mm_loadu_si128(reinterpret_cast<const __m128i*>(blk + 16U)), shuf_mask);
        msg = _mm_add_epi32(
            msg1, _mm_loadu_si128(reinterpret_cast<const __m128i*>(kSha256K.data() + 4U)));
        cdgh = _mm_sha256rnds2_epu32(cdgh, abef, msg);
        abef = _mm_sha256rnds2_epu32(abef, cdgh, _mm_shuffle_epi32(msg, 0x0E));
        msg0 = _mm_sha256msg1_epu32(msg0, msg1);

        __m128i msg2 = _mm_shuffle_epi8(
            _mm_loadu_si128(reinterpret_cast<const __m128i*>(blk + 32U)), shuf_mask);
        msg = _mm_add_epi32(
            msg2, _mm_loadu_si128(reinterpret_cast<const __m128i*>(kSha256K.data() + 8U)));
        cdgh = _mm_sha256rnds2_epu32(cdgh, abef, msg);
        abef = _mm_sha256rnds2_epu32(abef, cdgh, _mm_shuffle_epi32(msg, 0x0E));
        msg1 = _mm_sha256msg1_epu32(msg1, msg2);

        __m128i msg3 = _mm_shuffle_epi8(
            _mm_loadu_si128(reinterpret_cast<const __m128i*>(blk + 48U)), shuf_mask);
        msg = _mm_add_epi32(
            msg3, _mm_loadu_si128(reinterpret_cast<const __m128i*>(kSha256K.data() + 12U)));
        cdgh = _mm_sha256rnds2_epu32(cdgh, abef, msg);
        abef = _mm_sha256rnds2_epu32(abef, cdgh, _mm_shuffle_epi32(msg, 0x0E));

        for (std::size_t r = 16U; r < 64U; r += 16U) {
            msg0 = _mm_sha256msg2_epu32(_mm_add_epi32(msg0, _mm_alignr_epi8(msg3, msg2, 4)), msg3);
            msg = _mm_add_epi32(
                msg0, _mm_loadu_si128(reinterpret_cast<const __m128i*>(kSha256K.data() + r)));
            cdgh = _mm_sha256rnds2_epu32(cdgh, abef, msg);
            abef = _mm_sha256rnds2_epu32(abef, cdgh, _mm_shuffle_epi32(msg, 0x0E));
            msg2 = _mm_sha256msg1_epu32(msg2, msg3);

            msg1 = _mm_sha256msg2_epu32(_mm_add_epi32(msg1, _mm_alignr_epi8(msg0, msg3, 4)), msg0);
            msg = _mm_add_epi32(
                msg1, _mm_loadu_si128(reinterpret_cast<const __m128i*>(kSha256K.data() + r + 4U)));
            cdgh = _mm_sha256rnds2_epu32(cdgh, abef, msg);
            abef = _mm_sha256rnds2_epu32(abef, cdgh, _mm_shuffle_epi32(msg, 0x0E));
            msg3 = _mm_sha256msg1_epu32(msg3, msg0);

            msg2 = _mm_sha256msg2_epu32(_mm_add_epi32(msg2, _mm_alignr_epi8(msg1, msg0, 4)), msg1);
            msg = _mm_add_epi32(
                msg2, _mm_loadu_si128(reinterpret_cast<const __m128i*>(kSha256K.data() + r + 8U)));
            cdgh = _mm_sha256rnds2_epu32(cdgh, abef, msg);
            abef = _mm_sha256rnds2_epu32(abef, cdgh, _mm_shuffle_epi32(msg, 0x0E));
            if (r + 16U < 64U) {
                msg0 = _mm_sha256msg1_epu32(msg0, msg1);
            }

            msg3 = _mm_sha256msg2_epu32(_mm_add_epi32(msg3, _mm_alignr_epi8(msg2, msg1, 4)), msg2);
            msg = _mm_add_epi32(
                msg3,
                _mm_loadu_si128(reinterpret_cast<const __m128i*>(kSha256K.data() + r + 12U)));
            cdgh = _mm_sha256rnds2_epu32(cdgh, abef, msg);
            abef = _mm_sha256rnds2_epu32(abef, cdgh, _mm_shuffle_epi32(msg, 0x0E));
            if (r + 16U < 64U) {
                msg1 = _mm_sha256msg1_epu32(msg1, msg2);
            }
        }

        abef = _mm_add_epi32(abef, abef_save);
        cdgh = _mm_add_epi32(cdgh, cdgh_save);
    }

    tmp = _mm_shuffle_epi32(abef, 0x1B);
    s1 = _mm_shuffle_epi32(cdgh, 0xB1);
    s0 = _mm_alignr_epi8(tmp, s1, 8);
    s1 = _mm_blend_epi16(s1, tmp, 0xF0);
    s0 = _mm_shuffle_epi32(s0, 0xB1);
    s1 = _mm_shuffle_epi32(s1, 0x1B);
    _mm_storeu_si128(reinterpret_cast<__m128i*>(state.data()), s0);
    _mm_storeu_si128(reinterpret_cast<__m128i*>(state.data() + 4U), s1);
}
#elif defined(__aarch64__) && defined(__linux__)
[[nodiscard]] bool DetectArmv8Sha2() noexcept {
    return (getauxval(AT_HWCAP) & HWCAP_SHA2) != 0UL;
}

__attribute__((target("sha2"))) inline void
Sha256Round4Armv8(uint32x4_t& abcd, uint32x4_t& efgh, uint32x4_t w, std::size_t k_off) noexcept {
    const uint32x4_t wk = vaddq_u32(w, vld1q_u32(kSha256K.data() + k_off));
    const uint32x4_t tmp = abcd;
    abcd = vsha256hq_u32(abcd, efgh, wk);
    efgh = vsha256h2q_u32(efgh, tmp, wk);
}

__attribute__((target("sha2"))) void ProcessBlocksArmv8(std::array<std::uint32_t, 8>& state,
                                                        const std::uint8_t* data,
                                                        std::size_t block_count) noexcept {
    uint32x4_t abcd = vld1q_u32(state.data());
    uint32x4_t efgh = vld1q_u32(state.data() + 4U);

    for (std::size_t b = 0; b < block_count; ++b) {
        const std::uint8_t* blk = data + (b * 64U);
        const uint32x4_t abcd_save = abcd;
        const uint32x4_t efgh_save = efgh;

        uint32x4_t w0 = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(blk + 0U)));
        uint32x4_t w1 = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(blk + 16U)));
        uint32x4_t w2 = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(blk + 32U)));
        uint32x4_t w3 = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(blk + 48U)));

        Sha256Round4Armv8(abcd, efgh, w0, 0U);
        Sha256Round4Armv8(abcd, efgh, w1, 4U);
        Sha256Round4Armv8(abcd, efgh, w2, 8U);
        Sha256Round4Armv8(abcd, efgh, w3, 12U);

        for (std::size_t r = 16U; r < 64U; r += 16U) {
            w0 = vsha256su1q_u32(vsha256su0q_u32(w0, w1), w2, w3);
            Sha256Round4Armv8(abcd, efgh, w0, r);
            w1 = vsha256su1q_u32(vsha256su0q_u32(w1, w2), w3, w0);
            Sha256Round4Armv8(abcd, efgh, w1, r + 4U);
            w2 = vsha256su1q_u32(vsha256su0q_u32(w2, w3), w0, w1);
            Sha256Round4Armv8(abcd, efgh, w2, r + 8U);
            w3 = vsha256su1q_u32(vsha256su0q_u32(w3, w0), w1, w2);
            Sha256Round4Armv8(abcd, efgh, w3, r + 12U);
        }

        abcd = vaddq_u32(abcd, abcd_save);
        efgh = vaddq_u32(efgh, efgh_save);
    }

    vst1q_u32(state.data(), abcd);
    vst1q_u32(state.data() + 4U, efgh);
}
#endif

} // namespace

Sha256::Sha256() noexcept
    : state_{0x6a09e667U, 0xbb67ae85U, 0x3c6ef372U, 0xa54ff53aU,
             0x510e527fU, 0x9b05688cU, 0x1f83d9abU, 0x5be0cd19U} {}

void Sha256::ProcessBlock(const std::uint8_t* block) noexcept {
    std::array<std::uint32_t, 64> w{};
    for (std::size_t i = 0; i < 16U; ++i) {
        w[i] = LoadBe32(block + (i * 4U));
    }
    for (std::size_t i = 16U; i < 64U; ++i) {
        const std::uint32_t s0 =
            std::rotr(w[i - 15U], 7) ^ std::rotr(w[i - 15U], 18) ^ (w[i - 15U] >> 3U);
        const std::uint32_t s1 =
            std::rotr(w[i - 2U], 17) ^ std::rotr(w[i - 2U], 19) ^ (w[i - 2U] >> 10U);
        w[i] = w[i - 16U] + s0 + w[i - 7U] + s1;
    }

    std::uint32_t a = state_[0];
    std::uint32_t b = state_[1];
    std::uint32_t c = state_[2];
    std::uint32_t d = state_[3];
    std::uint32_t e = state_[4];
    std::uint32_t f = state_[5];
    std::uint32_t g = state_[6];
    std::uint32_t h = state_[7];

    for (std::size_t i = 0; i < 64U; ++i) {
        const std::uint32_t s1 = std::rotr(e, 6) ^ std::rotr(e, 11) ^ std::rotr(e, 25);
        const std::uint32_t ch = (e & f) ^ ((~e) & g);
        const std::uint32_t temp1 = h + s1 + ch + kSha256K[i] + w[i];
        const std::uint32_t s0 = std::rotr(a, 2) ^ std::rotr(a, 13) ^ std::rotr(a, 22);
        const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        const std::uint32_t temp2 = s0 + maj;

        h = g;
        g = f;
        f = e;
        e = d + temp1;
        d = c;
        c = b;
        b = a;
        a = temp1 + temp2;
    }

    state_[0] += a;
    state_[1] += b;
    state_[2] += c;
    state_[3] += d;
    state_[4] += e;
    state_[5] += f;
    state_[6] += g;
    state_[7] += h;
}

void Sha256::ProcessBlocks(const std::uint8_t* blocks, std::size_t block_count) noexcept {
    if (block_count == 0U) {
        return;
    }
#if (defined(__x86_64__) || defined(_M_X64)) && !defined(_MSC_VER)
    static const bool kHasShaNi = DetectShaNi();
    if (kHasShaNi) {
        ProcessBlocksShaNi(state_, blocks, block_count);
        return;
    }
#elif defined(__aarch64__) && defined(__linux__)
    static const bool kHasArmv8Sha2 = DetectArmv8Sha2();
    if (kHasArmv8Sha2) {
        ProcessBlocksArmv8(state_, blocks, block_count);
        return;
    }
#endif
    for (std::size_t i = 0; i < block_count; ++i) {
        ProcessBlock(blocks + (i * kBlockSize));
    }
}

void Sha256::Update(std::span<const std::uint8_t> data) noexcept {
    if (data.empty()) {
        return;
    }
    total_bytes_ += data.size();
    std::size_t offset = 0;

    if (buffer_len_ > 0U) {
        const std::size_t need = kBlockSize - buffer_len_;
        const std::size_t take = data.size() < need ? data.size() : need;
        std::memcpy(buffer_.data() + buffer_len_, data.data(), take);
        buffer_len_ += take;
        offset += take;
        if (buffer_len_ == kBlockSize) {
            ProcessBlocks(buffer_.data(), 1U);
            buffer_len_ = 0;
        }
    }

    const std::size_t full_blocks = (data.size() - offset) / kBlockSize;
    if (full_blocks > 0U) {
        ProcessBlocks(data.data() + offset, full_blocks);
        offset += full_blocks * kBlockSize;
    }

    const std::size_t rem = data.size() - offset;
    if (rem > 0U) {
        std::memcpy(buffer_.data(), data.data() + offset, rem);
        buffer_len_ = rem;
    }
}

void Sha256::Update(std::span<const std::byte> data) noexcept {
    Update(std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(data.data()),
                                         data.size()));
}

Sha256Digest Sha256::Finalize() noexcept {
    const std::uint64_t total_bits = total_bytes_ * 8ULL;
    buffer_[buffer_len_++] = 0x80U;
    if (buffer_len_ > 56U) {
        std::memset(buffer_.data() + buffer_len_, 0, kBlockSize - buffer_len_);
        ProcessBlock(buffer_.data());
        buffer_len_ = 0;
    }
    std::memset(buffer_.data() + buffer_len_, 0, 56U - buffer_len_);
    for (std::size_t i = 0; i < 8U; ++i) {
        buffer_[56U + i] = static_cast<std::uint8_t>((total_bits >> ((7U - i) * 8U)) & 0xFFU);
    }
    ProcessBlock(buffer_.data());

    Sha256Digest digest{};
    for (std::size_t i = 0; i < 8U; ++i) {
        StoreBe32(digest.data() + (i * 4U), state_[i]);
    }
    return digest;
}

Sha256State Sha256::SaveState() const noexcept {
    Sha256State out{};
    out.state = state_;
    out.buffer = buffer_;
    out.buffer_len = static_cast<std::uint8_t>(buffer_len_);
    out.total_bytes = total_bytes_;
    return out;
}

bool Sha256::RestoreState(const Sha256State& saved) noexcept {
    if (saved.buffer_len >= kBlockSize) {
        return false;
    }
    state_ = saved.state;
    buffer_ = saved.buffer;
    buffer_len_ = saved.buffer_len;
    total_bytes_ = saved.total_bytes;
    return true;
}

Sha256Digest Sha256::CurrentDigest() const noexcept {
    Sha256 copy = *this;
    return copy.Finalize();
}

Sha256Digest ComputeSha256(std::span<const std::uint8_t> data) noexcept {
    Sha256 hasher;
    hasher.Update(data);
    return hasher.Finalize();
}

Sha256Digest ComputeSha256(std::span<const std::byte> data) noexcept {
    Sha256 hasher;
    hasher.Update(data);
    return hasher.Finalize();
}

bool ConstantTimeEqual(std::span<const std::uint8_t> a, std::span<const std::uint8_t> b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    std::uint8_t diff = 0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        diff |= static_cast<std::uint8_t>(a[i] ^ b[i]);
    }
    return diff == 0U;
}

void SecureZero(std::span<std::uint8_t> data) noexcept {
    volatile std::uint8_t* ptr = data.data();
    for (std::size_t i = 0; i < data.size(); ++i) {
        ptr[i] = 0;
    }
}

} // namespace pigeon

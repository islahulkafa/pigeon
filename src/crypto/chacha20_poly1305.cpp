#include "crypto/chacha20_poly1305.hpp"

#include "crypto/sha256.hpp"

#include <array>
#include <bit>
#include <cstring>

#if defined(__x86_64__) || defined(_M_X64)
#include <immintrin.h>
#if !defined(_MSC_VER)
#if defined(_WIN32)
#include <intrin.h>
#else
#include <cpuid.h>
#endif
#endif
#elif defined(__aarch64__)
#include <arm_neon.h>
#endif

namespace pigeon {

namespace {

[[nodiscard]] constexpr std::uint32_t LoadLe32(const std::uint8_t* p) noexcept {
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8U) |
           (static_cast<std::uint32_t>(p[2]) << 16U) | (static_cast<std::uint32_t>(p[3]) << 24U);
}

constexpr void StoreLe32(std::uint8_t* p, std::uint32_t v) noexcept {
    p[0] = static_cast<std::uint8_t>(v & 0xFFU);
    p[1] = static_cast<std::uint8_t>((v >> 8U) & 0xFFU);
    p[2] = static_cast<std::uint8_t>((v >> 16U) & 0xFFU);
    p[3] = static_cast<std::uint8_t>((v >> 24U) & 0xFFU);
}

constexpr std::uint64_t LoadLe64(const std::uint8_t* p) noexcept {
    std::uint64_t v = 0;
    for (std::size_t i = 0; i < 8U; ++i) {
        v |= static_cast<std::uint64_t>(p[i]) << (i * 8U);
    }
    return v;
}

constexpr void StoreLe64(std::uint8_t* p, std::uint64_t v) noexcept {
    for (std::size_t i = 0; i < 8U; ++i) {
        p[i] = static_cast<std::uint8_t>((v >> (i * 8U)) & 0xFFU);
    }
}

constexpr void QuarterRound(std::uint32_t& a, std::uint32_t& b, std::uint32_t& c,
                            std::uint32_t& d) noexcept {
    a += b;
    d ^= a;
    d = std::rotl(d, 16);
    c += d;
    b ^= c;
    b = std::rotl(b, 12);
    a += b;
    d ^= a;
    d = std::rotl(d, 8);
    c += d;
    b ^= c;
    b = std::rotl(b, 7);
}

void ChaCha20Block(const AeadKey& key, std::uint32_t counter, const AeadNonce& nonce,
                   std::array<std::uint8_t, 64>& out) noexcept {
    std::array<std::uint32_t, 16> state{
        0x61707865U,
        0x3320646eU,
        0x79622d32U,
        0x6b206574U,
        LoadLe32(key.data() + 0U),
        LoadLe32(key.data() + 4U),
        LoadLe32(key.data() + 8U),
        LoadLe32(key.data() + 12U),
        LoadLe32(key.data() + 16U),
        LoadLe32(key.data() + 20U),
        LoadLe32(key.data() + 24U),
        LoadLe32(key.data() + 28U),
        counter,
        LoadLe32(nonce.data() + 0U),
        LoadLe32(nonce.data() + 4U),
        LoadLe32(nonce.data() + 8U),
    };

    auto working = state;
    for (int i = 0; i < 10; ++i) {
        QuarterRound(working[0], working[4], working[8], working[12]);
        QuarterRound(working[1], working[5], working[9], working[13]);
        QuarterRound(working[2], working[6], working[10], working[14]);
        QuarterRound(working[3], working[7], working[11], working[15]);

        QuarterRound(working[0], working[5], working[10], working[15]);
        QuarterRound(working[1], working[6], working[11], working[12]);
        QuarterRound(working[2], working[7], working[8], working[13]);
        QuarterRound(working[3], working[4], working[9], working[14]);
    }

    for (std::size_t i = 0; i < 16U; ++i) {
        StoreLe32(out.data() + (i * 4U), working[i] + state[i]);
    }
}

#if defined(__x86_64__) || defined(_M_X64)
inline __m128i Rotl32Sse2(__m128i v, int r) noexcept {
    return _mm_xor_si128(_mm_slli_epi32(v, r), _mm_srli_epi32(v, 32 - r));
}

inline void QuarterRound4xSse2(__m128i& a, __m128i& b, __m128i& c, __m128i& d) noexcept {
    a = _mm_add_epi32(a, b);
    d = _mm_xor_si128(d, a);
    d = Rotl32Sse2(d, 16);
    c = _mm_add_epi32(c, d);
    b = _mm_xor_si128(b, c);
    b = Rotl32Sse2(b, 12);
    a = _mm_add_epi32(a, b);
    d = _mm_xor_si128(d, a);
    d = Rotl32Sse2(d, 8);
    c = _mm_add_epi32(c, d);
    b = _mm_xor_si128(b, c);
    b = Rotl32Sse2(b, 7);
}

inline void StoreXor4xSse2(__m128i r0, __m128i r1, __m128i r2, __m128i r3, std::size_t col_bytes,
                           const std::uint8_t* in, std::uint8_t* out) noexcept {
    const __m128i t0 = _mm_unpacklo_epi32(r0, r1);
    const __m128i t1 = _mm_unpacklo_epi32(r2, r3);
    const __m128i t2 = _mm_unpackhi_epi32(r0, r1);
    const __m128i t3 = _mm_unpackhi_epi32(r2, r3);

    const __m128i b0 = _mm_unpacklo_epi64(t0, t1);
    const __m128i b1 = _mm_unpackhi_epi64(t0, t1);
    const __m128i b2 = _mm_unpacklo_epi64(t2, t3);
    const __m128i b3 = _mm_unpackhi_epi64(t2, t3);

    auto xor_store = [&](std::size_t block_idx, __m128i ks) {
        const std::size_t off = block_idx * 64U + col_bytes;
        const __m128i src = _mm_loadu_si128(reinterpret_cast<const __m128i*>(in + off));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(out + off), _mm_xor_si128(src, ks));
    };
    xor_store(0U, b0);
    xor_store(1U, b1);
    xor_store(2U, b2);
    xor_store(3U, b3);
}

void ChaCha20Xor4BlocksSse2(const std::array<std::uint32_t, 16>& base, std::uint32_t counter,
                            const std::uint8_t* in, std::uint8_t* out) noexcept {
    std::array<__m128i, 16> init{};
    for (std::size_t i = 0; i < 16U; ++i) {
        init[i] = _mm_set1_epi32(static_cast<int>(base[i]));
    }
    init[12] = _mm_set_epi32(static_cast<int>(counter + 3U), static_cast<int>(counter + 2U),
                             static_cast<int>(counter + 1U), static_cast<int>(counter));

    auto x = init;
    for (int i = 0; i < 10; ++i) {
        QuarterRound4xSse2(x[0], x[4], x[8], x[12]);
        QuarterRound4xSse2(x[1], x[5], x[9], x[13]);
        QuarterRound4xSse2(x[2], x[6], x[10], x[14]);
        QuarterRound4xSse2(x[3], x[7], x[11], x[15]);

        QuarterRound4xSse2(x[0], x[5], x[10], x[15]);
        QuarterRound4xSse2(x[1], x[6], x[11], x[12]);
        QuarterRound4xSse2(x[2], x[7], x[8], x[13]);
        QuarterRound4xSse2(x[3], x[4], x[9], x[14]);
    }
    for (std::size_t i = 0; i < 16U; ++i) {
        x[i] = _mm_add_epi32(x[i], init[i]);
    }

    StoreXor4xSse2(x[0], x[1], x[2], x[3], 0U, in, out);
    StoreXor4xSse2(x[4], x[5], x[6], x[7], 16U, in, out);
    StoreXor4xSse2(x[8], x[9], x[10], x[11], 32U, in, out);
    StoreXor4xSse2(x[12], x[13], x[14], x[15], 48U, in, out);
}

#if !defined(_MSC_VER)
__attribute__((target("xsave"))) std::uint64_t ReadXcr0() noexcept {
    return _xgetbv(0);
}

[[nodiscard]] bool DetectAvx2() noexcept {
    int info1[4]{};
    int info7[4]{};
#if defined(_WIN32)
    __cpuidex(info1, 1, 0);
    __cpuidex(info7, 7, 0);
#else
    __cpuid_count(1, 0, info1[0], info1[1], info1[2], info1[3]);
    __cpuid_count(7, 0, info7[0], info7[1], info7[2], info7[3]);
#endif
    const bool has_osxsave = (static_cast<std::uint32_t>(info1[2]) & (1U << 27U)) != 0U;
    const bool has_avx = (static_cast<std::uint32_t>(info1[2]) & (1U << 28U)) != 0U;
    if (!has_osxsave || !has_avx) {
        return false;
    }
    if ((ReadXcr0() & 0x6ULL) != 0x6ULL) {
        return false;
    }
    return (static_cast<std::uint32_t>(info7[1]) & (1U << 5U)) != 0U;
}

__attribute__((target("avx2"))) inline void
QuarterRound8xAvx2(__m256i& a, __m256i& b, __m256i& c, __m256i& d, __m256i rot16,
                   __m256i rot8) noexcept {
    a = _mm256_add_epi32(a, b);
    d = _mm256_xor_si256(d, a);
    d = _mm256_shuffle_epi8(d, rot16);
    c = _mm256_add_epi32(c, d);
    b = _mm256_xor_si256(b, c);
    b = _mm256_xor_si256(_mm256_slli_epi32(b, 12), _mm256_srli_epi32(b, 20));
    a = _mm256_add_epi32(a, b);
    d = _mm256_xor_si256(d, a);
    d = _mm256_shuffle_epi8(d, rot8);
    c = _mm256_add_epi32(c, d);
    b = _mm256_xor_si256(b, c);
    b = _mm256_xor_si256(_mm256_slli_epi32(b, 7), _mm256_srli_epi32(b, 25));
}

__attribute__((target("avx2"))) inline void
StoreXorPairAvx2(std::size_t idx, std::size_t col_bytes, __m256i ks, const std::uint8_t* in,
                 std::uint8_t* out) noexcept {
    const std::size_t off0 = idx * 64U + col_bytes;
    const std::size_t off1 = (idx + 4U) * 64U + col_bytes;
    const __m128i lo = _mm256_castsi256_si128(ks);
    const __m128i hi = _mm256_extracti128_si256(ks, 1);
    _mm_storeu_si128(
        reinterpret_cast<__m128i*>(out + off0),
        _mm_xor_si128(_mm_loadu_si128(reinterpret_cast<const __m128i*>(in + off0)), lo));
    _mm_storeu_si128(
        reinterpret_cast<__m128i*>(out + off1),
        _mm_xor_si128(_mm_loadu_si128(reinterpret_cast<const __m128i*>(in + off1)), hi));
}

__attribute__((target("avx2"))) inline void
StoreXor8xAvx2(__m256i r0, __m256i r1, __m256i r2, __m256i r3, std::size_t col_bytes,
               const std::uint8_t* in, std::uint8_t* out) noexcept {
    const __m256i t0 = _mm256_unpacklo_epi32(r0, r1);
    const __m256i t1 = _mm256_unpacklo_epi32(r2, r3);
    const __m256i t2 = _mm256_unpackhi_epi32(r0, r1);
    const __m256i t3 = _mm256_unpackhi_epi32(r2, r3);

    const __m256i b0 = _mm256_unpacklo_epi64(t0, t1);
    const __m256i b1 = _mm256_unpackhi_epi64(t0, t1);
    const __m256i b2 = _mm256_unpacklo_epi64(t2, t3);
    const __m256i b3 = _mm256_unpackhi_epi64(t2, t3);

    StoreXorPairAvx2(0U, col_bytes, b0, in, out);
    StoreXorPairAvx2(1U, col_bytes, b1, in, out);
    StoreXorPairAvx2(2U, col_bytes, b2, in, out);
    StoreXorPairAvx2(3U, col_bytes, b3, in, out);
}

__attribute__((target("avx2"))) void
ChaCha20Xor8BlocksAvx2(const std::array<std::uint32_t, 16>& base, std::uint32_t counter,
                       const std::uint8_t* in, std::uint8_t* out) noexcept {
    std::array<__m256i, 16> init{};
    for (std::size_t i = 0; i < 16U; ++i) {
        init[i] = _mm256_set1_epi32(static_cast<int>(base[i]));
    }
    init[12] = _mm256_set_epi32(static_cast<int>(counter + 7U), static_cast<int>(counter + 6U),
                                static_cast<int>(counter + 5U), static_cast<int>(counter + 4U),
                                static_cast<int>(counter + 3U), static_cast<int>(counter + 2U),
                                static_cast<int>(counter + 1U), static_cast<int>(counter));

    const __m256i rot16 = _mm256_set_epi8(
        13, 12, 15, 14, 9, 8, 11, 10, 5, 4, 7, 6, 1, 0, 3, 2,
        13, 12, 15, 14, 9, 8, 11, 10, 5, 4, 7, 6, 1, 0, 3, 2);
    const __m256i rot8 = _mm256_set_epi8(
        14, 13, 12, 15, 10, 9, 8, 11, 6, 5, 4, 7, 2, 1, 0, 3,
        14, 13, 12, 15, 10, 9, 8, 11, 6, 5, 4, 7, 2, 1, 0, 3);

    auto x = init;
    for (int i = 0; i < 10; ++i) {
        QuarterRound8xAvx2(x[0], x[4], x[8], x[12], rot16, rot8);
        QuarterRound8xAvx2(x[1], x[5], x[9], x[13], rot16, rot8);
        QuarterRound8xAvx2(x[2], x[6], x[10], x[14], rot16, rot8);
        QuarterRound8xAvx2(x[3], x[7], x[11], x[15], rot16, rot8);

        QuarterRound8xAvx2(x[0], x[5], x[10], x[15], rot16, rot8);
        QuarterRound8xAvx2(x[1], x[6], x[11], x[12], rot16, rot8);
        QuarterRound8xAvx2(x[2], x[7], x[8], x[13], rot16, rot8);
        QuarterRound8xAvx2(x[3], x[4], x[9], x[14], rot16, rot8);
    }
    for (std::size_t i = 0; i < 16U; ++i) {
        x[i] = _mm256_add_epi32(x[i], init[i]);
    }

    StoreXor8xAvx2(x[0], x[1], x[2], x[3], 0U, in, out);
    StoreXor8xAvx2(x[4], x[5], x[6], x[7], 16U, in, out);
    StoreXor8xAvx2(x[8], x[9], x[10], x[11], 32U, in, out);
    StoreXor8xAvx2(x[12], x[13], x[14], x[15], 48U, in, out);
}
#endif
#elif defined(__aarch64__)
template <int R>
inline uint32x4_t Rotl32Neon(uint32x4_t v) noexcept {
    return vorrq_u32(vshlq_n_u32(v, R), vshrq_n_u32(v, 32 - R));
}

inline void QuarterRound4xNeon(uint32x4_t& a, uint32x4_t& b, uint32x4_t& c,
                               uint32x4_t& d) noexcept {
    a = vaddq_u32(a, b);
    d = veorq_u32(d, a);
    d = Rotl32Neon<16>(d);
    c = vaddq_u32(c, d);
    b = veorq_u32(b, c);
    b = Rotl32Neon<12>(b);
    a = vaddq_u32(a, b);
    d = veorq_u32(d, a);
    d = Rotl32Neon<8>(d);
    c = vaddq_u32(c, d);
    b = veorq_u32(b, c);
    b = Rotl32Neon<7>(b);
}

inline void StoreXor4xNeon(uint32x4_t r0, uint32x4_t r1, uint32x4_t r2, uint32x4_t r3,
                           std::size_t col_bytes, const std::uint8_t* in,
                           std::uint8_t* out) noexcept {
    const uint32x4_t t0 = vzip1q_u32(r0, r1);
    const uint32x4_t t1 = vzip1q_u32(r2, r3);
    const uint32x4_t t2 = vzip2q_u32(r0, r1);
    const uint32x4_t t3 = vzip2q_u32(r2, r3);

    const uint32x4_t b0 = vreinterpretq_u32_u64(
        vzip1q_u64(vreinterpretq_u64_u32(t0), vreinterpretq_u64_u32(t1)));
    const uint32x4_t b1 = vreinterpretq_u32_u64(
        vzip2q_u64(vreinterpretq_u64_u32(t0), vreinterpretq_u64_u32(t1)));
    const uint32x4_t b2 = vreinterpretq_u32_u64(
        vzip1q_u64(vreinterpretq_u64_u32(t2), vreinterpretq_u64_u32(t3)));
    const uint32x4_t b3 = vreinterpretq_u32_u64(
        vzip2q_u64(vreinterpretq_u64_u32(t2), vreinterpretq_u64_u32(t3)));

    auto xor_store = [&](std::size_t block_idx, uint32x4_t ks) {
        const std::size_t off = block_idx * 64U + col_bytes;
        const uint8x16_t src = vld1q_u8(in + off);
        vst1q_u8(out + off, veorq_u8(src, vreinterpretq_u8_u32(ks)));
    };
    xor_store(0U, b0);
    xor_store(1U, b1);
    xor_store(2U, b2);
    xor_store(3U, b3);
}

void ChaCha20Xor4BlocksNeon(const std::array<std::uint32_t, 16>& base, std::uint32_t counter,
                            const std::uint8_t* in, std::uint8_t* out) noexcept {
    std::array<uint32x4_t, 16> init{};
    for (std::size_t i = 0; i < 16U; ++i) {
        init[i] = vdupq_n_u32(base[i]);
    }
    const std::array<std::uint32_t, 4> ctrs{counter, counter + 1U, counter + 2U, counter + 3U};
    init[12] = vld1q_u32(ctrs.data());

    auto x = init;
    for (int i = 0; i < 10; ++i) {
        QuarterRound4xNeon(x[0], x[4], x[8], x[12]);
        QuarterRound4xNeon(x[1], x[5], x[9], x[13]);
        QuarterRound4xNeon(x[2], x[6], x[10], x[14]);
        QuarterRound4xNeon(x[3], x[7], x[11], x[15]);

        QuarterRound4xNeon(x[0], x[5], x[10], x[15]);
        QuarterRound4xNeon(x[1], x[6], x[11], x[12]);
        QuarterRound4xNeon(x[2], x[7], x[8], x[13]);
        QuarterRound4xNeon(x[3], x[4], x[9], x[14]);
    }
    for (std::size_t i = 0; i < 16U; ++i) {
        x[i] = vaddq_u32(x[i], init[i]);
    }

    StoreXor4xNeon(x[0], x[1], x[2], x[3], 0U, in, out);
    StoreXor4xNeon(x[4], x[5], x[6], x[7], 16U, in, out);
    StoreXor4xNeon(x[8], x[9], x[10], x[11], 32U, in, out);
    StoreXor4xNeon(x[12], x[13], x[14], x[15], 48U, in, out);
}
#endif

void ChaCha20Xor(const AeadKey& key, std::uint32_t counter, const AeadNonce& nonce,
                 std::span<const std::uint8_t> in, std::span<std::uint8_t> out) noexcept {
    std::size_t offset = 0;

#if defined(__x86_64__) || defined(_M_X64) || defined(__aarch64__)
    if (in.size() >= 256U) {
        const std::array<std::uint32_t, 16> base{
            0x61707865U,
            0x3320646eU,
            0x79622d32U,
            0x6b206574U,
            LoadLe32(key.data() + 0U),
            LoadLe32(key.data() + 4U),
            LoadLe32(key.data() + 8U),
            LoadLe32(key.data() + 12U),
            LoadLe32(key.data() + 16U),
            LoadLe32(key.data() + 20U),
            LoadLe32(key.data() + 24U),
            LoadLe32(key.data() + 28U),
            0U,
            LoadLe32(nonce.data() + 0U),
            LoadLe32(nonce.data() + 4U),
            LoadLe32(nonce.data() + 8U),
        };
        while (offset + 512U <= in.size()) {
#if (defined(__x86_64__) || defined(_M_X64)) && !defined(_MSC_VER)
            static const bool use_avx2 = DetectAvx2();
            if (use_avx2) {
                ChaCha20Xor8BlocksAvx2(base, counter, in.data() + offset, out.data() + offset);
                counter += 8U;
                offset += 512U;
                continue;
            }
#endif
            break;
        }
        while (offset + 256U <= in.size()) {
#if defined(__x86_64__) || defined(_M_X64)
            ChaCha20Xor4BlocksSse2(base, counter, in.data() + offset, out.data() + offset);
#else
            ChaCha20Xor4BlocksNeon(base, counter, in.data() + offset, out.data() + offset);
#endif
            counter += 4U;
            offset += 256U;
        }
    }
#endif

    std::array<std::uint8_t, 64> block{};
    while (offset < in.size()) {
        ChaCha20Block(key, counter++, nonce, block);
        const std::size_t n = (in.size() - offset) < 64U ? (in.size() - offset) : 64U;
        for (std::size_t i = 0; i < n; ++i) {
            out[offset + i] = static_cast<std::uint8_t>(in[offset + i] ^ block[i]);
        }
        offset += n;
    }
    SecureZero(block);
}

#if defined(__SIZEOF_INT128__)
__extension__ using Uint128 = unsigned __int128;

class Poly1305 {
public:
    explicit Poly1305(std::span<const std::uint8_t, 32> key) noexcept {
        const std::uint64_t t0 = LoadLe64(key.data() + 0U) & 0x0ffffffc0fffffffULL;
        const std::uint64_t t1 = LoadLe64(key.data() + 8U) & 0x0ffffffc0ffffffcULL;

        r_[0] = t0 & 0xfffffffffffULL;
        r_[1] = ((t0 >> 44U) | (t1 << 20U)) & 0xfffffffffffULL;
        r_[2] = (t1 >> 24U) & 0x3ffffffffffULL;

        pad_[0] = LoadLe64(key.data() + 16U);
        pad_[1] = LoadLe64(key.data() + 24U);
    }

    void Update(std::span<const std::uint8_t> data) noexcept {
        std::size_t offset = 0;
        if (buf_len_ > 0U) {
            const std::size_t take =
                (16U - buf_len_) < data.size() ? (16U - buf_len_) : data.size();
            std::memcpy(buf_.data() + buf_len_, data.data(), take);
            buf_len_ += take;
            offset += take;
            if (buf_len_ == 16U) {
                ProcessBlock(buf_.data(), false);
                buf_len_ = 0;
            }
        }
        while (offset + 16U <= data.size()) {
            ProcessBlock(data.data() + offset, false);
            offset += 16U;
        }
        const std::size_t rem = data.size() - offset;
        if (rem > 0U) {
            std::memcpy(buf_.data(), data.data() + offset, rem);
            buf_len_ = rem;
        }
    }

    void UpdateZeroPad16(std::size_t len) noexcept {
        const std::size_t rem = len % 16U;
        if (rem == 0U) {
            return;
        }
        const std::array<std::uint8_t, 16> zeros{};
        Update(std::span<const std::uint8_t>(zeros.data(), 16U - rem));
    }

    [[nodiscard]] std::array<std::uint8_t, 16> Finalize() noexcept {
        if (buf_len_ > 0U) {
            buf_[buf_len_] = 1U;
            for (std::size_t i = buf_len_ + 1U; i < 16U; ++i) {
                buf_[i] = 0U;
            }
            ProcessBlock(buf_.data(), true);
            buf_len_ = 0;
        }

        std::uint64_t h0 = h_[0];
        std::uint64_t h1 = h_[1];
        std::uint64_t h2 = h_[2];

        std::uint64_t c = h1 >> 44U;
        h1 &= 0xfffffffffffULL;
        h2 += c;
        c = h2 >> 42U;
        h2 &= 0x3ffffffffffULL;
        h0 += c * 5ULL;
        c = h0 >> 44U;
        h0 &= 0xfffffffffffULL;
        h1 += c;
        c = h1 >> 44U;
        h1 &= 0xfffffffffffULL;
        h2 += c;
        c = h2 >> 42U;
        h2 &= 0x3ffffffffffULL;
        h0 += c * 5ULL;
        c = h0 >> 44U;
        h0 &= 0xfffffffffffULL;
        h1 += c;

        std::uint64_t g0 = h0 + 5ULL;
        c = g0 >> 44U;
        g0 &= 0xfffffffffffULL;
        std::uint64_t g1 = h1 + c;
        c = g1 >> 44U;
        g1 &= 0xfffffffffffULL;
        const std::uint64_t g2 = h2 + c - (1ULL << 42U);

        std::uint64_t mask = (g2 >> 63U) - 1ULL;
        g0 &= mask;
        g1 &= mask;
        const std::uint64_t g2_sel = g2 & mask;
        mask = ~mask;
        h0 = (h0 & mask) | g0;
        h1 = (h1 & mask) | g1;
        h2 = (h2 & mask) | g2_sel;

        const std::uint64_t f0 = h0 | (h1 << 44U);
        const std::uint64_t f1 = (h1 >> 20U) | (h2 << 24U);

        const Uint128 sum0 = static_cast<Uint128>(f0) + pad_[0];
        const std::uint64_t out0 = static_cast<std::uint64_t>(sum0);
        const std::uint64_t out1 = f1 + pad_[1] + static_cast<std::uint64_t>(sum0 >> 64U);

        std::array<std::uint8_t, 16> tag{};
        StoreLe64(tag.data() + 0U, out0);
        StoreLe64(tag.data() + 8U, out1);
        return tag;
    }

private:
    void ProcessBlock(const std::uint8_t* m, bool is_final_partial) noexcept {
        const std::uint64_t lo = LoadLe64(m + 0U);
        const std::uint64_t hi = LoadLe64(m + 8U);
        const std::uint64_t hibit = is_final_partial ? 0ULL : (1ULL << 40U);

        const std::uint64_t h0 = h_[0] + (lo & 0xfffffffffffULL);
        const std::uint64_t h1 = h_[1] + (((lo >> 44U) | (hi << 20U)) & 0xfffffffffffULL);
        const std::uint64_t h2 = h_[2] + ((hi >> 24U) | hibit);

        const std::uint64_t r0 = r_[0];
        const std::uint64_t r1 = r_[1];
        const std::uint64_t r2 = r_[2];
        const std::uint64_t s1 = r1 * 20ULL;
        const std::uint64_t s2 = r2 * 20ULL;

        Uint128 d0 = static_cast<Uint128>(h0) * r0 + static_cast<Uint128>(h1) * s2 +
                     static_cast<Uint128>(h2) * s1;
        Uint128 d1 = static_cast<Uint128>(h0) * r1 + static_cast<Uint128>(h1) * r0 +
                     static_cast<Uint128>(h2) * s2;
        Uint128 d2 = static_cast<Uint128>(h0) * r2 + static_cast<Uint128>(h1) * r1 +
                     static_cast<Uint128>(h2) * r0;

        std::uint64_t c = static_cast<std::uint64_t>(d0 >> 44U);
        std::uint64_t nh0 = static_cast<std::uint64_t>(d0) & 0xfffffffffffULL;
        d1 += c;
        c = static_cast<std::uint64_t>(d1 >> 44U);
        std::uint64_t nh1 = static_cast<std::uint64_t>(d1) & 0xfffffffffffULL;
        d2 += c;
        c = static_cast<std::uint64_t>(d2 >> 42U);
        const std::uint64_t nh2 = static_cast<std::uint64_t>(d2) & 0x3ffffffffffULL;
        nh0 += c * 5ULL;
        c = nh0 >> 44U;
        nh0 &= 0xfffffffffffULL;
        nh1 += c;

        h_[0] = nh0;
        h_[1] = nh1;
        h_[2] = nh2;
    }

    std::array<std::uint64_t, 3> r_{};
    std::array<std::uint64_t, 3> h_{};
    std::array<std::uint64_t, 2> pad_{};
    std::array<std::uint8_t, 16> buf_{};
    std::size_t buf_len_{0};
};
#else
class Poly1305 {
public:
    explicit Poly1305(std::span<const std::uint8_t, 32> key) noexcept {
        // Clamp r per RFC 8439 section 2.5
        r_[0] = (LoadLe32(key.data() + 0U)) & 0x03ffffffU;
        r_[1] = (LoadLe32(key.data() + 3U) >> 2U) & 0x03ffff03U;
        r_[2] = (LoadLe32(key.data() + 6U) >> 4U) & 0x03ffc0ffU;
        r_[3] = (LoadLe32(key.data() + 9U) >> 6U) & 0x03f03fffU;
        r_[4] = (LoadLe32(key.data() + 12U) >> 8U) & 0x000fffffU;

        pad_[0] = LoadLe32(key.data() + 16U);
        pad_[1] = LoadLe32(key.data() + 20U);
        pad_[2] = LoadLe32(key.data() + 24U);
        pad_[3] = LoadLe32(key.data() + 28U);
    }

    void Update(std::span<const std::uint8_t> data) noexcept {
        std::size_t offset = 0;
        if (buf_len_ > 0U) {
            const std::size_t take =
                (16U - buf_len_) < data.size() ? (16U - buf_len_) : data.size();
            std::memcpy(buf_.data() + buf_len_, data.data(), take);
            buf_len_ += take;
            offset += take;
            if (buf_len_ == 16U) {
                ProcessBlock(buf_.data(), false);
                buf_len_ = 0;
            }
        }
        while (offset + 16U <= data.size()) {
            ProcessBlock(data.data() + offset, false);
            offset += 16U;
        }
        const std::size_t rem = data.size() - offset;
        if (rem > 0U) {
            std::memcpy(buf_.data(), data.data() + offset, rem);
            buf_len_ = rem;
        }
    }

    void UpdateZeroPad16(std::size_t len) noexcept {
        const std::size_t rem = len % 16U;
        if (rem == 0U) {
            return;
        }
        const std::array<std::uint8_t, 16> zeros{};
        Update(std::span<const std::uint8_t>(zeros.data(), 16U - rem));
    }

    [[nodiscard]] std::array<std::uint8_t, 16> Finalize() noexcept {
        if (buf_len_ > 0U) {
            buf_[buf_len_] = 1U;
            for (std::size_t i = buf_len_ + 1U; i < 16U; ++i) {
                buf_[i] = 0U;
            }
            ProcessBlock(buf_.data(), true);
            buf_len_ = 0;
        }

        // Full carry chain
        std::uint32_t h0 = h_[0];
        std::uint32_t h1 = h_[1];
        std::uint32_t h2 = h_[2];
        std::uint32_t h3 = h_[3];
        std::uint32_t h4 = h_[4];

        std::uint32_t c = h1 >> 26U;
        h1 &= 0x03ffffffU;
        h2 += c;
        c = h2 >> 26U;
        h2 &= 0x03ffffffU;
        h3 += c;
        c = h3 >> 26U;
        h3 &= 0x03ffffffU;
        h4 += c;
        c = h4 >> 26U;
        h4 &= 0x03ffffffU;
        h0 += c * 5U;
        c = h0 >> 26U;
        h0 &= 0x03ffffffU;
        h1 += c;

        // Compute h - p = h + 5 - 2^130
        std::uint32_t g0 = h0 + 5U;
        c = g0 >> 26U;
        g0 &= 0x03ffffffU;
        std::uint32_t g1 = h1 + c;
        c = g1 >> 26U;
        g1 &= 0x03ffffffU;
        std::uint32_t g2 = h2 + c;
        c = g2 >> 26U;
        g2 &= 0x03ffffffU;
        std::uint32_t g3 = h3 + c;
        c = g3 >> 26U;
        g3 &= 0x03ffffffU;
        const std::uint32_t g4 = h4 + c - (1U << 26U);

        // Select h if h < p (g4 bit 31 is 1), else g
        std::uint32_t mask = (g4 >> 31U) - 1U;
        g0 &= mask;
        g1 &= mask;
        g2 &= mask;
        g3 &= mask;
        const std::uint32_t g4_sel = g4 & mask;
        mask = ~mask;
        h0 = (h0 & mask) | g0;
        h1 = (h1 & mask) | g1;
        h2 = (h2 & mask) | g2;
        h3 = (h3 & mask) | g3;
        h4 = (h4 & mask) | g4_sel;

        // Pack h into 4x32-bit words
        h0 = (h0) | (h1 << 26U);
        h1 = (h1 >> 6U) | (h2 << 20U);
        h2 = (h2 >> 12U) | (h3 << 14U);
        h3 = (h3 >> 18U) | (h4 << 8U);

        // Add s = pad_
        std::uint64_t f = static_cast<std::uint64_t>(h0) + pad_[0];
        h0 = static_cast<std::uint32_t>(f);
        f = static_cast<std::uint64_t>(h1) + pad_[1] + (f >> 32U);
        h1 = static_cast<std::uint32_t>(f);
        f = static_cast<std::uint64_t>(h2) + pad_[2] + (f >> 32U);
        h2 = static_cast<std::uint32_t>(f);
        f = static_cast<std::uint64_t>(h3) + pad_[3] + (f >> 32U);
        h3 = static_cast<std::uint32_t>(f);

        std::array<std::uint8_t, 16> tag{};
        StoreLe32(tag.data() + 0U, h0);
        StoreLe32(tag.data() + 4U, h1);
        StoreLe32(tag.data() + 8U, h2);
        StoreLe32(tag.data() + 12U, h3);
        return tag;
    }

private:
    void ProcessBlock(const std::uint8_t* m, bool is_final_partial) noexcept {
        const std::uint32_t hibit = is_final_partial ? 0U : (1U << 24U);

        std::uint32_t h0 = h_[0] + (LoadLe32(m + 0U) & 0x03ffffffU);
        std::uint32_t h1 = h_[1] + ((LoadLe32(m + 3U) >> 2U) & 0x03ffffffU);
        std::uint32_t h2 = h_[2] + ((LoadLe32(m + 6U) >> 4U) & 0x03ffffffU);
        std::uint32_t h3 = h_[3] + ((LoadLe32(m + 9U) >> 6U) & 0x03ffffffU);
        std::uint32_t h4 = h_[4] + ((LoadLe32(m + 12U) >> 8U) | hibit);

        const std::uint32_t r0 = r_[0];
        const std::uint32_t r1 = r_[1];
        const std::uint32_t r2 = r_[2];
        const std::uint32_t r3 = r_[3];
        const std::uint32_t r4 = r_[4];

        const std::uint32_t s1 = r1 * 5U;
        const std::uint32_t s2 = r2 * 5U;
        const std::uint32_t s3 = r3 * 5U;
        const std::uint32_t s4 = r4 * 5U;

        std::uint64_t d0 = static_cast<std::uint64_t>(h0) * r0 +
                           static_cast<std::uint64_t>(h1) * s4 +
                           static_cast<std::uint64_t>(h2) * s3 +
                           static_cast<std::uint64_t>(h3) * s2 +
                           static_cast<std::uint64_t>(h4) * s1;
        std::uint64_t d1 = static_cast<std::uint64_t>(h0) * r1 +
                           static_cast<std::uint64_t>(h1) * r0 +
                           static_cast<std::uint64_t>(h2) * s4 +
                           static_cast<std::uint64_t>(h3) * s3 +
                           static_cast<std::uint64_t>(h4) * s2;
        std::uint64_t d2 = static_cast<std::uint64_t>(h0) * r2 +
                           static_cast<std::uint64_t>(h1) * r1 +
                           static_cast<std::uint64_t>(h2) * r0 +
                           static_cast<std::uint64_t>(h3) * s4 +
                           static_cast<std::uint64_t>(h4) * s3;
        std::uint64_t d3 = static_cast<std::uint64_t>(h0) * r3 +
                           static_cast<std::uint64_t>(h1) * r2 +
                           static_cast<std::uint64_t>(h2) * r1 +
                           static_cast<std::uint64_t>(h3) * r0 +
                           static_cast<std::uint64_t>(h4) * s4;
        std::uint64_t d4 = static_cast<std::uint64_t>(h0) * r4 +
                           static_cast<std::uint64_t>(h1) * r3 +
                           static_cast<std::uint64_t>(h2) * r2 +
                           static_cast<std::uint64_t>(h3) * r1 +
                           static_cast<std::uint64_t>(h4) * r0;

        std::uint32_t c = static_cast<std::uint32_t>(d0 >> 26U);
        h0 = static_cast<std::uint32_t>(d0) & 0x03ffffffU;
        d1 += c;
        c = static_cast<std::uint32_t>(d1 >> 26U);
        h1 = static_cast<std::uint32_t>(d1) & 0x03ffffffU;
        d2 += c;
        c = static_cast<std::uint32_t>(d2 >> 26U);
        h2 = static_cast<std::uint32_t>(d2) & 0x03ffffffU;
        d3 += c;
        c = static_cast<std::uint32_t>(d3 >> 26U);
        h3 = static_cast<std::uint32_t>(d3) & 0x03ffffffU;
        d4 += c;
        c = static_cast<std::uint32_t>(d4 >> 26U);
        h4 = static_cast<std::uint32_t>(d4) & 0x03ffffffU;
        h0 += c * 5U;
        c = h0 >> 26U;
        h0 &= 0x03ffffffU;
        h1 += c;

        h_[0] = h0;
        h_[1] = h1;
        h_[2] = h2;
        h_[3] = h3;
        h_[4] = h4;
    }

    std::array<std::uint32_t, 5> r_{};
    std::array<std::uint32_t, 5> h_{};
    std::array<std::uint32_t, 4> pad_{};
    std::array<std::uint8_t, 16> buf_{};
    std::size_t buf_len_{0};
};
#endif

[[nodiscard]] std::array<std::uint8_t, 16> ComputeAeadTag(const AeadKey& key,
                                                          const AeadNonce& nonce,
                                                          std::span<const std::uint8_t> ad,
                                                          std::span<const std::uint8_t> ct) {
    std::array<std::uint8_t, 64> block0{};
    ChaCha20Block(key, 0U, nonce, block0);

    std::array<std::uint8_t, 32> otk{};
    std::memcpy(otk.data(), block0.data(), 32U);
    SecureZero(block0);

    Poly1305 poly(otk);
    SecureZero(otk);

    poly.Update(ad);
    poly.UpdateZeroPad16(ad.size());
    poly.Update(ct);
    poly.UpdateZeroPad16(ct.size());

    std::array<std::uint8_t, 16> lens{};
    StoreLe64(lens.data() + 0U, static_cast<std::uint64_t>(ad.size()));
    StoreLe64(lens.data() + 8U, static_cast<std::uint64_t>(ct.size()));
    poly.Update(lens);

    return poly.Finalize();
}

} // namespace

AeadNonce NoiseNonce(std::uint64_t counter) noexcept {
    AeadNonce nonce{};
    StoreLe64(nonce.data() + 4U, counter);
    return nonce;
}

void AeadEncryptInto(const AeadKey& key, const AeadNonce& nonce,
                     std::span<const std::uint8_t> ad,
                     std::span<const std::uint8_t> plaintext,
                     std::span<std::uint8_t> out_ciphertext_and_tag) noexcept {
    if (!plaintext.empty()) {
        ChaCha20Xor(key, 1U, nonce, plaintext,
                    out_ciphertext_and_tag.subspan(0, plaintext.size()));
    }
    const auto tag =
        ComputeAeadTag(key, nonce, ad, out_ciphertext_and_tag.subspan(0, plaintext.size()));
    std::memcpy(out_ciphertext_and_tag.data() + plaintext.size(), tag.data(), kAeadTagSize);
}

Result<std::size_t> AeadDecryptInto(const AeadKey& key, const AeadNonce& nonce,
                                    std::span<const std::uint8_t> ad,
                                    std::span<const std::uint8_t> ciphertext,
                                    std::span<std::uint8_t> out_plaintext) {
    if (ciphertext.size() < kAeadTagSize) {
        return MakeError(ErrorCode::HashMismatch, "Ciphertext shorter than Poly1305 tag");
    }
    const std::size_t pt_len = ciphertext.size() - kAeadTagSize;
    if (out_plaintext.size() < pt_len) {
        return MakeError(ErrorCode::OutOfRange, "Output plaintext buffer too small");
    }
    const auto ct_body = ciphertext.subspan(0, pt_len);
    const auto provided_tag = ciphertext.subspan(pt_len, kAeadTagSize);

    const auto expected_tag = ComputeAeadTag(key, nonce, ad, ct_body);
    if (!ConstantTimeEqual(expected_tag, provided_tag)) {
        return MakeError(ErrorCode::HashMismatch, "AEAD authentication tag mismatch");
    }
    if (pt_len > 0U) {
        ChaCha20Xor(key, 1U, nonce, ct_body, out_plaintext.subspan(0, pt_len));
    }
    return pt_len;
}

std::vector<std::uint8_t> AeadEncrypt(const AeadKey& key, const AeadNonce& nonce,
                                      std::span<const std::uint8_t> ad,
                                      std::span<const std::uint8_t> plaintext) {
    std::vector<std::uint8_t> out(plaintext.size() + kAeadTagSize);
    AeadEncryptInto(key, nonce, ad, plaintext, out);
    return out;
}

Result<std::vector<std::uint8_t>> AeadDecrypt(const AeadKey& key, const AeadNonce& nonce,
                                              std::span<const std::uint8_t> ad,
                                              std::span<const std::uint8_t> ciphertext) {
    if (ciphertext.size() < kAeadTagSize) {
        return MakeError(ErrorCode::HashMismatch, "Ciphertext shorter than Poly1305 tag");
    }
    std::vector<std::uint8_t> plaintext(ciphertext.size() - kAeadTagSize);
    auto res = AeadDecryptInto(key, nonce, ad, ciphertext, plaintext);
    if (!res) {
        return std::unexpected(res.error());
    }
    return plaintext;
}

} // namespace pigeon

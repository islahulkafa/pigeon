#include "crypto/x25519.hpp"

#include "crypto/random.hpp"
#include "crypto/sha256.hpp"

#include <array>
#include <cstdint>

namespace pigeon {

namespace {

using Fe = std::array<std::int64_t, 16>;

void Carry25519(Fe& o) noexcept {
    for (std::size_t i = 0; i < 16U; ++i) {
        o[i] += (1LL << 16);
        const std::int64_t c = o[i] >> 16;
        if (i < 15U) {
            o[i + 1U] += c - 1LL;
        } else {
            o[0] += (c - 1LL) * 38LL;
        }
        o[i] -= c << 16;
    }
}

void Sel25519(Fe& p, Fe& q, std::int64_t b) noexcept {
    const std::int64_t c = ~(b - 1LL);
    for (std::size_t i = 0; i < 16U; ++i) {
        const std::int64_t t = c & (p[i] ^ q[i]);
        p[i] ^= t;
        q[i] ^= t;
    }
}

void Unpack25519(Fe& o, const X25519Key& n) noexcept {
    for (std::size_t i = 0; i < 16U; ++i) {
        o[i] = static_cast<std::int64_t>(n[2U * i]) +
               (static_cast<std::int64_t>(n[(2U * i) + 1U]) << 8);
    }
    o[15] &= 0x7fffLL;
}

void Pack25519(X25519Key& o, const Fe& n) noexcept {
    Fe t = n;
    Carry25519(t);
    Carry25519(t);
    Carry25519(t);

    Fe m{};
    for (int j = 0; j < 2; ++j) {
        m[0] = t[0] - 0xffedLL;
        for (std::size_t i = 1U; i < 15U; ++i) {
            m[i] = t[i] - 0xffffLL - ((m[i - 1U] >> 16) & 1LL);
            m[i - 1U] &= 0xffffLL;
        }
        m[15] = t[15] - 0x7fffLL - ((m[14] >> 16) & 1LL);
        const std::int64_t b = (m[15] >> 16) & 1LL;
        m[14] &= 0xffffLL;
        Sel25519(t, m, 1LL - b);
    }

    for (std::size_t i = 0; i < 16U; ++i) {
        o[2U * i] = static_cast<std::uint8_t>(t[i] & 0xffLL);
        o[(2U * i) + 1U] = static_cast<std::uint8_t>((t[i] >> 8) & 0xffLL);
    }
}

void FeAdd(Fe& o, const Fe& a, const Fe& b) noexcept {
    for (std::size_t i = 0; i < 16U; ++i) {
        o[i] = a[i] + b[i];
    }
}

void FeSub(Fe& o, const Fe& a, const Fe& b) noexcept {
    for (std::size_t i = 0; i < 16U; ++i) {
        o[i] = a[i] - b[i];
    }
}

void FeMul(Fe& o, const Fe& a, const Fe& b) noexcept {
    std::array<std::int64_t, 31> t{};
    for (std::size_t i = 0; i < 16U; ++i) {
        for (std::size_t j = 0; j < 16U; ++j) {
            t[i + j] += a[i] * b[j];
        }
    }
    for (std::size_t i = 0; i < 15U; ++i) {
        t[i] += 38LL * t[i + 16U];
    }
    for (std::size_t i = 0; i < 16U; ++i) {
        o[i] = t[i];
    }
    Carry25519(o);
    Carry25519(o);
}

void FeSq(Fe& o, const Fe& a) noexcept { FeMul(o, a, a); }

void FeInv(Fe& o, const Fe& i) noexcept {
    Fe c = i;
    for (int a = 253; a >= 0; --a) {
        FeSq(c, c);
        if (a != 2 && a != 4) {
            FeMul(c, c, i);
        }
    }
    o = c;
}

} // namespace

X25519Key X25519(const X25519Key& scalar, const X25519Key& point) noexcept {
    X25519Key z = scalar;
    z[0] &= 248U;
    z[31] &= 127U;
    z[31] |= 64U;

    Fe x{};
    Unpack25519(x, point);

    Fe a{};
    Fe b = x;
    Fe c{};
    Fe d{};
    a[0] = 1;
    d[0] = 1;

    constexpr Fe kA24 = {0xdb41, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    static_assert((0xdb41 + (1 << 16)) == 121665);

    Fe e{};
    Fe f{};
    for (int i = 254; i >= 0; --i) {
        const std::int64_t r = (z[static_cast<std::size_t>(i) >> 3U] >> (i & 7)) & 1;
        Sel25519(a, b, r);
        Sel25519(c, d, r);

        FeAdd(e, a, c);
        FeSub(a, a, c);
        FeAdd(c, b, d);
        FeSub(b, b, d);
        FeSq(d, e);
        FeSq(f, a);
        FeMul(a, c, a);
        FeMul(c, b, e);
        FeAdd(e, a, c);
        FeSub(a, a, c);
        FeSq(b, a);
        FeSub(c, d, f);
        FeMul(a, c, kA24);
        FeAdd(a, a, d);
        FeMul(c, c, a);
        FeMul(a, d, f);
        FeMul(d, b, x);
        FeSq(b, e);

        Sel25519(a, b, r);
        Sel25519(c, d, r);
    }

    Fe inv_c{};
    FeInv(inv_c, c);
    Fe res{};
    FeMul(res, a, inv_c);

    X25519Key out{};
    Pack25519(out, res);
    SecureZero(z);
    return out;
}

X25519Key X25519PublicKey(const X25519Key& private_key) noexcept {
    X25519Key basepoint{};
    basepoint[0] = 9U;
    return X25519(private_key, basepoint);
}

bool IsAllZeroKey(const X25519Key& key) noexcept {
    std::uint8_t acc = 0;
    for (const std::uint8_t b : key) {
        acc |= b;
    }
    return acc == 0U;
}

Result<X25519Keypair> GenerateX25519Keypair() {
    X25519Keypair kp{};
    if (auto res = FillRandom(kp.private_key); !res) {
        return std::unexpected(res.error());
    }
    kp.private_key[0] &= 248U;
    kp.private_key[31] &= 127U;
    kp.private_key[31] |= 64U;
    kp.public_key = X25519PublicKey(kp.private_key);
    return kp;
}

} // namespace pigeon

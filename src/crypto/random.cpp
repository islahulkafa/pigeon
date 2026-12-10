#include "crypto/random.hpp"

#include <format>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <bcrypt.h>
#elif defined(__ANDROID__)
#include <cstdlib>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/random.h>
#include <unistd.h>
#endif

namespace pigeon {

Result<void> FillRandom(std::span<std::uint8_t> out) {
    if (out.empty()) {
        return {};
    }
#ifdef _WIN32
    const NTSTATUS status =
        BCryptGenRandom(nullptr, out.data(), static_cast<ULONG>(out.size()),
                        BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    if (status != 0) {
        return MakeError(ErrorCode::CryptoError,
                         std::format("BCryptGenRandom failed (0x{:08x})",
                                     static_cast<std::uint32_t>(status)));
    }
    return {};
#elif defined(__ANDROID__)
    arc4random_buf(out.data(), out.size());
    return {};
#else
    std::size_t filled = 0;
    while (filled < out.size()) {
        const ssize_t n = ::getrandom(out.data() + filled, out.size() - filled, 0);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            if (errno == ENOSYS) {
                const int fd = ::open("/dev/urandom", O_RDONLY | O_CLOEXEC);
                if (fd < 0) {
                    return MakeError(ErrorCode::CryptoError, "Failed to open /dev/urandom");
                }
                while (filled < out.size()) {
                    const ssize_t r = ::read(fd, out.data() + filled, out.size() - filled);
                    if (r <= 0) {
                        if (r < 0 && errno == EINTR) {
                            continue;
                        }
                        ::close(fd);
                        return MakeError(ErrorCode::CryptoError, "Failed to read /dev/urandom");
                    }
                    filled += static_cast<std::size_t>(r);
                }
                ::close(fd);
                return {};
            }
            return MakeError(ErrorCode::CryptoError,
                             std::format("getrandom failed (errno {})", errno));
        }
        filled += static_cast<std::size_t>(n);
    }
    return {};
#endif
}

} // namespace pigeon

#include "platform/file.hpp"

#include <cerrno>
#include <fcntl.h>
#include <format>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace pigeon {

NativeFile::~NativeFile() noexcept { Close(); }

NativeFile::NativeFile(NativeFile&& other) noexcept : fd_(std::exchange(other.fd_, -1)) {}

NativeFile& NativeFile::operator=(NativeFile&& other) noexcept {
    if (this != &other) {
        Close();
        fd_ = std::exchange(other.fd_, -1);
    }
    return *this;
}

bool NativeFile::IsValid() const noexcept { return fd_ >= 0; }

void NativeFile::Close() noexcept {
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
}

Result<NativeFile> NativeFile::FromOwnedFd(int fd) {
    if (fd < 0) {
        return MakeError(ErrorCode::InvalidArgument, "Invalid file descriptor");
    }
    return NativeFile(fd);
}

Result<NativeFile> NativeFile::OpenReadWrite(const std::filesystem::path& path,
                                             bool create_parents) {
    if (create_parents && path.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
        if (ec) {
            return MakeError(ErrorCode::IoError,
                             std::format("Failed to create parent directories: {}", ec.message()));
        }
    }
    const int fd = ::open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0) {
        return MakeError(ErrorCode::IoError, std::format("open(RW) failed (errno {})", errno));
    }
    return NativeFile(fd);
}

Result<NativeFile> NativeFile::CreateTruncated(const std::filesystem::path& path,
                                               bool create_parents) {
    if (create_parents && path.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
        if (ec) {
            return MakeError(ErrorCode::IoError,
                             std::format("Failed to create parent directories: {}", ec.message()));
        }
    }
    const int fd = ::open(path.c_str(), O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) {
        return MakeError(ErrorCode::IoError, std::format("open(TRUNC) failed (errno {})", errno));
    }
    return NativeFile(fd);
}

Result<NativeFile> NativeFile::OpenReadOnly(const std::filesystem::path& path) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return MakeError(ErrorCode::NotFound, std::format("open(RO) failed (errno {})", errno));
    }
    return NativeFile(fd);
}

Result<void> NativeFile::EnableSparse() { return {}; }

Result<void> NativeFile::SetLength(std::uint64_t size) {
    if (::ftruncate(fd_, static_cast<off_t>(size)) < 0) {
        return MakeError(ErrorCode::IoError, std::format("ftruncate failed (errno {})", errno));
    }
    return {};
}

Result<std::uint64_t> NativeFile::Size() const {
    struct stat st{};
    if (::fstat(fd_, &st) < 0) {
        return MakeError(ErrorCode::IoError, std::format("fstat failed (errno {})", errno));
    }
    return static_cast<std::uint64_t>(st.st_size);
}

Result<std::size_t> NativeFile::ReadAt(std::uint64_t offset, std::span<std::byte> out) const {
    if (out.empty()) {
        return std::size_t{0};
    }
    const ssize_t n = ::pread(fd_, out.data(), out.size(), static_cast<off_t>(offset));
    if (n < 0) {
        return MakeError(ErrorCode::IoError, std::format("pread failed (errno {})", errno));
    }
    return static_cast<std::size_t>(n);
}

Result<std::size_t> NativeFile::WriteAt(std::uint64_t offset, std::span<const std::byte> data) {
    if (data.empty()) {
        return std::size_t{0};
    }
    const ssize_t n = ::pwrite(fd_, data.data(), data.size(), static_cast<off_t>(offset));
    if (n < 0) {
        return MakeError(ErrorCode::IoError, std::format("pwrite failed (errno {})", errno));
    }
    return static_cast<std::size_t>(n);
}

Result<void> NativeFile::Flush() {
    if (::fsync(fd_) < 0) {
        if (errno == EINVAL || errno == EROFS) {
            return {};
        }
        return MakeError(ErrorCode::IoError, std::format("fsync failed (errno {})", errno));
    }
    return {};
}

} // namespace pigeon

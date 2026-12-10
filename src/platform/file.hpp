#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>

#include "core/result.hpp"

namespace pigeon {

class NativeFile {
public:
    NativeFile() noexcept = default;
    ~NativeFile() noexcept;

    NativeFile(const NativeFile&) = delete;
    NativeFile& operator=(const NativeFile&) = delete;
    NativeFile(NativeFile&& other) noexcept;
    NativeFile& operator=(NativeFile&& other) noexcept;

    [[nodiscard]] static Result<NativeFile> OpenReadWrite(const std::filesystem::path& path,
                                                          bool create_parents = true);
    [[nodiscard]] static Result<NativeFile> CreateTruncated(const std::filesystem::path& path,
                                                            bool create_parents = true);
    [[nodiscard]] static Result<NativeFile> OpenReadOnly(const std::filesystem::path& path);
#ifndef _WIN32
    [[nodiscard]] static Result<NativeFile> FromOwnedFd(int fd);
#endif

    [[nodiscard]] bool IsValid() const noexcept;
    void Close() noexcept;

    [[nodiscard]] Result<void> EnableSparse();
    [[nodiscard]] Result<void> SetLength(std::uint64_t size);
    [[nodiscard]] Result<std::uint64_t> Size() const;
    [[nodiscard]] Result<std::size_t> ReadAt(std::uint64_t offset, std::span<std::byte> out) const;
    [[nodiscard]] Result<std::size_t> WriteAt(std::uint64_t offset,
                                              std::span<const std::byte> data);
    [[nodiscard]] Result<void> Flush();

private:
#ifdef _WIN32
    explicit NativeFile(void* handle) noexcept : handle_(handle) {}
    void* handle_{nullptr};
#else
    explicit NativeFile(int fd) noexcept : fd_(fd) {}
    int fd_{-1};
#endif
};

} // namespace pigeon

#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>

#include "core/result.hpp"
#include "platform/file.hpp"

namespace pigeon {

class FileSource {
public:
    virtual ~FileSource() = default;
    [[nodiscard]] virtual std::uint64_t Size() const noexcept = 0;
    [[nodiscard]] virtual Result<std::size_t> Read(std::uint64_t offset,
                                                   std::span<std::byte> out) = 0;
};

class PathFileSource final : public FileSource {
public:
    [[nodiscard]] static Result<PathFileSource> Open(const std::filesystem::path& path);

    [[nodiscard]] std::uint64_t Size() const noexcept override { return size_; }
    [[nodiscard]] Result<std::size_t> Read(std::uint64_t offset,
                                           std::span<std::byte> out) override;

private:
    PathFileSource(NativeFile file, std::uint64_t size) noexcept
        : file_(std::move(file)), size_(size) {}

    NativeFile file_;
    std::uint64_t size_{0};
};

#ifndef _WIN32
class FdFileSource final : public FileSource {
public:
    [[nodiscard]] static Result<FdFileSource> FromOwnedFd(int fd, std::uint64_t known_size);

    [[nodiscard]] std::uint64_t Size() const noexcept override { return size_; }
    [[nodiscard]] Result<std::size_t> Read(std::uint64_t offset,
                                           std::span<std::byte> out) override;

private:
    FdFileSource(NativeFile file, std::uint64_t size) noexcept
        : file_(std::move(file)), size_(size) {}

    NativeFile file_;
    std::uint64_t size_{0};
};
#endif

} // namespace pigeon

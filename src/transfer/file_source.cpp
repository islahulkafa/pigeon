#include "transfer/file_source.hpp"

namespace pigeon {

Result<PathFileSource> PathFileSource::Open(const std::filesystem::path& path) {
    auto file = NativeFile::OpenReadOnly(path);
    if (!file) {
        return std::unexpected(file.error());
    }
    auto sz = file->Size();
    if (!sz) {
        return std::unexpected(sz.error());
    }
    return PathFileSource(std::move(*file), *sz);
}

Result<std::size_t> PathFileSource::Read(std::uint64_t offset, std::span<std::byte> out) {
    return file_.ReadAt(offset, out);
}

#ifndef _WIN32
Result<FdFileSource> FdFileSource::FromOwnedFd(int fd, std::uint64_t known_size) {
    auto file = NativeFile::FromOwnedFd(fd);
    if (!file) {
        return std::unexpected(file.error());
    }
    std::uint64_t sz = known_size;
    if (sz == 0U) {
        if (auto probed = file->Size(); probed.has_value()) {
            sz = *probed;
        }
    }
    return FdFileSource(std::move(*file), sz);
}

Result<std::size_t> FdFileSource::Read(std::uint64_t offset, std::span<std::byte> out) {
    return file_.ReadAt(offset, out);
}
#endif

} // namespace pigeon

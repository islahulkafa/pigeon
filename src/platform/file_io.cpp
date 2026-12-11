#include "platform/file_io.hpp"

#include <algorithm>
#include <format>
#include <system_error>

#ifndef _WIN32
#include <sys/stat.h>
#endif

#include "platform/file.hpp"

namespace pigeon {

Result<std::vector<std::byte>> ReadWholeFile(const std::filesystem::path& path,
                                             std::size_t max_bytes) {
    auto file = NativeFile::OpenReadOnly(path);
    if (!file) {
        return std::unexpected(file.error());
    }
    auto size_res = file->Size();
    if (!size_res) {
        return std::unexpected(size_res.error());
    }
    if (*size_res > max_bytes) {
        return MakeError(ErrorCode::OutOfRange, "File exceeds maximum allowed size");
    }

    const auto total = static_cast<std::size_t>(*size_res);
    std::vector<std::byte> buf(total);
    std::size_t offset = 0;
    while (offset < total) {
        auto chunk = file->ReadAt(
            offset, std::span<std::byte>(buf.data() + offset, total - offset));
        if (!chunk) {
            return std::unexpected(chunk.error());
        }
        if (*chunk == 0) {
            buf.resize(offset);
            break;
        }
        offset += *chunk;
    }
    return buf;
}

Result<void> AtomicWriteFile(const std::filesystem::path& path,
                             std::span<const std::byte> data, bool restrict_permissions) {
    std::filesystem::path tmp_path = path;
    tmp_path += ".tmp";

    auto file = NativeFile::CreateTruncated(tmp_path);
    if (!file) {
        return std::unexpected(file.error());
    }

    std::size_t offset = 0;
    while (offset < data.size()) {
        auto written = file->WriteAt(
            offset, std::span<const std::byte>(data.data() + offset, data.size() - offset));
        if (!written) {
            file->Close();
            std::error_code ec;
            std::filesystem::remove(tmp_path, ec);
            return std::unexpected(written.error());
        }
        if (*written == 0) {
            file->Close();
            std::error_code ec;
            std::filesystem::remove(tmp_path, ec);
            return MakeError(ErrorCode::IoError, "AtomicWriteFile wrote zero bytes");
        }
        offset += *written;
    }

    if (auto fl = file->Flush(); !fl) {
        file->Close();
        std::error_code ec;
        std::filesystem::remove(tmp_path, ec);
        return std::unexpected(fl.error());
    }
    file->Close();

#ifndef _WIN32
    if (restrict_permissions) {
        (void)::chmod(tmp_path.c_str(), 0600);
    }
#else
    (void)restrict_permissions;
#endif

    std::error_code ec;
    std::filesystem::rename(tmp_path, path, ec);
    if (ec) {
        std::filesystem::remove(path, ec);
        ec.clear();
        std::filesystem::rename(tmp_path, path, ec);
    }
    if (ec) {
        std::error_code rm_ec;
        std::filesystem::remove(tmp_path, rm_ec);
        return MakeError(ErrorCode::IoError,
                         std::format("AtomicWriteFile rename failed: {}", ec.message()));
    }
    return {};
}

} // namespace pigeon

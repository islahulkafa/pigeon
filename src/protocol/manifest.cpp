#include "protocol/manifest.hpp"

#include "protocol/path_sanitizer.hpp"

#include <algorithm>
#include <format>

namespace pigeon {

namespace {

[[nodiscard]] std::string PathToUtf8ForwardSlash(const std::filesystem::path& p) {
    const auto u8 = p.generic_u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

} // namespace

Result<BuiltManifest> BuildManifestFromPaths(std::span<const std::filesystem::path> input_paths,
                                             std::string sender_name) {
    if (input_paths.empty()) {
        return MakeError(ErrorCode::InvalidArgument, "No paths provided for manifest");
    }

    BuiltManifest built;
    built.manifest.sender_name = std::move(sender_name);

    std::error_code ec;
    for (const auto& raw_path : input_paths) {
        if (!std::filesystem::exists(raw_path, ec)) {
            return MakeError(ErrorCode::NotFound,
                             std::format("Path not found: {}", PathToUtf8ForwardSlash(raw_path)));
        }

        const auto base_name = raw_path.filename();
        if (base_name.empty()) {
            return MakeError(ErrorCode::InvalidArgument, "Input path has no filename");
        }

        if (std::filesystem::is_regular_file(raw_path, ec)) {
            const auto sz = std::filesystem::file_size(raw_path, ec);
            if (ec) {
                return MakeError(ErrorCode::IoError,
                                 std::format("file_size failed: {}", ec.message()));
            }
            const std::string rel = PathToUtf8ForwardSlash(base_name);
            if (auto check = SanitizeRelativePath(rel); !check) {
                return std::unexpected(check.error());
            }
            if (built.manifest.entries.size() >= kMaxManifestEntries) {
                return MakeError(ErrorCode::OutOfRange, "Manifest exceeds 100000 entries");
            }
            built.manifest.entries.push_back(
                ManifestEntry{.relative_path = rel, .size = sz, .is_dir = false});
            built.file_paths.push_back(raw_path);
        } else if (std::filesystem::is_directory(raw_path, ec)) {
            const std::string root_rel = PathToUtf8ForwardSlash(base_name);
            if (auto check = SanitizeRelativePath(root_rel); !check) {
                return std::unexpected(check.error());
            }
            if (built.manifest.entries.size() >= kMaxManifestEntries) {
                return MakeError(ErrorCode::OutOfRange, "Manifest exceeds 100000 entries");
            }
            built.manifest.entries.push_back(
                ManifestEntry{.relative_path = root_rel, .size = 0, .is_dir = true});

            std::vector<std::filesystem::path> children;
            for (const auto& entry : std::filesystem::recursive_directory_iterator(
                     raw_path, std::filesystem::directory_options::skip_permission_denied, ec)) {
                children.push_back(entry.path());
            }
            if (ec) {
                return MakeError(ErrorCode::IoError,
                                 std::format("Directory walk failed: {}", ec.message()));
            }
            std::ranges::sort(children);

            for (const auto& child : children) {
                if (built.manifest.entries.size() >= kMaxManifestEntries) {
                    return MakeError(ErrorCode::OutOfRange, "Manifest exceeds 100000 entries");
                }
                const auto rel_sub = std::filesystem::relative(child, raw_path, ec);
                if (ec) {
                    continue;
                }
                const auto full_rel = base_name / rel_sub;
                const std::string rel_str = PathToUtf8ForwardSlash(full_rel);
                if (auto check = SanitizeRelativePath(rel_str); !check) {
                    return std::unexpected(check.error());
                }
                if (std::filesystem::is_directory(child, ec)) {
                    built.manifest.entries.push_back(
                        ManifestEntry{.relative_path = rel_str, .size = 0, .is_dir = true});
                } else if (std::filesystem::is_regular_file(child, ec)) {
                    const auto sz = std::filesystem::file_size(child, ec);
                    if (ec) {
                        return MakeError(ErrorCode::IoError,
                                         std::format("file_size failed: {}", ec.message()));
                    }
                    built.manifest.entries.push_back(
                        ManifestEntry{.relative_path = rel_str, .size = sz, .is_dir = false});
                    built.file_paths.push_back(child);
                }
            }
        } else {
            return MakeError(ErrorCode::InvalidArgument, "Unsupported filesystem entry type");
        }
    }

    if (built.manifest.entries.empty()) {
        return MakeError(ErrorCode::InvalidArgument, "Manifest contains no entries");
    }
    return built;
}

} // namespace pigeon

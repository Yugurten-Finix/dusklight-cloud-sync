#include "backup.hpp"

#include "file_io.hpp"
#include "paths.hpp"

#include "mods/svc/log.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <system_error>

namespace cloud_sync {
namespace {

/* Each save gets its own backup folder so prefix matching can never cross saves. */
std::filesystem::path backup_folder(const std::string& save_filename) {
    return environment().backups_dir() / path_from_utf8(save_filename);
}

} // namespace

BackupResult create_backup(const std::filesystem::path& source, const std::string& expected_sha256,
    uint64_t expected_size) {
    BackupResult result;

    const auto& env = environment();
    if (!env.ready()) {
        result.error = "the mod data folder is unavailable";
        return result;
    }

    const std::string save_filename = path_to_utf8(source.filename());
    const auto folder = backup_folder(save_filename);

    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    if (ec) {
        result.error =
            fmt::format("cannot create '{}': {}", path_to_utf8(folder), ec.message());
        return result;
    }

    /* Hash while copying first: the final name embeds the digest of what was actually written. */
    const std::string timestamp = utc_timestamp();
    const std::filesystem::path temporary = folder / path_from_utf8(timestamp + ".partial");

    Sha256Digest digest{};
    uint64_t size = 0;
    std::string error;
    if (!copy_file_hashed(source, temporary, digest, size, &error)) {
        result.error = std::move(error);
        return result;
    }

    const std::string actual_sha256 = to_hex(digest);
    if (size != expected_size || (!expected_sha256.empty() && actual_sha256 != expected_sha256)) {
        std::filesystem::remove(temporary, ec);
        result.error = fmt::format(
            "backup of '{}' did not match: expected {} bytes / {}, copied {} bytes / {}",
            save_filename, expected_size, expected_sha256, size, actual_sha256);
        return result;
    }

    const auto target = folder / path_from_utf8(
                                       fmt::format("{}.{}.gci", timestamp, actual_sha256.substr(0, 8)));
    if (std::filesystem::exists(target, ec) && !ec) {
        /* Same content already backed up in this second. */
        std::filesystem::remove(temporary, ec);
        result.ok = true;
        result.path = target;
        return result;
    }

    std::filesystem::rename(temporary, target, ec);
    if (ec) {
        std::filesystem::remove(temporary, ec);
        result.error = fmt::format("cannot rename '{}': {}", path_to_utf8(target), ec.message());
        return result;
    }

    result.ok = true;
    result.created = true;
    result.path = target;
    mods::log::info("backed up {} to {}", save_filename, path_to_utf8(target));
    return result;
}

std::vector<BackupEntry> list_backups(const std::string& save_filename) {
    std::vector<BackupEntry> backups;
    if (!environment().ready()) {
        return backups;
    }

    const auto folder = backup_folder(save_filename);

    std::error_code ec;
    std::filesystem::directory_iterator iterator(folder, ec);
    if (ec) {
        return backups;
    }

    const std::filesystem::directory_iterator end;
    for (; iterator != end; iterator.increment(ec)) {
        if (ec) {
            break;
        }
        const std::string filename = path_to_utf8(iterator->path().filename());
        if (!filename.ends_with(".gci")) {
            continue;
        }
        const auto size = std::filesystem::file_size(iterator->path(), ec);
        if (ec) {
            ec.clear();
            continue;
        }
        backups.push_back({iterator->path(), size});
    }

    std::sort(backups.begin(), backups.end(), [](const BackupEntry& left, const BackupEntry& right) {
        return left.path.filename() < right.path.filename();
    });
    return backups;
}

bool prune_backups(const std::string& save_filename, size_t keep, std::string* error) {
    const auto backups = list_backups(save_filename);
    if (backups.size() <= keep) {
        return true;
    }

    std::error_code ec;
    for (size_t i = 0; i < backups.size() - keep; ++i) {
        std::filesystem::remove(backups[i].path, ec);
        if (ec) {
            if (error != nullptr) {
                *error = fmt::format(
                    "cannot remove '{}': {}", path_to_utf8(backups[i].path), ec.message());
            }
            return false;
        }
    }
    return true;
}

} // namespace cloud_sync

#pragma once

#include "sha256.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace cloud_sync {

inline constexpr size_t kBackupsToKeep = 20;

struct BackupEntry {
    std::filesystem::path path;
    uint64_t size = 0;
};

struct BackupResult {
    bool ok = false;
    bool created = false; /* false when an identical backup already existed */
    std::filesystem::path path;
    std::string error;
};

/*
 * Copies a save into <data_dir>/backups/<name>.<timestamp>.<sha8>.gci, hashing while copying and
 * checking the result against the expected digest. Never writes into the card folder.
 */
BackupResult create_backup(const std::filesystem::path& source, const std::string& expected_sha256,
    uint64_t expected_size);

/* Backups for one save file name, oldest first (names embed a sortable timestamp). */
std::vector<BackupEntry> list_backups(const std::string& save_filename);

/* Deletes the oldest backups beyond `keep`. */
bool prune_backups(const std::string& save_filename, size_t keep, std::string* error);

} // namespace cloud_sync

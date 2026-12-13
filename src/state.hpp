#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>

namespace cloud_sync {

inline constexpr int64_t kSyncStateVersion = 1;

struct SyncStateEntry {
    /* Digest that both sides agreed on after the last successful push or pull. */
    std::string sha256;
    std::string synced_at;
};

/*
 * sync_state.json lives in HostService::data_dir() and remembers the last digest this device
 * synchronised for each save. Together with the local and remote digests it forms the three-way
 * comparison that distinguishes "local changed" from "remote changed" from "both changed".
 */
struct SyncState {
    int64_t version = kSyncStateVersion;
    std::map<std::string, SyncStateEntry, std::less<>> files;

    const SyncStateEntry* find(std::string_view file) const;
    void set(std::string file, std::string sha256, std::string timestamp);
    void erase(std::string_view file);

    std::string dump() const;

    /* A missing file loads as empty state; unreadable or invalid state is an error. */
    bool load(const std::filesystem::path& path, std::string* error);
    bool save(const std::filesystem::path& path, std::string* error) const;

    static bool parse(std::string_view text, SyncState& out, std::string* error);
};

} // namespace cloud_sync

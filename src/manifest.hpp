#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace cloud_sync {

inline constexpr const char* kManifestFilename = "manifest.json";
inline constexpr const char* kSavesFolder = "saves/";
inline constexpr int64_t kManifestVersion = 1;

struct ManifestEntry {
    std::string file;
    std::string game;
    uint64_t size = 0;
    std::string sha256;
    std::string updated_at;
};

/*
 * manifest.json describes every save the repository owns:
 *   {"version":1,"saves":[{"file":"01-GZ2P-gczelda2.gci","game":"GZ2P",...}]}
 *
 * The save blob is uploaded first and this manifest second, so a reader never sees a digest for
 * content that is not there yet.
 */
struct Manifest {
    int64_t version = kManifestVersion;
    std::vector<ManifestEntry> saves;

    const ManifestEntry* find(std::string_view file) const;
    ManifestEntry* find(std::string_view file);
    void upsert(ManifestEntry entry);
    bool empty() const { return saves.empty(); }

    /* Deterministic (sorted by file name) compact JSON. */
    std::string dump() const;

    static bool parse(std::string_view text, Manifest& out, std::string* error);
};

std::string save_repo_path(std::string_view filename);

/* 64 hexadecimal characters. */
bool is_sha256_hex(std::string_view value);

/* A single .gci file name with no separators, usable as saves/<name> and inside the card folder. */
bool is_safe_save_filename(std::string_view filename);

} // namespace cloud_sync

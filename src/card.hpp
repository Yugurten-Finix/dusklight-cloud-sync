#pragma once

#include "paths.hpp"
#include "sha256.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace cloud_sync {

inline constexpr size_t kGciHeaderSize = 0x40;
inline constexpr uint32_t kGciBlockSize = 0x2000;
inline constexpr size_t kGciMaxSaveNameBytes = 32;
inline constexpr size_t kGciMaxFiles = 127;

struct GciHeader {
    std::string game;      /* 4 characters, e.g. "GZ2E" */
    std::string maker;     /* 2 characters, e.g. "01" */
    std::string save_name; /* NUL-terminated name inside the header, e.g. "gczelda2" */
    uint16_t first_block = 0;
    uint16_t block_count = 0;
};

/* Parses the 0x40-byte GCI file header (big-endian fields). */
bool parse_gci_header(const uint8_t* data, size_t size, GciHeader& out);

/* "<maker>-<game>-<save_name>.gci", sanitising characters Aurora replaces. */
std::string gci_filename(
    std::string_view maker, std::string_view game, std::string_view save_name);

/* Mirrors Aurora's canonical-name check, which the card loader applies to every .gci file. */
bool is_gci_filename(std::string_view name);

struct CardSave {
    std::filesystem::path path;
    std::string filename;
    std::string save_name;
    std::string game;
    uint64_t size = 0;
    Sha256Digest digest{};
    bool hashed = false;

    std::string sha256() const;
};

struct IgnoredGci {
    std::string filename;
    std::string reason;
};

struct CardScan {
    std::filesystem::path folder;
    bool folder_exists = false;
    std::string error;

    /* Saves that match the selected region's game id. */
    std::vector<CardSave> saves;
    /* Twilight Princess saves for another region, useful when the region setting is wrong. */
    std::vector<CardSave> other_region_saves;
    /* .gci files the card loader would ignore, with the reason. */
    std::vector<IgnoredGci> ignored;

    bool hashed = false;
};

/*
 * Enumerates `folder` exactly like the game does: canonical .gci names, header identity matching
 * the name, and a size that matches the header's block count. With `hash_files` every accepted
 * save is also read through SHA-256.
 */
CardScan scan_card_folder(
    const std::filesystem::path& folder, std::string_view game_id, bool hash_files);

struct CardReport {
    CardLocation location;
    CardScan scan;
    std::string game_id;
    /* Extra diagnosis, e.g. "found saves in the USA folder". */
    std::string hint;

    bool available() const;
    std::string problem() const;
};

/* Resolves the card folder from the current settings and scans it. */
CardReport scan_configured_card(bool hash_files);

} // namespace cloud_sync

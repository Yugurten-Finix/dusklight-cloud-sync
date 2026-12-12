#pragma once

#include "sha256.hpp"

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cloud_sync {

/* Config strings are UTF-8; these convert without going through the locale. */
std::filesystem::path path_from_utf8(std::string_view text);
std::string path_to_utf8(const std::filesystem::path& path);

bool read_file(const std::filesystem::path& path, std::vector<uint8_t>& out, std::string* error);

/* Writes through a temporary file in the same directory and renames it into place. */
bool write_file_atomic(
    const std::filesystem::path& path, std::span<const uint8_t> data, std::string* error);

/* Streams the file through SHA-256; `size` receives the byte count that was hashed. */
bool hash_file(
    const std::filesystem::path& path, Sha256Digest& digest, uint64_t& size, std::string* error);

/* Copies `source` to `target`, hashing while copying. Fails if the source cannot be read or the
 * copy cannot be written and flushed. */
bool copy_file_hashed(const std::filesystem::path& source, const std::filesystem::path& target,
    Sha256Digest& digest, uint64_t& size, std::string* error);

/* "20261212T183000Z": sortable and safe in file names. */
std::string utc_timestamp();

} // namespace cloud_sync

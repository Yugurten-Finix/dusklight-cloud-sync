#include "file_io.hpp"

#include <fmt/format.h>

#include <array>
#include <chrono>
#include <ctime>
#include <fstream>
#include <iterator>
#include <system_error>

namespace cloud_sync {
namespace {

constexpr size_t kCopyChunkBytes = 64 * 1024;

void set_error(std::string* error, std::string message) {
    if (error != nullptr) {
        *error = std::move(message);
    }
}

} // namespace

std::filesystem::path path_from_utf8(std::string_view text) {
    return std::filesystem::path(
        std::u8string_view{reinterpret_cast<const char8_t*>(text.data()), text.size()});
}

std::string path_to_utf8(const std::filesystem::path& path) {
    const std::u8string value = path.u8string();
    return std::string{reinterpret_cast<const char*>(value.data()), value.size()};
}

bool read_file(const std::filesystem::path& path, std::vector<uint8_t>& out, std::string* error) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        set_error(error, fmt::format("cannot open '{}'", path_to_utf8(path)));
        return false;
    }

    out.assign(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>{});
    if (stream.bad()) {
        out.clear();
        set_error(error, fmt::format("cannot read '{}'", path_to_utf8(path)));
        return false;
    }
    return true;
}

bool write_file_atomic(
    const std::filesystem::path& path, std::span<const uint8_t> data, std::string* error) {
    std::error_code ec;
    const auto parent = path.parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent, ec);
        if (ec) {
            set_error(error, fmt::format(
                                 "cannot create '{}': {}", path_to_utf8(parent), ec.message()));
            return false;
        }
    }

    std::filesystem::path temporary = path;
    temporary += fmt::format(".tmp-{}", utc_timestamp());
    {
        std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
        if (!stream) {
            set_error(error, fmt::format("cannot create '{}'", path_to_utf8(temporary)));
            return false;
        }
        stream.write(reinterpret_cast<const char*>(data.data()),
            static_cast<std::streamsize>(data.size()));
        stream.flush();
        if (!stream) {
            stream.close();
            std::filesystem::remove(temporary, ec);
            set_error(error, fmt::format("cannot write '{}'", path_to_utf8(temporary)));
            return false;
        }
    }

    std::filesystem::rename(temporary, path, ec);
    if (!ec) {
        return true;
    }

    /* Windows refuses to replace an existing file; drop it and retry once. */
    std::error_code ignored;
    std::filesystem::remove(path, ignored);
    std::filesystem::rename(temporary, path, ec);
    if (ec) {
        std::filesystem::remove(temporary, ignored);
        set_error(
            error, fmt::format("cannot replace '{}': {}", path_to_utf8(path), ec.message()));
        return false;
    }
    return true;
}

bool hash_file(
    const std::filesystem::path& path, Sha256Digest& digest, uint64_t& size, std::string* error) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        set_error(error, fmt::format("cannot open '{}'", path_to_utf8(path)));
        return false;
    }

    Sha256 hasher;
    std::array<uint8_t, kCopyChunkBytes> buffer{};
    size = 0;
    while (stream) {
        stream.read(reinterpret_cast<char*>(buffer.data()),
            static_cast<std::streamsize>(buffer.size()));
        const auto count = static_cast<size_t>(stream.gcount());
        if (count == 0) {
            break;
        }
        hasher.update(buffer.data(), count);
        size += count;
    }
    if (stream.bad()) {
        set_error(error, fmt::format("cannot read '{}'", path_to_utf8(path)));
        return false;
    }

    digest = hasher.finish();
    return true;
}

bool copy_file_hashed(const std::filesystem::path& source, const std::filesystem::path& target,
    Sha256Digest& digest, uint64_t& size, std::string* error) {
    std::ifstream input(source, std::ios::binary);
    if (!input) {
        set_error(error, fmt::format("cannot open '{}'", path_to_utf8(source)));
        return false;
    }

    std::error_code ec;
    const auto parent = target.parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent, ec);
        if (ec) {
            set_error(error, fmt::format(
                                 "cannot create '{}': {}", path_to_utf8(parent), ec.message()));
            return false;
        }
    }

    std::ofstream output(target, std::ios::binary | std::ios::trunc);
    if (!output) {
        set_error(error, fmt::format("cannot create '{}'", path_to_utf8(target)));
        return false;
    }

    Sha256 hasher;
    std::array<uint8_t, kCopyChunkBytes> buffer{};
    size = 0;
    while (input) {
        input.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(buffer.size()));
        const auto count = static_cast<size_t>(input.gcount());
        if (count == 0) {
            break;
        }
        hasher.update(buffer.data(), count);
        output.write(reinterpret_cast<const char*>(buffer.data()),
            static_cast<std::streamsize>(count));
        if (!output) {
            break;
        }
        size += count;
    }

    if (input.bad() || !output) {
        output.close();
        std::filesystem::remove(target, ec);
        set_error(error, fmt::format(
                             "cannot copy '{}' to '{}'", path_to_utf8(source), path_to_utf8(target)));
        return false;
    }

    output.flush();
    if (!output) {
        output.close();
        std::filesystem::remove(target, ec);
        set_error(error, fmt::format("cannot write '{}'", path_to_utf8(target)));
        return false;
    }

    digest = hasher.finish();
    return true;
}

std::string utc_timestamp() {
    const auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm utc{};
#ifdef _WIN32
    gmtime_s(&utc, &now);
#else
    gmtime_r(&now, &utc);
#endif

    return fmt::format("{:04}{:02}{:02}T{:02}{:02}{:02}Z", utc.tm_year + 1900, utc.tm_mon + 1,
        utc.tm_mday, utc.tm_hour, utc.tm_min, utc.tm_sec);
}

} // namespace cloud_sync

#include "card.hpp"

#include "file_io.hpp"

#include "mods/svc/log.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <system_error>

namespace cloud_sync {
namespace {

constexpr const char* kGciExtension = ".gci";

uint16_t read_be16(const uint8_t* data) {
    return static_cast<uint16_t>((static_cast<uint16_t>(data[0]) << 8) | data[1]);
}

std::string fixed_string(const uint8_t* data, size_t size) {
    std::string out;
    out.reserve(size);
    for (size_t i = 0; i < size; ++i) {
        const char value = static_cast<char>(data[i]);
        if (value == '\0') {
            break;
        }
        out.push_back(value);
    }
    return out;
}

bool read_header(const std::filesystem::path& path, std::array<uint8_t, kGciHeaderSize>& out) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        return false;
    }
    stream.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(out.size()));
    return static_cast<size_t>(stream.gcount()) == out.size();
}

/* Mirrors Aurora's sanitisation so a header identity maps to the exact on-disk name. */
void sanitise_filename(std::string& name) {
    for (char& character : name) {
        const auto value = static_cast<unsigned char>(character);
        if (value < 32 || std::strchr("<>:\"/\\|?*", character) != nullptr) {
            character = '_';
        }
    }
}

} // namespace

bool parse_gci_header(const uint8_t* data, size_t size, GciHeader& out) {
    if (data == nullptr || size < kGciHeaderSize) {
        return false;
    }

    out.game = fixed_string(data, 4);
    out.maker = fixed_string(data + 4, 2);
    out.save_name = fixed_string(data + 8, kGciMaxSaveNameBytes);
    /* permissions at 0x34 and copy counter at 0x35 precede the block fields. */
    out.first_block = read_be16(data + 0x36);
    out.block_count = read_be16(data + 0x38);
    return true;
}

std::string gci_filename(
    std::string_view maker, std::string_view game, std::string_view save_name) {
    if (game.size() != 4 || maker.size() != 2 || save_name.size() > kGciMaxSaveNameBytes) {
        return {};
    }
    if (game.find('\0') != std::string_view::npos || maker.find('\0') != std::string_view::npos ||
        save_name.find('\0') != std::string_view::npos) {
        return {};
    }

    std::string result = fmt::format("{}-{}-{}", maker, game, save_name);
    sanitise_filename(result);
    return result + kGciExtension;
}

bool is_gci_filename(std::string_view name) {
    if (name.size() < 13 || name.size() > 12 + kGciMaxSaveNameBytes) {
        return false;
    }
    if (name[2] != '-' || name[7] != '-') {
        return false;
    }
    if (!name.ends_with(kGciExtension)) {
        return false;
    }
    return name ==
           gci_filename(name.substr(0, 2), name.substr(3, 4), name.substr(8, name.size() - 12));
}

std::string CardSave::sha256() const {
    return hashed ? to_hex(digest) : std::string{};
}

CardScan scan_card_folder(
    const std::filesystem::path& folder, std::string_view game_id, bool hash_files) {
    CardScan scan;
    scan.folder = folder;

    std::error_code ec;
    scan.folder_exists = std::filesystem::is_directory(folder, ec) && !ec;
    if (!scan.folder_exists) {
        return scan;
    }

    std::filesystem::directory_iterator iterator(folder, ec);
    if (ec) {
        scan.error = fmt::format("cannot list '{}': {}", path_to_utf8(folder), ec.message());
        return scan;
    }

    const std::filesystem::directory_iterator end;
    for (; iterator != end; iterator.increment(ec)) {
        if (ec) {
            scan.error = fmt::format("cannot list '{}': {}", path_to_utf8(folder), ec.message());
            return scan;
        }

        const auto entry_path = iterator->path();
        if (entry_path.extension() != kGciExtension) {
            continue;
        }

        const std::string filename = path_to_utf8(entry_path.filename());
        const auto reject = [&scan, &filename](std::string reason) {
            scan.ignored.push_back({filename, std::move(reason)});
        };

        if (!is_gci_filename(filename)) {
            reject("non-canonical file name");
            continue;
        }

        const auto status = iterator->status(ec);
        if (ec || !std::filesystem::is_regular_file(status)) {
            ec.clear();
            reject("not a regular file");
            continue;
        }

        std::array<uint8_t, kGciHeaderSize> header{};
        if (!read_header(entry_path, header)) {
            reject("cannot read the header");
            continue;
        }

        GciHeader parsed;
        if (!parse_gci_header(header.data(), header.size(), parsed)) {
            reject("invalid header");
            continue;
        }

        if (gci_filename(parsed.maker, parsed.game, parsed.save_name) != filename) {
            reject("file name does not match the header");
            continue;
        }

        if (parsed.block_count == 0) {
            reject("empty save");
            continue;
        }

        const auto expected_size = static_cast<uint64_t>(kGciHeaderSize) +
                                   static_cast<uint64_t>(parsed.block_count) * kGciBlockSize;
        const auto actual_size = std::filesystem::file_size(entry_path, ec);
        if (ec) {
            ec.clear();
            reject("cannot read the file size");
            continue;
        }
        if (actual_size != expected_size) {
            reject(fmt::format("size {} does not match the header's {} bytes", actual_size,
                expected_size));
            continue;
        }

        CardSave save;
        save.path = entry_path;
        save.filename = filename;
        save.save_name = parsed.save_name;
        save.game = parsed.game;
        save.size = actual_size;

        if (parsed.game != game_id) {
            scan.other_region_saves.push_back(std::move(save));
            continue;
        }

        scan.saves.push_back(std::move(save));
    }

    const auto by_name = [](const CardSave& left, const CardSave& right) {
        return left.filename < right.filename;
    };
    std::sort(scan.saves.begin(), scan.saves.end(), by_name);
    std::sort(scan.other_region_saves.begin(), scan.other_region_saves.end(), by_name);

    if (!hash_files) {
        return scan;
    }

    scan.hashed = true;
    const auto hash_all = [&scan](std::vector<CardSave>& saves) {
        for (auto& save : saves) {
            std::string error;
            if (!hash_file(save.path, save.digest, save.size, &error)) {
                save.hashed = false;
                if (scan.error.empty()) {
                    scan.error = std::move(error);
                }
            } else {
                save.hashed = true;
            }
        }
    };
    hash_all(scan.saves);
    hash_all(scan.other_region_saves);
    return scan;
}

bool CardReport::available() const {
    return location.folder_exists && location.raw_card.empty();
}

std::string CardReport::problem() const {
    std::string text;
    if (location.origin == CardOrigin::Override && location.override_invalid) {
        text = fmt::format("Card folder not found: {}", path_to_utf8(location.folder));
    } else if (!location.raw_card.empty()) {
        text = fmt::format(
            "Dusklight is using the raw memory card '{}'. Cloud sync needs GCI folder storage.",
            path_to_utf8(location.raw_card.filename()));
    } else if (!location.folder_exists) {
        text = fmt::format("Card folder not found: {}", path_to_utf8(location.folder));
    }

    if (!text.empty() && !hint.empty()) {
        text += fmt::format(" {}", hint);
    }
    return text;
}

namespace {

/* When the selected region has no folder, look for saves under the other regions. */
std::string describe_other_regions(const std::filesystem::path& config_path, Region selected) {
    size_t saves = 0;
    std::string region_name;

    for (int64_t index = 0; index < static_cast<int64_t>(kRegionCount); ++index) {
        const auto region = static_cast<Region>(index);
        if (region == selected) {
            continue;
        }

        std::error_code ec;
        const auto folder = config_path / region_folder(region) / "Card A";
        if (std::filesystem::is_directory(folder, ec) && !ec) {
            const auto scan = scan_card_folder(folder, region_game_id(region), false);
            if (!scan.saves.empty()) {
                saves += scan.saves.size();
                if (region_name.empty()) {
                    region_name = region_folder(region);
                }
            }
        }

        const auto raw = config_path / fmt::format("MemoryCardA.{}.raw", region_folder(region));
        if (std::filesystem::exists(raw, ec) && !ec) {
            if (region_name.empty()) {
                region_name = region_folder(region);
            }
        }
    }

    if (saves > 0) {
        return fmt::format(
            "Found {} save(s) in the {} folder - check the Region setting.", saves, region_name);
    }
    if (!region_name.empty()) {
        return fmt::format("Found a {} memory card - check the Region setting.", region_name);
    }
    return {};
}

} // namespace

CardReport scan_configured_card(bool hash_files) {
    CardReport report;
    const auto& cfg = config();
    report.game_id = region_game_id(cfg.region());
    report.location = resolve_card_location(cfg, environment().config_path());

    if (!report.available()) {
        if (report.location.origin == CardOrigin::Default) {
            report.hint = describe_other_regions(environment().config_path(), cfg.region());
        }
        return report;
    }

    report.scan = scan_card_folder(report.location.folder, report.game_id, hash_files);
    if (!report.scan.error.empty()) {
        mods::log::warn("card scan failed: {}", report.scan.error);
    }
    for (const auto& save : report.scan.saves) {
        if (save.hashed) {
            mods::log::info(
                "card save: {} ({} bytes, sha256 {})", save.filename, save.size, save.sha256());
        } else {
            mods::log::debug("card save: {} ({} bytes)", save.filename, save.size);
        }
    }
    for (const auto& ignored : report.scan.ignored) {
        mods::log::debug("card file ignored: {} ({})", ignored.filename, ignored.reason);
    }
    return report;
}

} // namespace cloud_sync

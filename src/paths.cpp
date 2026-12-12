#include "paths.hpp"

#include "file_io.hpp"

#include "mods/svc/host.h"

#include <fmt/format.h>

#include <system_error>

namespace cloud_sync {
namespace {

constexpr const char* kDataDirectoryName = "mod_data";

} // namespace

ModResult Environment::initialize() {
    m_data_dir.clear();
    m_config_path.clear();

    if (svc_host == nullptr) {
        return MOD_UNAVAILABLE;
    }

    const char* path = nullptr;
    const ModResult result = svc_host->data_dir(mod_ctx, &path);
    if (result != MOD_OK) {
        return result;
    }
    if (path == nullptr || path[0] == '\0') {
        return MOD_ERROR;
    }

    m_data_dir = path_from_utf8(path);

    std::error_code ec;
    const auto absolute = std::filesystem::absolute(m_data_dir, ec);
    if (!ec) {
        m_data_dir = absolute;
    }

    /* data_dir is <ConfigPath>/mod_data/<mod id>; the card lives two levels up. */
    const auto mod_data_dir = m_data_dir.parent_path();
    if (mod_data_dir.filename() == kDataDirectoryName) {
        m_config_path = mod_data_dir.parent_path();
    } else {
        m_config_path = m_data_dir;
    }
    return MOD_OK;
}

bool Environment::ready() const {
    return !m_data_dir.empty();
}

const std::filesystem::path& Environment::data_dir() const {
    return m_data_dir;
}

const std::filesystem::path& Environment::config_path() const {
    return m_config_path;
}

std::filesystem::path Environment::backups_dir() const {
    return m_data_dir / "backups";
}

std::filesystem::path Environment::state_file() const {
    return m_data_dir / "sync_state.json";
}

Environment& environment() {
    static Environment instance;
    return instance;
}

CardLocation resolve_card_location(const Config& config, const std::filesystem::path& config_path) {
    CardLocation location;

    const std::string override_dir = trim(config.card_dir());
    const std::string region = region_folder(config.region());

    if (!override_dir.empty()) {
        location.origin = CardOrigin::Override;
        location.folder = path_from_utf8(override_dir);

        std::error_code ec;
        location.folder_exists = std::filesystem::is_directory(location.folder, ec) && !ec;
        location.override_invalid = !location.folder_exists;
        return location;
    }

    location.folder = config_path / region / "Card A";

    std::error_code ec;
    location.folder_exists = std::filesystem::is_directory(location.folder, ec) && !ec;
    if (!location.folder_exists) {
        const auto raw = config_path / fmt::format("MemoryCardA.{}.raw", region);
        if (std::filesystem::exists(raw, ec) && !ec) {
            location.raw_card = raw;
        }
    }
    return location;
}

} // namespace cloud_sync

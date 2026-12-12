#pragma once

#include "config.hpp"

#include <filesystem>
#include <string>

namespace cloud_sync {

/*
 * Persistent paths owned by the mod. Everything here lives under HostService::data_dir(), never
 * inside the game's card folder.
 */
class Environment {
public:
    /* Resolves data_dir (ConfigPath/mod_data/<mod id>) and the Dusklight config root. */
    ModResult initialize();

    bool ready() const;

    const std::filesystem::path& data_dir() const;
    const std::filesystem::path& config_path() const;

    std::filesystem::path backups_dir() const;
    std::filesystem::path state_file() const;

private:
    std::filesystem::path m_data_dir;
    std::filesystem::path m_config_path;
};

Environment& environment();

enum class CardOrigin {
    Default,  /* <ConfigPath>/<REGION>/Card A */
    Override, /* user-supplied folder */
};

struct CardLocation {
    std::filesystem::path folder;
    /* Set when Dusklight uses a raw memory card instead of a GCI folder. */
    std::filesystem::path raw_card;
    CardOrigin origin = CardOrigin::Default;
    bool folder_exists = false;
    bool override_invalid = false;
};

/*
 * Mirrors Dusklight's card lookup: Aurora resolves <userPath>/<REGION>/Card A for GCI folders and
 * <userPath>/MemoryCardA.<REGION>.raw for raw cards. A user override wins over both.
 */
CardLocation resolve_card_location(const Config& config, const std::filesystem::path& config_path);

} // namespace cloud_sync

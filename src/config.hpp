#pragma once

#include <mods/api.h>
#include <mods/svc/config.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace cloud_sync {

/* GameCube region; selects the Dusklight save folder and the disc ID that identifies our saves. */
enum class Region : int64_t {
    Usa = 0,
    Eur = 1,
    Jap = 2,
};

inline constexpr size_t kRegionCount = 3;

inline constexpr int kDefaultPollSeconds = 15;
inline constexpr int kMinPollSeconds = 5;
inline constexpr int kMaxPollSeconds = 600;

/* Strips ASCII whitespace from both ends. Blank input yields an empty string. */
std::string trim(std::string_view value);

/* "USA" / "EUR" / "JAP": the per-region folder Dusklight keeps save data in. */
const char* region_folder(Region region);

/* "GZ2E" / "GZ2P" / "GZ2J": the Twilight Princess disc IDs for each region. */
const char* region_game_id(Region region);

/* Clamps an arbitrary integer (e.g. a hand-edited config.json) to a valid Region. */
Region region_from_index(int64_t index);

/* One entry per config var owned by this mod. */
enum class Field : size_t {
    RepoOwner = 0,
    RepoName,
    Branch,
    Token,
    Region,
    CardDir,
    AutoPullOnStart,
    AutoPushOnSave,
    PollSeconds,
    Count,
};

inline constexpr size_t kFieldCount = static_cast<size_t>(Field::Count);

/*
 * Settings facade over ConfigService.
 *
 * Values persist in config.json under "mod.<escaped mod id>.<name>". Reads always go through the
 * service so edits made in the UI (or via --cvar) are picked up immediately.
 */
class Config {
public:
    /* Registers every settings var. Call once from mod_initialize. */
    ModResult register_vars();

    ConfigVarHandle handle(Field field) const;

    std::string string_value(Field field) const;
    int64_t int_value(Field field) const;
    bool bool_value(Field field) const;

    std::string repo_owner() const;
    std::string repo_name() const;
    std::string branch() const;
    std::string card_dir() const;
    Region region() const;
    int poll_seconds() const;
    bool auto_pull_on_start() const;
    bool auto_push_on_save() const;

    /* The token actually used: DUSKLIGHT_CLOUD_TOKEN wins over the persisted value. */
    std::string token() const;
    bool token_from_env() const;
    static const char* token_env_name();

    /* "owner/repo", or an empty string when either half is blank. */
    std::string repo_slug() const;

    /* True when owner, repository and a token are all present. */
    bool configured() const;

    /* One-line summary safe to display: "owner/repo @ branch / USA / token: config file". */
    std::string describe() const;

    /* Comma-separated list of blank settings, empty when nothing is missing. */
    std::string missing_fields() const;

private:
    std::array<ConfigVarHandle, kFieldCount> m_handles{};
};

/* Process-wide settings, registered during mod_initialize. */
Config& config();

} // namespace cloud_sync

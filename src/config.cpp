#include "config.hpp"

#include "mods/svc/log.hpp"

#include <fmt/format.h>

#include <cstdlib>
#include <string_view>

namespace cloud_sync {
namespace {

constexpr const char* kRegionFolders[kRegionCount] = {"USA", "EUR", "JAP"};
constexpr const char* kRegionGameIds[kRegionCount] = {"GZ2E", "GZ2P", "GZ2J"};

/* Guard against absurd values from a hand-edited config.json. */
constexpr size_t kMaxSettingBytes = 4096;

struct VarSpec {
    Field field;
    const char* name;
    ConfigVarType type;
    const char* default_string;
    int64_t default_int;
    bool default_bool;
};

constexpr VarSpec kVarSpecs[] = {
    {Field::RepoOwner, "repo_owner", CONFIG_VAR_STRING, "", 0, false},
    {Field::RepoName, "repo_name", CONFIG_VAR_STRING, "", 0, false},
    {Field::Branch, "branch", CONFIG_VAR_STRING, "main", 0, false},
    {Field::Token, "token", CONFIG_VAR_STRING, "", 0, false},
    {Field::Region, "region", CONFIG_VAR_INT, nullptr, 0, false},
    {Field::CardDir, "card_dir", CONFIG_VAR_STRING, "", 0, false},
    {Field::AutoPullOnStart, "auto_pull_on_start", CONFIG_VAR_BOOL, nullptr, 0, true},
    {Field::AutoPushOnSave, "auto_push_on_save", CONFIG_VAR_BOOL, nullptr, 0, true},
    {Field::PollSeconds, "poll_seconds", CONFIG_VAR_INT, nullptr, kDefaultPollSeconds, false},
};

std::string read_string(ConfigVarHandle var) {
    if (svc_config == nullptr || var == 0) {
        return {};
    }
    for (int attempt = 0; attempt < 3; ++attempt) {
        size_t length = 0;
        if (svc_config->get_string(mod_ctx, var, nullptr, 0, &length) != MOD_OK || length == 0) {
            return {};
        }
        if (length > kMaxSettingBytes) {
            mods::log::warn("ignoring a {} byte setting value", length);
            return {};
        }
        std::string buffer(length + 1, '\0');
        size_t written = 0;
        if (svc_config->get_string(mod_ctx, var, buffer.data(), buffer.size(), &written) == MOD_OK) {
            buffer.resize(written);
            return buffer;
        }
        /* The value grew between the two calls; retry. */
    }
    return {};
}

} // namespace

std::string trim(std::string_view value) {
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos) {
        return {};
    }
    const auto last = value.find_last_not_of(" \t\r\n");
    return std::string{value.substr(first, last - first + 1)};
}

const char* region_folder(Region region) {
    const auto index = static_cast<size_t>(region);
    return index < kRegionCount ? kRegionFolders[index] : kRegionFolders[0];
}

const char* region_game_id(Region region) {
    const auto index = static_cast<size_t>(region);
    return index < kRegionCount ? kRegionGameIds[index] : kRegionGameIds[0];
}

Region region_from_index(int64_t index) {
    if (index <= 0) {
        return Region::Usa;
    }
    if (index >= static_cast<int64_t>(kRegionCount)) {
        return Region::Jap;
    }
    return static_cast<Region>(index);
}

ModResult Config::register_vars() {
    if (svc_config == nullptr) {
        return MOD_UNAVAILABLE;
    }
    for (const auto& spec : kVarSpecs) {
        const auto index = static_cast<size_t>(spec.field);
        if (index >= kFieldCount) {
            return MOD_INVALID_ARGUMENT;
        }
        ConfigVarDesc desc = CONFIG_VAR_DESC_INIT;
        desc.name = spec.name;
        desc.type = spec.type;
        desc.default_string = spec.default_string;
        desc.default_int = spec.default_int;
        desc.default_bool = spec.default_bool;

        ConfigVarHandle var = 0;
        const ModResult result = svc_config->register_var(mod_ctx, &desc, &var);
        if (result != MOD_OK) {
            mods::log::error("unable to register setting '{}' ({})", spec.name,
                static_cast<int>(result));
            return result;
        }
        m_handles[index] = var;
    }
    return MOD_OK;
}

ConfigVarHandle Config::handle(Field field) const {
    const auto index = static_cast<size_t>(field);
    return index < m_handles.size() ? m_handles[index] : 0;
}

std::string Config::string_value(Field field) const {
    return read_string(handle(field));
}

int64_t Config::int_value(Field field) const {
    int64_t value = 0;
    if (svc_config == nullptr) {
        return 0;
    }
    if (svc_config->get_int(mod_ctx, handle(field), &value) != MOD_OK) {
        return 0;
    }
    return value;
}

bool Config::bool_value(Field field) const {
    bool value = false;
    if (svc_config == nullptr) {
        return false;
    }
    if (svc_config->get_bool(mod_ctx, handle(field), &value) != MOD_OK) {
        return false;
    }
    return value;
}

std::string Config::repo_owner() const {
    return string_value(Field::RepoOwner);
}

std::string Config::repo_name() const {
    return string_value(Field::RepoName);
}

std::string Config::branch() const {
    return string_value(Field::Branch);
}

std::string Config::card_dir() const {
    return string_value(Field::CardDir);
}

Region Config::region() const {
    return region_from_index(int_value(Field::Region));
}

int Config::poll_seconds() const {
    const auto value = int_value(Field::PollSeconds);
    if (value < kMinPollSeconds) {
        return kMinPollSeconds;
    }
    if (value > kMaxPollSeconds) {
        return kMaxPollSeconds;
    }
    return static_cast<int>(value);
}

bool Config::auto_pull_on_start() const {
    return bool_value(Field::AutoPullOnStart);
}

bool Config::auto_push_on_save() const {
    return bool_value(Field::AutoPushOnSave);
}

const char* Config::token_env_name() {
    return "DUSKLIGHT_CLOUD_TOKEN";
}

bool Config::token_from_env() const {
    const char* value = std::getenv(token_env_name());
    return value != nullptr && !trim(value).empty();
}

std::string Config::token() const {
    if (const char* value = std::getenv(token_env_name()); value != nullptr) {
        const auto trimmed = trim(value);
        if (!trimmed.empty()) {
            return std::string{trimmed};
        }
    }
    return string_value(Field::Token);
}

std::string Config::repo_slug() const {
    const std::string owner = trim(repo_owner());
    const std::string repository = trim(repo_name());
    if (owner.empty() || repository.empty()) {
        return {};
    }
    return fmt::format("{}/{}", owner, repository);
}

bool Config::configured() const {
    return !repo_slug().empty() && !trim(token()).empty();
}

std::string Config::describe() const {
    const std::string slug = repo_slug();
    const std::string branch_value = trim(branch());

    std::string_view token_state = "missing";
    if (token_from_env()) {
        token_state = "environment";
    } else if (!trim(string_value(Field::Token)).empty()) {
        token_state = "config file";
    }

    return fmt::format("{} @ {} / {} / token: {}", slug.empty() ? "<no repository>" : slug,
        branch_value.empty() ? "<no branch>" : branch_value, region_folder(region()),
        token_state);
}

std::string Config::missing_fields() const {
    std::string missing;
    const auto add = [&missing](const char* label) {
        if (!missing.empty()) {
            missing += ", ";
        }
        missing += label;
    };

    const std::string owner = trim(repo_owner());
    const std::string repository = trim(repo_name());
    const std::string branch_value = trim(branch());
    const std::string token_value = trim(token());

    if (owner.empty()) {
        add("repository owner");
    }
    if (repository.empty()) {
        add("repository name");
    }
    if (branch_value.empty()) {
        add("branch");
    }
    if (token_value.empty()) {
        add("access token");
    }
    return missing;
}

Config& config() {
    static Config instance;
    return instance;
}

} // namespace cloud_sync

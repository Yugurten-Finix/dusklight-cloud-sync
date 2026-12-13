#include "sync.hpp"

#include "backup.hpp"
#include "card.hpp"
#include "config.hpp"
#include "file_io.hpp"
#include "game.hpp"
#include "github.hpp"
#include "manifest.hpp"
#include "paths.hpp"
#include "sha256.hpp"
#include "state.hpp"
#include "ui_panel.hpp"

#include "mods/svc/log.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace cloud_sync::sync {
namespace {

/* Twilight Princess saves are a little over 32 KiB; this is only a guard against bad manifests. */
constexpr size_t kMaxSaveBytes = 8u * 1024u * 1024u;
constexpr size_t kMaxManifestBytes = 4u * 1024u * 1024u;

enum class Action {
    None,
    Pull,
    Push,
};

struct PlanEntry {
    std::string file;
    std::string game;
    std::filesystem::path local_path;
    bool local = false;
    std::string local_sha;
    uint64_t local_size = 0;
    bool remote = false;
    std::string remote_sha;
    uint64_t remote_size = 0;
    Action action = Action::None;
};

const char* mode_name(Mode mode) {
    switch (mode) {
    case Mode::Normal:
        return "normal";
    case Mode::Push:
        return "push";
    case Mode::Pull:
        return "pull";
    }
    return "unknown";
}

class Engine {
public:
    void start(Mode mode);
    void cancel();
    bool busy() const { return m_busy; }
    uint64_t generation() const { return m_generation; }

private:
    void fail(std::string message);
    void finish();
    void fetch_manifest();
    void handle_manifest(github::FileResult result);
    bool build_plan(std::string& error);
    void agree(std::string_view file, const std::string& sha256);
    void execute_next();
    void start_pull(size_t index);
    void handle_pull(size_t index, std::string file, github::FileResult result);
    void start_push(size_t index);
    void handle_head(size_t index, std::string file, github::HeadResult result);
    void handle_save_commit(size_t index, std::string file, github::CommitResult result);
    void handle_manifest_commit(
        size_t index, std::string file, ManifestEntry entry, github::CommitResult result);

    Mode m_mode = Mode::Normal;
    bool m_busy = false;
    uint64_t m_generation = 0;

    github::Client m_client;
    std::string m_game_id;
    std::filesystem::path m_card_folder;

    SyncState m_state;
    Manifest m_manifest;
    std::vector<CardSave> m_local_saves;
    bool m_state_dirty = false;
    std::vector<std::string> m_conflicts;

    std::vector<PlanEntry> m_queue;
    size_t m_index = 0;

    std::vector<uint8_t> m_push_bytes;
    std::string m_head_oid;

    size_t m_pulled = 0;
    size_t m_pushed = 0;
};

Engine& engine() {
    static Engine instance;
    return instance;
}

void Engine::start(Mode mode) {
    if (m_busy) {
        return;
    }

    m_busy = true;
    m_mode = mode;
    m_state = SyncState{};
    m_manifest = Manifest{};
    m_local_saves.clear();
    m_state_dirty = false;
    m_conflicts.clear();
    m_queue.clear();
    m_index = 0;
    m_push_bytes.clear();
    m_head_oid.clear();
    m_pulled = 0;
    m_pushed = 0;

    ui::set_status("Syncing");
    ui::set_message("Checking settings and reading the local save folder...");
    mods::log::info("cloud sync started ({} mode)", mode_name(mode));

    if (!environment().ready()) {
        fail("The mod data folder is unavailable.");
        return;
    }

    const std::string missing = config().missing_fields();
    if (!missing.empty()) {
        fail(fmt::format("Cloud sync needs these settings: {}.", missing));
        return;
    }

    const CardReport report = scan_configured_card(true);
    if (!report.problem().empty()) {
        fail(report.problem());
        return;
    }
    if (!report.scan.error.empty()) {
        fail(fmt::format("The save folder could not be read: {}", report.scan.error));
        return;
    }

    m_game_id = report.game_id;
    m_card_folder = report.location.folder;
    m_local_saves = report.scan.saves;

    if (mode == Mode::Pull && game::save_loaded()) {
        fail("A save is open in Dusklight. Close and relaunch Dusklight before pulling save data.");
        return;
    }

    std::string error;
    if (!m_state.load(environment().state_file(), &error)) {
        fail(fmt::format("Could not read the sync state: {}", error));
        return;
    }

    github::Credentials credentials;
    credentials.owner = trim(config().repo_owner());
    credentials.repo = trim(config().repo_name());
    credentials.branch = trim(config().branch());
    credentials.token = trim(config().token());
    m_client.reset(std::move(credentials));

    for (const auto& save : report.scan.saves) {
        if (!save.hashed) {
            fail(fmt::format("'{}' could not be hashed.", save.filename));
            return;
        }
    }

    ui::set_message("Reading manifest.json from GitHub...");
    fetch_manifest();
}

void Engine::fetch_manifest() {
    m_client.fetch_file(
        kManifestFilename,
        [this](github::FileResult result) { handle_manifest(std::move(result)); }, kMaxManifestBytes);
}

void Engine::handle_manifest(github::FileResult result) {
    if (!result.ok) {
        fail(fmt::format("Could not read the cloud manifest: {}", result.error));
        return;
    }

    if (result.found) {
        const std::string text{result.bytes.begin(), result.bytes.end()};
        Manifest parsed;
        std::string error;
        if (!Manifest::parse(text, parsed, &error)) {
            fail(fmt::format("The cloud manifest is invalid: {}", error));
            return;
        }
        m_manifest = std::move(parsed);
    }

    std::string error;
    if (!build_plan(error)) {
        fail(std::move(error));
        return;
    }

    if (m_state_dirty) {
        if (!m_state.save(environment().state_file(), &error)) {
            fail(fmt::format("Could not save the sync state: {}", error));
            return;
        }
        m_state_dirty = false;
    }

    if (m_queue.empty()) {
        finish();
        return;
    }
    execute_next();
}

void Engine::agree(std::string_view file, const std::string& sha256) {
    const SyncStateEntry* entry = m_state.find(file);
    if (entry != nullptr && entry->sha256 == sha256) {
        return;
    }
    m_state.set(std::string{file}, sha256, utc_timestamp());
    m_state_dirty = true;
}

bool Engine::build_plan(std::string& error) {
    std::map<std::string, PlanEntry, std::less<>> entries;
    for (const auto& save : m_local_saves) {
        PlanEntry& entry = entries[save.filename];
        entry.file = save.filename;
        entry.game = save.game;
        entry.local_path = save.path;
        entry.local = true;
        entry.local_sha = save.sha256();
        entry.local_size = save.size;
    }

    for (const auto& remote : m_manifest.saves) {
        if (remote.game != m_game_id) {
            continue;
        }
        if (!is_safe_save_filename(remote.file)) {
            error = fmt::format("The cloud manifest contains an unsafe file name '{}'.", remote.file);
            return false;
        }
        if (remote.size > kMaxSaveBytes) {
            error = fmt::format("'{}' is too large for the save sync ({} bytes).", remote.file,
                remote.size);
            return false;
        }

        PlanEntry& entry = entries[remote.file];
        entry.file = remote.file;
        entry.game = remote.game;
        entry.remote = true;
        entry.remote_sha = remote.sha256;
        entry.remote_size = remote.size;
    }

    m_conflicts.clear();
    for (auto& [file, entry] : entries) {
        const SyncStateEntry* last = m_state.find(file);
        const std::string_view last_sha =
            last != nullptr ? std::string_view{last->sha256} : std::string_view{};

        if (m_mode == Mode::Push) {
            if (!entry.local) {
                continue;
            }
            if (entry.remote && entry.remote_sha == entry.local_sha) {
                entry.action = Action::None;
                agree(file, entry.local_sha);
            } else {
                entry.action = Action::Push;
            }
            continue;
        }

        if (m_mode == Mode::Pull) {
            if (!entry.remote) {
                continue;
            }
            if (entry.local && entry.local_sha == entry.remote_sha) {
                entry.action = Action::None;
                agree(file, entry.remote_sha);
            } else {
                entry.action = Action::Pull;
            }
            continue;
        }

        if (entry.local && entry.remote) {
            if (entry.local_sha == entry.remote_sha) {
                entry.action = Action::None;
                agree(file, entry.local_sha);
            } else if (last_sha == entry.local_sha) {
                entry.action = Action::Pull;
            } else if (last_sha == entry.remote_sha) {
                entry.action = Action::Push;
            } else {
                entry.action = Action::None;
                m_conflicts.push_back(file);
            }
        } else if (entry.local) {
            entry.action = Action::Push;
        } else if (entry.remote) {
            entry.action = Action::Pull;
        }
    }

    if (!m_conflicts.empty()) {
        std::string list = fmt::format("'{}'", m_conflicts.front());
        if (m_conflicts.size() > 1) {
            list += fmt::format(" and {} other save(s)", m_conflicts.size() - 1);
        }
        error = fmt::format(
            "Sync stopped because {} changed both locally and in the cloud. Use Push local or Pull "
            "remote to choose which copy to keep.",
            list);
        return false;
    }

    bool needs_pull = false;
    for (const auto& [file, entry] : entries) {
        if (entry.action == Action::Pull) {
            needs_pull = true;
            break;
        }
    }
    if (needs_pull && game::save_loaded()) {
        error =
            "A save is open in Dusklight. Close and relaunch Dusklight before pulling save data.";
        return false;
    }

    m_queue.clear();
    for (const auto& [file, entry] : entries) {
        if (entry.action == Action::Pull) {
            m_queue.push_back(entry);
        }
    }
    for (const auto& [file, entry] : entries) {
        if (entry.action == Action::Push) {
            m_queue.push_back(entry);
        }
    }
    return true;
}

void Engine::execute_next() {
    if (m_index >= m_queue.size()) {
        finish();
        return;
    }

    const Action action = m_queue[m_index].action;
    if (action == Action::Pull) {
        start_pull(m_index);
    } else if (action == Action::Push) {
        start_push(m_index);
    } else {
        ++m_index;
        execute_next();
    }
}

void Engine::start_pull(size_t index) {
    const std::string file = m_queue[index].file;
    ui::set_message(fmt::format("Downloading '{}'...", file));
    m_client.fetch_file(
        save_repo_path(file),
        [this, index, file](github::FileResult result) {
            handle_pull(index, file, std::move(result));
        },
        kMaxSaveBytes * 2);
}

void Engine::handle_pull(size_t index, std::string file, github::FileResult result) {
    if (!result.ok) {
        fail(fmt::format("Could not download '{}': {}", file, result.error));
        return;
    }
    if (!result.found) {
        fail(fmt::format(
            "The cloud manifest lists '{}', but the save file is missing from the repository.",
            file));
        return;
    }
    if (result.bytes.empty()) {
        fail(fmt::format("GitHub returned an empty file for '{}'.", file));
        return;
    }

    const PlanEntry& entry = m_queue[index];
    if (result.size != entry.remote_size ||
        result.bytes.size() != static_cast<size_t>(entry.remote_size)) {
        fail(fmt::format("'{}' is {} bytes in the cloud, but the manifest says {}.", file,
            result.bytes.size(), entry.remote_size));
        return;
    }

    const std::string downloaded_sha = sha256_hex(std::span<const uint8_t>{result.bytes});
    if (downloaded_sha != entry.remote_sha) {
        fail(fmt::format(
            "'{}' did not match the hash in the manifest. The cloud copy may have changed; try "
            "again.",
            file));
        return;
    }

    const auto target = m_card_folder / path_from_utf8(file);
    std::filesystem::path backup_path;
    std::string error;

    std::error_code ec;
    const bool target_exists = std::filesystem::exists(target, ec) && !ec;
    if (target_exists) {
        Sha256Digest digest{};
        uint64_t size = 0;
        if (!hash_file(target, digest, size, &error)) {
            fail(fmt::format("Could not read the existing '{}': {}", file, error));
            return;
        }

        const std::string current_sha = to_hex(digest);
        if (entry.local &&
            (current_sha != entry.local_sha || size != entry.local_size)) {
            fail(fmt::format("'{}' changed while syncing. Try again.", file));
            return;
        }

        const BackupResult backup = create_backup(target, current_sha, size);
        if (!backup.ok) {
            fail(fmt::format("Could not back up '{}': {}", file, backup.error));
            return;
        }
        backup_path = backup.path;
    }

    if (!write_file_atomic(target, std::span<const uint8_t>{result.bytes}, &error)) {
        fail(fmt::format("Could not replace '{}': {}", file, error));
        return;
    }

    Sha256Digest written{};
    uint64_t written_size = 0;
    const bool verified = hash_file(target, written, written_size, &error) &&
                          to_hex(written) == entry.remote_sha &&
                          written_size == entry.remote_size;
    if (!verified) {
        std::string restore_note;
        if (!backup_path.empty()) {
            Sha256Digest ignored{};
            uint64_t ignored_size = 0;
            std::string restore_error;
            if (!copy_file_hashed(backup_path, target, ignored, ignored_size, &restore_error)) {
                restore_note = fmt::format(" The backup could not be restored: {}", restore_error);
            } else {
                restore_note = " The previous local save was restored from the backup.";
            }
        } else if (!target_exists) {
            std::error_code remove_error;
            if (std::filesystem::remove(target, remove_error) && !remove_error) {
                restore_note = " The incomplete file was removed.";
            }
        }
        fail(fmt::format("'{}' failed verification after writing.{}", file, restore_note));
        return;
    }

    m_state.set(file, entry.remote_sha, utc_timestamp());
    if (!m_state.save(environment().state_file(), &error)) {
        fail(fmt::format(
            "'{}' was pulled, but the sync state could not be saved: {}", file, error));
        return;
    }

    ++m_pulled;
    ++m_index;
    execute_next();
}

void Engine::start_push(size_t index) {
    const PlanEntry& entry = m_queue[index];
    const std::string file = entry.file;

    ui::set_message(fmt::format("Checking '{}'...", file));

    std::vector<uint8_t> bytes;
    std::string error;
    if (!read_file(entry.local_path, bytes, &error)) {
        fail(fmt::format("Could not read '{}': {}", file, error));
        return;
    }
    if (bytes.size() != entry.local_size ||
        sha256_hex(std::span<const uint8_t>{bytes}) != entry.local_sha) {
        fail(fmt::format("'{}' changed while syncing. Try again.", file));
        return;
    }
    if (bytes.size() > kMaxSaveBytes) {
        fail(fmt::format("'{}' is too large for the cloud sync ({} bytes).", file, bytes.size()));
        return;
    }

    m_push_bytes = std::move(bytes);

    ui::set_message("Reading the repository branch...");
    m_client.fetch_head([this, index, file](github::HeadResult result) {
        handle_head(index, file, std::move(result));
    });
}

void Engine::handle_head(size_t index, std::string file, github::HeadResult result) {
    if (!result.ok) {
        fail(fmt::format("Could not read the repository branch: {}", result.error));
        return;
    }

    m_head_oid = result.oid;
    ui::set_message(fmt::format("Uploading '{}'...", file));
    m_client.commit_file(
        save_repo_path(file), fmt::format("Update {}", file), m_push_bytes, m_head_oid,
        [this, index, file](github::CommitResult result) {
            handle_save_commit(index, file, std::move(result));
        });
}

void Engine::handle_save_commit(size_t index, std::string file, github::CommitResult result) {
    if (!result.ok) {
        fail(fmt::format("Could not upload '{}': {}", file, result.error));
        return;
    }

    m_head_oid = result.oid;
    const PlanEntry& plan = m_queue[index];

    ManifestEntry entry;
    entry.file = plan.file;
    entry.game = plan.game;
    entry.size = plan.local_size;
    entry.sha256 = plan.local_sha;
    entry.updated_at = utc_timestamp();
    m_manifest.upsert(entry);

    const std::string text = m_manifest.dump();
    ui::set_message("Updating manifest.json...");
    m_client.commit_file(
        kManifestFilename, "Update manifest",
        std::span<const uint8_t>{
            reinterpret_cast<const uint8_t*>(text.data()), text.size()},
        m_head_oid,
        [this, index, file, entry = std::move(entry)](github::CommitResult result) mutable {
            handle_manifest_commit(index, file, std::move(entry), std::move(result));
        });
}

void Engine::handle_manifest_commit(
    size_t index, std::string file, ManifestEntry entry, github::CommitResult result) {
    if (!result.ok) {
        fail(fmt::format(
            "'{}' was uploaded, but manifest.json could not be updated: {}", file, result.error));
        return;
    }

    (void)index;
    m_state.set(file, entry.sha256, entry.updated_at);
    std::string error;
    if (!m_state.save(environment().state_file(), &error)) {
        fail(fmt::format(
            "'{}' was pushed, but the sync state could not be saved: {}", file, error));
        return;
    }

    ++m_pushed;
    ++m_index;
    execute_next();
}

void Engine::finish() {
    m_busy = false;
    ++m_generation;

    if (m_pulled != 0) {
        ui::set_status("Restart Dusklight");
    } else {
        ui::set_status("Ready");
    }

    std::string message;
    if (m_pulled != 0 && m_pushed != 0) {
        message = fmt::format(
            "Pulled {} and pushed {} save(s). Restart Dusklight so it reloads the save data.",
            m_pulled, m_pushed);
    } else if (m_pulled != 0) {
        message = fmt::format(
            "Pulled {} save(s) from the cloud. Restart Dusklight so it reloads the save data.",
            m_pulled);
    } else if (m_pushed != 0) {
        message = fmt::format("Pushed {} save(s) to the cloud.", m_pushed);
    } else {
        message = "Everything is already in sync.";
    }

    ui::set_message(message);
    mods::log::info("cloud sync finished: {} pulled, {} pushed", m_pulled, m_pushed);
}

void Engine::fail(std::string message) {
    m_client.cancel();
    m_busy = false;
    ++m_generation;

    ui::set_status("Sync failed");
    ui::set_message(message);
    mods::log::error("cloud sync failed: {}", message);
}

void Engine::cancel() {
    m_client.cancel();
    m_busy = false;
    m_queue.clear();
    m_index = 0;
    m_push_bytes.clear();
    m_state_dirty = false;
    m_conflicts.clear();
    ++m_generation;
}

} // namespace

ModResult initialize() {
    engine().cancel();
    return MOD_OK;
}

void shutdown() {
    engine().cancel();
}

void start(Mode mode) {
    engine().start(mode);
}

bool busy() {
    return engine().busy();
}

uint64_t generation() {
    return engine().generation();
}

} // namespace cloud_sync::sync

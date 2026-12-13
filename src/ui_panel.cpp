#include "ui_panel.hpp"

#include "backup.hpp"
#include "card.hpp"
#include "config.hpp"
#include "file_io.hpp"
#include "game.hpp"
#include "paths.hpp"
#include "sync.hpp"

#include "mods/svc/log.hpp"
#include "mods/svc/ui.h"

#include <fmt/format.h>

#include <string>
#include <vector>

namespace cloud_sync::ui {
namespace {

struct PanelState {
    UiElementHandle status = 0;
    UiElementHandle detail = 0;
    UiElementHandle message = 0;
    UiElementHandle card = 0;
    UiElementHandle saves = 0;
    uint64_t generation = 0;
    bool built = false;
    std::string statusCache;
    std::string detailCache;
    std::string messageCache;
    std::string cardCache;
    std::string savesCache;
};

PanelState g_panel;
/* Empty means "derive from the settings"; set_status overrides it once syncing begins. */
std::string g_status;
std::string g_message = "Set the repository, token and region, then press Check configuration.";
std::string g_card_text = "Save folder has not been checked yet.";
std::string g_saves_text;

const std::string& status_text() {
    static const std::string kReady = "Ready";
    static const std::string kSetup = "Setup required";
    if (!g_status.empty()) {
        return g_status;
    }
    return config().configured() ? kReady : kSetup;
}

bool check(ModResult result, const char* what) {
    if (result == MOD_OK) {
        return true;
    }
    mods::log::warn("panel: {} failed ({})", what, static_cast<int>(result));
    return false;
}

/* Handles die with the panel build, so a failed write drops the handle instead of failing the mod. */
void set_text(UiElementHandle& elem, const std::string& value, std::string& cache) {
    if (elem == 0 || value == cache) {
        return;
    }
    if (svc_ui->elem_set_text(mod_ctx, elem, value.c_str()) == MOD_OK) {
        cache = value;
    } else {
        elem = 0;
        cache.clear();
    }
}

std::string short_hash(const std::string& sha256) {
    if (sha256.size() <= 16) {
        return sha256;
    }
    return fmt::format("{}...", sha256.substr(0, 16));
}

std::string describe_saves(const CardScan& scan) {
    if (scan.saves.empty()) {
        std::string text = "No Twilight Princess save found.";
        if (!scan.other_region_saves.empty()) {
            text += fmt::format(" Found {} {} save(s) instead - check the Region setting.",
                scan.other_region_saves.size(), scan.other_region_saves.front().game);
        }
        return text;
    }

    std::string text = fmt::format("{} save{}: ", scan.saves.size(),
        scan.saves.size() == 1 ? std::string{} : std::string{"s"});
    for (size_t i = 0; i < scan.saves.size(); ++i) {
        const auto& save = scan.saves[i];
        if (i > 0) {
            text += "; ";
        }
        text += fmt::format("{} ({} bytes", save.filename, save.size);
        if (save.hashed) {
            text += fmt::format(", sha256 {}", short_hash(save.sha256()));
        }
        text += ")";
    }
    if (!scan.ignored.empty()) {
        text += fmt::format(" - {} other .gci file(s) ignored", scan.ignored.size());
    }
    return text;
}

void apply_scan(const CardReport& report) {
    if (!report.problem().empty()) {
        g_card_text = report.problem();
        g_saves_text.clear();
        return;
    }

    g_card_text = fmt::format("Card folder: {}", path_to_utf8(report.location.folder));
    g_saves_text = describe_saves(report.scan);
}

void render() {
    if (!g_panel.built) {
        return;
    }

    /* The sync engine adds or replaces files; rescan once when a run completes. */
    if (g_panel.generation != sync::generation()) {
        g_panel.generation = sync::generation();
        if (environment().ready()) {
            apply_scan(scan_configured_card(false));
        }
    }

    set_text(g_panel.status, status_text(), g_panel.statusCache);
    set_text(g_panel.detail, config().describe(), g_panel.detailCache);
    set_text(g_panel.message, g_message, g_panel.messageCache);
    set_text(g_panel.card, g_card_text, g_panel.cardCache);
    set_text(g_panel.saves, g_saves_text, g_panel.savesCache);
}

bool is_sync_busy(ModContext*, void*) {
    return sync::busy();
}

void add_button(
    UiElementHandle pane, const char* label, UiPressedFn on_pressed,
    UiPredicateFn is_disabled = nullptr) {
    UiControlDesc desc = UI_CONTROL_DESC_INIT;
    desc.kind = UI_CONTROL_BUTTON;
    desc.label = label;
    desc.binding = UI_BINDING_CALLBACKS;
    desc.on_pressed = on_pressed;
    desc.is_disabled = is_disabled;
    check(svc_ui->pane_add_control(mod_ctx, pane, &desc, nullptr), label);
}

void add_string(UiElementHandle pane, Field field, const char* label, int32_t maxLength) {
    UiControlDesc desc = UI_CONTROL_DESC_INIT;
    desc.kind = UI_CONTROL_STRING;
    desc.label = label;
    desc.binding = UI_BINDING_CONFIG_VAR;
    desc.config_var = config().handle(field);
    desc.max_length = maxLength;
    check(svc_ui->pane_add_control(mod_ctx, pane, &desc, nullptr), label);
}

void add_toggle(UiElementHandle pane, Field field, const char* label) {
    UiControlDesc desc = UI_CONTROL_DESC_INIT;
    desc.kind = UI_CONTROL_TOGGLE;
    desc.label = label;
    desc.binding = UI_BINDING_CONFIG_VAR;
    desc.config_var = config().handle(field);
    check(svc_ui->pane_add_control(mod_ctx, pane, &desc, nullptr), label);
}

void add_number(
    UiElementHandle pane, Field field, const char* label, int64_t min, int64_t max, int64_t step,
    const char* suffix) {
    UiControlDesc desc = UI_CONTROL_DESC_INIT;
    desc.kind = UI_CONTROL_NUMBER;
    desc.label = label;
    desc.binding = UI_BINDING_CONFIG_VAR;
    desc.config_var = config().handle(field);
    desc.min = min;
    desc.max = max;
    desc.step = step;
    desc.suffix = suffix;
    check(svc_ui->pane_add_control(mod_ctx, pane, &desc, nullptr), label);
}

void add_region_dropdown(UiElementHandle pane) {
    static const char* const kOptions[kRegionCount] = {
        "USA",
        "EUR",
        "JAP",
    };

    UiControlDesc desc = UI_CONTROL_DESC_INIT;
    desc.kind = UI_CONTROL_DROPDOWN;
    desc.label = "Region";
    desc.binding = UI_BINDING_CONFIG_VAR;
    desc.config_var = config().handle(Field::Region);
    desc.options = kOptions;
    desc.option_count = kRegionCount;
    check(svc_ui->pane_add_control(mod_ctx, pane, &desc, nullptr), "Region");
}

void on_check_pressed(ModContext*, void*) {
    const std::string missing = config().missing_fields();
    if (missing.empty()) {
        set_message(fmt::format("Configuration OK: {}", config().describe()));
        mods::log::info("configuration check passed ({})", config().describe());
    } else {
        set_message(fmt::format("Missing or empty settings: {}.", missing));
        mods::log::warn("configuration check failed: missing {}", missing);
    }
    render();
}

void on_scan_pressed(ModContext*, void*) {
    if (!environment().ready()) {
        set_message("The mod data folder is unavailable, so saves cannot be scanned.");
        render();
        return;
    }

    const CardReport report = scan_configured_card(true);
    apply_scan(report);

    if (!report.problem().empty()) {
        set_message(report.problem());
    } else if (!report.scan.error.empty()) {
        set_message(report.scan.error);
    } else if (report.scan.saves.empty()) {
        set_message(fmt::format("No Twilight Princess save found for {}.", report.game_id));
    } else {
        set_message(fmt::format(
            "Scanned {} save(s) for {}.", report.scan.saves.size(), report.game_id));
    }
    render();
}

void on_backup_pressed(ModContext*, void*) {
    if (!environment().ready()) {
        set_message("The mod data folder is unavailable, so saves cannot be backed up.");
        render();
        return;
    }

    const CardReport report = scan_configured_card(true);
    apply_scan(report);

    if (!report.problem().empty()) {
        set_message(report.problem());
        render();
        return;
    }
    if (!report.scan.error.empty()) {
        set_message(report.scan.error);
        render();
        return;
    }
    if (report.scan.saves.empty()) {
        set_message(fmt::format("No Twilight Princess save found for {}.", report.game_id));
        render();
        return;
    }

    size_t created = 0;
    size_t existing = 0;
    std::string first_error;
    for (const auto& save : report.scan.saves) {
        if (!save.hashed) {
            if (first_error.empty()) {
                first_error = fmt::format("could not hash '{}'", save.filename);
            }
            continue;
        }

        const BackupResult backup = create_backup(save.path, save.sha256(), save.size);
        if (!backup.ok) {
            if (first_error.empty()) {
                first_error = backup.error;
            }
            continue;
        }
        if (backup.created) {
            ++created;
        } else {
            ++existing;
        }

        std::string prune_error;
        if (!prune_backups(save.filename, kBackupsToKeep, &prune_error)) {
            mods::log::warn("unable to prune old backups: {}", prune_error);
        }
    }

    if (!first_error.empty()) {
        set_message(fmt::format("Backup failed: {}.", first_error));
    } else {
        set_message(fmt::format(
            "Backed up {} save(s) to the mod data folder ({} already present).", created, existing));
    }
    render();
}

void on_sync_pressed(ModContext*, void*) {
    sync::start(sync::Mode::Normal);
    render();
}

void on_force_push(ModContext*, UiDialogHandle, void*) {
    sync::start(sync::Mode::Push);
    render();
}

void on_force_pull(ModContext*, UiDialogHandle, void*) {
    sync::start(sync::Mode::Pull);
    render();
}

void on_dialog_dismissed(ModContext*, UiDialogHandle, void*) {}

void on_push_pressed(ModContext*, void*) {
    if (sync::busy()) {
        return;
    }

    UiDialogAction actions[2] = {UI_DIALOG_ACTION_INIT, UI_DIALOG_ACTION_INIT};
    actions[0].label = "Cancel";
    actions[0].on_pressed = &on_dialog_dismissed;
    actions[1].label = "Push";
    actions[1].on_pressed = &on_force_push;

    UiDialogDesc dialog = UI_DIALOG_DESC_INIT;
    dialog.title = "Push local saves?";
    dialog.body_rml =
        "This uploads the local save(s) and overwrites the copy in the cloud repository. "
        "The repository keeps a history, but other devices will receive this copy next time.";
    dialog.variant = UI_DIALOG_WARNING;
    dialog.actions = actions;
    dialog.action_count = 2;
    check(svc_ui->dialog_push(mod_ctx, &dialog, nullptr), "push confirmation");
}

void on_pull_pressed(ModContext*, void*) {
    if (sync::busy()) {
        return;
    }

    if (game::save_loaded()) {
        set_message(
            "A save is open in Dusklight. Close and relaunch Dusklight before pulling save data.");
        render();
        return;
    }

    UiDialogAction actions[2] = {UI_DIALOG_ACTION_INIT, UI_DIALOG_ACTION_INIT};
    actions[0].label = "Cancel";
    actions[0].on_pressed = &on_dialog_dismissed;
    actions[1].label = "Pull";
    actions[1].on_pressed = &on_force_pull;

    UiDialogDesc dialog = UI_DIALOG_DESC_INIT;
    dialog.title = "Pull cloud saves?";
    dialog.body_rml =
        "This replaces the local save(s) with the copy in the cloud repository. The existing file "
        "is backed up in the mod data folder first. Restart Dusklight after the pull so it reloads "
        "the save data.";
    dialog.variant = UI_DIALOG_WARNING;
    dialog.actions = actions;
    dialog.action_count = 2;
    check(svc_ui->dialog_push(mod_ctx, &dialog, nullptr), "pull confirmation");
}

ModResult build(ModContext*, UiElementHandle panel, void*, ModError*) {
    g_panel = PanelState{};

    check(svc_ui->pane_add_section(mod_ctx, panel, "Status"), "status section");
    check(svc_ui->pane_add_text(mod_ctx, panel, status_text().c_str(), &g_panel.status),
        "status row");
    check(svc_ui->pane_add_text(mod_ctx, panel, "", &g_panel.detail), "summary row");
    check(svc_ui->pane_add_text(mod_ctx, panel, g_message.c_str(), &g_panel.message), "message row");
    add_button(panel, "Check configuration", &on_check_pressed);

    check(svc_ui->pane_add_section(mod_ctx, panel, "Save data"), "save section");
    if (environment().ready()) {
        const CardReport report = scan_configured_card(false);
        apply_scan(report);
    } else {
        g_card_text = "The mod data folder is unavailable.";
        g_saves_text.clear();
    }
    check(svc_ui->pane_add_text(mod_ctx, panel, g_card_text.c_str(), &g_panel.card), "card row");
    check(svc_ui->pane_add_text(mod_ctx, panel, g_saves_text.c_str(), &g_panel.saves), "saves row");
    add_button(panel, "Scan saves", &on_scan_pressed);
    add_button(panel, "Back up saves now", &on_backup_pressed);
    add_region_dropdown(panel);
    add_string(panel, Field::CardDir, "Card folder override", 1024);
    check(svc_ui->pane_add_text(mod_ctx, panel,
              "Leave the card folder empty to use the folder for the selected region. Choose it "
              "explicitly when Dusklight stores its data in a non-default location.",
              nullptr),
        "card folder note");

    check(svc_ui->pane_add_section(mod_ctx, panel, "Cloud sync"), "cloud sync section");
    add_button(panel, "Sync now", &on_sync_pressed, &is_sync_busy);
    add_button(panel, "Push local save", &on_push_pressed, &is_sync_busy);
    add_button(panel, "Pull cloud save", &on_pull_pressed, &is_sync_busy);
    check(svc_ui->pane_add_text(mod_ctx, panel,
              "Sync now pulls newer cloud saves and pushes local changes. Push and Pull are "
              "forced copies and replace the other side. Backups stay in the mod data folder.",
              nullptr),
        "cloud sync note");

    check(svc_ui->pane_add_section(mod_ctx, panel, "GitHub"), "github section");
    add_string(panel, Field::RepoOwner, "Repository owner", 100);
    add_string(panel, Field::RepoName, "Repository name", 100);
    add_string(panel, Field::Branch, "Branch", 100);
    add_string(panel, Field::Token, "Access token", 255);
    check(svc_ui->pane_add_text(mod_ctx, panel,
              "The token is saved in plain text in config.json. Set the DUSKLIGHT_CLOUD_TOKEN "
              "environment variable to use a token that is never written to disk.",
              nullptr),
        "token note");

    check(svc_ui->pane_add_section(mod_ctx, panel, "Automation"), "automation section");
    add_toggle(panel, Field::AutoPullOnStart, "Pull newer saves at startup");
    add_toggle(panel, Field::AutoPushOnSave, "Push after saving in game");
    add_number(panel, Field::PollSeconds, "Change check interval", kMinPollSeconds,
        kMaxPollSeconds, 5, " s");

    g_panel.built = true;
    g_panel.generation = sync::generation();
    render();
    return MOD_OK;
}

ModResult update(ModContext*, void*, ModError*) {
    render();
    return MOD_OK;
}

const UiModsPanelDesc kPanelDesc = [] {
    UiModsPanelDesc desc = UI_MODS_PANEL_DESC_INIT;
    desc.build = &build;
    desc.update = &update;
    return desc;
}();

} // namespace

ModResult register_panel() {
    const ModResult result = svc_ui->register_mods_panel(mod_ctx, &kPanelDesc);
    if (result != MOD_OK) {
        mods::log::error("unable to register the settings panel ({})", static_cast<int>(result));
    }
    return result;
}

void set_status(const std::string& status) {
    g_status = status;
}

void set_message(const std::string& message) {
    g_message = message;
}

} // namespace cloud_sync::ui

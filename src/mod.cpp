#include "config.hpp"
#include "file_io.hpp"
#include "game.hpp"
#include "paths.hpp"
#include "sync.hpp"
#include "ui_panel.hpp"

#include "mods/service.hpp"
#include "mods/svc/host.h"
#include "mods/svc/http.h"
#include "mods/svc/log.hpp"
#include "mods/svc/ui.h"

DEFINE_MOD();

IMPORT_SERVICE(HostService, svc_host);
IMPORT_SERVICE(ConfigService, svc_config);
IMPORT_SERVICE(UiService, svc_ui);
IMPORT_SERVICE(LogService, svc_log);
IMPORT_SERVICE(HttpService, svc_http);

extern "C" {

MOD_EXPORT ModResult mod_initialize(ModError* out_error) {
    ModResult result = cloud_sync::environment().initialize();
    if (result != MOD_OK) {
        return mods::set_error(out_error, result, "Unable to locate the mod data folder.");
    }

    result = cloud_sync::config().register_vars();
    if (result != MOD_OK) {
        return mods::set_error(out_error, result, "Unable to register the mod settings.");
    }

    result = cloud_sync::game::initialize();
    if (result != MOD_OK) {
        return mods::set_error(out_error, result, "Unable to watch save events.");
    }

    result = cloud_sync::sync::initialize();
    if (result != MOD_OK) {
        return mods::set_error(out_error, result, "Unable to prepare the cloud sync engine.");
    }

    result = cloud_sync::ui::register_panel();
    if (result != MOD_OK) {
        return mods::set_error(out_error, result, "Unable to register the settings panel.");
    }

    mods::log::info("cloud save sync {} ready on Dusklight {}", svc_host->mod_version(mod_ctx),
        svc_host->version != nullptr ? svc_host->version : "unknown");
    mods::log::info("data folder: {}", cloud_sync::path_to_utf8(cloud_sync::environment().data_dir()));
    return MOD_OK;
}

MOD_EXPORT ModResult mod_update(ModError*) {
    return MOD_OK;
}

MOD_EXPORT ModResult mod_shutdown(ModError*) {
    cloud_sync::sync::shutdown();
    cloud_sync::game::shutdown();
    mods::log::info("cloud save sync stopped");
    return MOD_OK;
}

} // extern "C"

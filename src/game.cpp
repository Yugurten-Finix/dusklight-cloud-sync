#include "game.hpp"

#include "mods/service.hpp"
#include "mods/svc/log.hpp"
#include "mods/svc/save.h"

IMPORT_OPTIONAL_SERVICE(SaveService, svc_save);

namespace cloud_sync::game {
namespace {

SaveObserverHandle g_observer = 0;
bool g_save_loaded = false;

void on_save_event(ModContext*, uint32_t /*slot*/, void*) {
    if (!g_save_loaded) {
        g_save_loaded = true;
        mods::log::info("a save is active; pulls are blocked until Dusklight is relaunched");
    }
}

} // namespace

ModResult initialize() {
    g_save_loaded = false;
    g_observer = 0;

    if (svc_save == nullptr) {
        mods::log::info("the save service is unavailable; save-open detection is disabled");
        return MOD_OK;
    }

    const ModResult result =
        svc_save->observe_saves(mod_ctx, &on_save_event, &on_save_event, &on_save_event, nullptr,
            &g_observer);
    if (result != MOD_OK) {
        g_observer = 0;
        mods::log::warn("unable to watch save events ({}); pulls will not be blocked",
            static_cast<int>(result));
    }
    return MOD_OK;
}

void shutdown() {
    if (g_observer != 0 && svc_save != nullptr) {
        svc_save->unobserve_saves(mod_ctx, g_observer);
    }
    g_observer = 0;
    g_save_loaded = false;
}

bool service_available() {
    return svc_save != nullptr;
}

bool save_loaded() {
    return g_save_loaded;
}

} // namespace cloud_sync::game

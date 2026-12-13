#pragma once

#include <mods/api.h>

#include <cstdint>

namespace cloud_sync::game {

/*
 * Optional SaveService hook: remembers whether a save has been created, loaded or written this
 * session. Pulling while a save is open would overwrite the file the game still has in memory, so
 * the sync engine refuses it until Dusklight is relaunched.
 */
ModResult initialize();
void shutdown();

bool service_available();
bool save_loaded();

} // namespace cloud_sync::game

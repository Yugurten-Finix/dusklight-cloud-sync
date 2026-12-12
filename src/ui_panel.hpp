#pragma once

#include <mods/api.h>

#include <string>

namespace cloud_sync::ui {

/*
 * Registers the mod's panel inside the host Mods window. Settings controls bind directly to the
 * ConfigService vars; the status rows are refreshed every frame while the panel is visible.
 */
ModResult register_panel();

/* Short state shown on the status row, e.g. "Idle" or "Syncing". */
void set_status(const std::string& status);

/* Result of the last user action, shown below the status and configuration summary. */
void set_message(const std::string& message);

} // namespace cloud_sync::ui

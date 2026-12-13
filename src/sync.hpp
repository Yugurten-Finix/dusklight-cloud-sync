#pragma once

#include <mods/api.h>

#include <cstdint>

namespace cloud_sync::sync {

enum class Mode {
    Normal, /* pull what changed remotely, push what changed locally, stop on conflicts */
    Push,   /* overwrite the repository with the local save(s) */
    Pull,   /* overwrite the local save(s) with the repository copy */
};

/* Prepares the engine. Safe to call once from mod_initialize. */
ModResult initialize();

/* Cancels any request and drops the in-memory plan. */
void shutdown();

/*
 * Starts a sync. All work is asynchronous and reported through the panel status/message rows.
 * Calling this while a sync is running does nothing.
 */
void start(Mode mode);

bool busy();

/*
 * Bumped whenever a run finishes or fails. The panel uses it to rescan the card row after the
 * engine has added or replaced a file.
 */
uint64_t generation();

} // namespace cloud_sync::sync

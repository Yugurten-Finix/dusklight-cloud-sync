# AGENTS.md — Dusklight Cloud Save Sync Mod

## Project Goal
Native C++20 Dusklight mod that syncs Twilight Princess GameCube saves (`.gci`) across Windows, Linux, and Android using a private GitHub repository via the GitHub Contents REST API.

## Critical Reference Paths
- `dusklight/` is an auto-fetched reference checkout. **NEVER modify files inside `dusklight/`.**
- Before writing or changing any Dusklight API call, read the real definitions in `dusklight/docs/modding.md` and the service headers inside `dusklight/` (especially `mods/svc/http.hpp`, `mods/svc/host.h`, `mods/svc/config.h`, `mods/svc/ui.h`, and `mods/svc/log.hpp`).

## Build & Verify Commands
- Configure: `cmake -B build -DCMAKE_EXPORT_COMPILE_COMMANDS=ON`
- Build: `cmake --build build`
- Output bundle: `build/mods/*.dusk`
- Always run `cmake --build build` after code changes and fix all compiler errors/warnings before finishing.

## Architecture Constraints
- **Services-only mod:** Do NOT enable the `game` feature in `CMakeLists.txt` (keep `fmt` only) so the mod stays compatible across Dusklight versions.
- **Non-blocking network I/O:** Use Dusklight's async `HttpService` (`mods/svc/http.hpp`). Never add `libcurl`, OpenSSL, or blocking sockets; never block the game thread.
- **Zero extra external dependencies:** Implement Base64 and SHA-256 cleanly in small local C++ headers (or use headers already bundled in `dusklight/` if present).
- **Save safety rules:**
  1. Keep `sync_state.json` and `.gci` backups strictly inside `HostService::data_dir()`, NEVER inside `Card A/`.
  2. Always back up the existing local `.gci` before overwriting it on pull.
  3. On push, upload `saves/<filename>.gci` first, then update `manifest.json` second.
  4. On pull, verify `sha256(downloaded_bytes) == manifest.sha256` before touching the local `.gci`.
  5. Use 3-way hash comparison (`local_hash`, `remote_hash`, `last_synced_hash`) — never rely on file `mtime` alone.
- **Cross-platform:** Must compile cleanly for Windows (MSVC), Linux (GCC/Clang), and Android (NDK `aarch64`) in GitHub Actions. Avoid OS-specific APIs unless cleanly guarded with `#ifdef`.
- **Secrets:** Never hardcode GitHub tokens or personal repo credentials anywhere in source files. Read them at runtime via `ConfigService`.

# Dusklight Cloud Save Sync

A [Dusklight](https://github.com/TwilitRealm/dusklight) mod that keeps Twilight Princess
GameCube save files in sync across Windows, Linux and Android through a private GitHub
repository.

The mod works with the GCI save folder (`Card A`) that Dusklight uses for GameCube memory
cards. Saves are matched by region (`GZ2E` USA, `GZ2P` EUR, `GZ2J` JAP) and compared with a
three-way hash (local, remote, last synced), so an out-of-date client never silently
overwrites newer progress.

## Features

- Discovers the active `Card A` folder (or a custom folder override) and validates GCI
  headers the same way Dusklight/Aurora does.
- SHA-256 hashing of saves, with Base64 and JSON handling implemented locally, so the mod
  has no dependencies beyond Dusklight itself.
- Three-way sync (local / remote / last synced) over the GitHub Contents and GraphQL APIs,
  with force push and force pull actions and clear conflict reporting.
- Timestamped backups in the mod data folder (`backups/<save>/`), pruned to the 20 newest.
  Every pull backs up the local save before replacing it.
- Pulls are refused while a save is open in Dusklight, because the game would keep using the
  old file; restart Dusklight after a pull.
- Settings panel with region, repository, branch, token, and sync buttons.

Automatic pull at startup, push-after-save and change polling are still to come; the panel's
**Sync now**, **Push local save** and **Pull cloud save** buttons cover manual syncing today.

## Build

```sh
cmake -B build
cmake --build build
```

The result is `build/mods/dusklight_cloud_sync.dusk`. Install it in the game's mods folder:

- Windows: `%APPDATA%\TwilitRealm\Dusklight\mods`
- Linux: `~/.local/share/TwilitRealm/Dusklight/mods`
- macOS: `~/Library/Application Support/TwilitRealm/Dusklight/mods`

During development, rebuild, copy the `.dusk` file into that folder and click **Reload** in
the in-game mod manager.

> [!IMPORTANT]
> A mod built locally only works on your own platform. Use the cross-platform bundle from
> GitHub Actions for distribution.

## Configuration

Open the mod settings in Dusklight and fill in:

| Setting | Description |
| --- | --- |
| Region | Game region of your copy of Twilight Princess. |
| Card folder override | Optional. Leave empty to use the region's `Card A` folder. |
| Repository owner / name | The private GitHub repository that stores saves. |
| Branch | Branch used for sync (defaults to `main`). |
| Access token | Fine-grained PAT with read/write access to the repository contents. |
| Pull newer saves at startup | Pull remote saves when Dusklight starts (later milestone). |
| Push after saving in game | Push after the game writes a save (later milestone). |
| Change check interval | How often to poll for changes (later milestone). |

The token is stored in Dusklight's plain-text `config.json`. To keep it off disk, set the
`DUSKLIGHT_CLOUD_TOKEN` environment variable instead; it takes precedence over the saved
value.

## GitHub Actions

The included workflow builds the mod for Windows (AMD64 & ARM64), macOS (Apple Silicon &
Intel), Linux (x86_64 & aarch64) and Android (aarch64), then merges the per-platform builds
into a single `.dusk` bundle (artifact `mod-combined`). Pushing a tag creates a release with
the combined bundle.

## Updating Dusklight

Change the `DUSKLIGHT_VERSION` line in `CMakeLists.txt` to a new release tag or commit, then
reconfigure. The pinned Dusklight checkout is fetched into `dusklight/` and is used for
reference only.

## For Dusklight developers

Point the build at an existing checkout instead of fetching one:

```sh
cmake -B build -DDUSKLIGHT_DIR=~/path/to/dusklight
```

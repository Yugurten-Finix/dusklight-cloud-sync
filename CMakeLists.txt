cmake_minimum_required(VERSION 3.26)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if (NOT DEFINED CMAKE_BUILD_TYPE AND NOT DEFINED ENV{CMAKE_BUILD_TYPE})
    set(CMAKE_BUILD_TYPE "RelWithDebInfo" CACHE STRING "Build type")
endif ()

project(dusklight_cloud_sync VERSION 0.1.0 LANGUAGES CXX)

# The Dusklight version to build against: a release tag (e.g. "v2.0.0") or a commit SHA.
if (NOT DUSKLIGHT_VERSION)
    set(DUSKLIGHT_VERSION "v2.0.2")
endif ()
# Fetches the Dusklight sources into ./dusklight and provides DUSKLIGHT_DIR.
# Use -DDUSKLIGHT_DIR= to point at an existing Dusklight checkout.
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/FetchDusklight.cmake")
add_subdirectory("${DUSKLIGHT_DIR}/sdk" dusklight-sdk EXCLUDE_FROM_ALL)

configure_file(mod.json.in "${CMAKE_CURRENT_BINARY_DIR}/mod.json" @ONLY NEWLINE_STYLE LF)

# Services-only mod: `fmt` drives mods/svc/log.hpp. The `game` feature stays off so the
# bundle works on every Dusklight build (no game symbols, no host link stub).
add_mod(dusklight_cloud_sync
        FEATURES fmt
        SOURCES
            src/mod.cpp
            src/config.cpp
            src/sha256.cpp
            src/base64.cpp
            src/file_io.cpp
            src/paths.cpp
            src/card.cpp
            src/backup.cpp
            src/json.cpp
            src/manifest.cpp
            src/state.cpp
            src/github.cpp
            src/game.cpp
            src/sync.cpp
            src/ui_panel.cpp
        MOD_JSON "${CMAKE_CURRENT_BINARY_DIR}/mod.json"
        RES_DIR res            # mod resources (icon/banner when present)
)

# sdk/include/mods/meta.hpp tags its static metadata records with no_sanitize("address"), which
# GCC ignores on variables and reports as -Wattributes noise on every translation unit that
# includes the service headers. Keep our own build warning-free without touching the SDK.
if (CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(dusklight_cloud_sync PRIVATE -Wno-attributes)
endif ()

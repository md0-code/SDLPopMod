# SDLPopMod

SDLPopMod is a mod/custom levels management layer for SDLPoP (the open-source Prince of Persia 1 engine). It adds catalog browsing, metadata storage, mod download and extraction, and save-file switching so custom level sets can be discovered and launched with less manual setup.

## Purpose

The project is intended to integrate with an SDLPoP checkout and provide a smoother workflow for:

- fetching mod metadata from a remote catalog
- storing mod information locally for browsing and search
- downloading and extracting mod archives safely
- tracking downloaded mods and play history
- swapping save data between the base game and individual mods

## Features

- XML catalog parsing for SDLPoP mod metadata
- local database for search, sorting, download state, and play counts
- archive validation and safe extraction checks
- automatic handling for per-mod save data
- SDL-based UI hook for browsing and selecting mods from inside the game
- patch-based integration with an upstream SDLPoP checkout

Open **Custom Levels** from the pause menu. **Generate a level** starts a new level at level 2, using the selected difficulty (easy, normal, hard or expert). **Generate a campaign** starts a twelve-level campaign from the title, progressing from easy to expert. Each replaces the previous set and its saves in its own slot. Return to this menu to replay either set or select **Original game**.

Choose **Browse catalog** to search with **F3**, sort with **Left/Right**, or filter installed sets with **Tab**. **Enter** opens a set's details. Scroll with **Up/Down**, use **F2** for screenshots, or press **Enter** again to install or play.

A set downloads only when you choose it. When PoPOT asks for browser verification, **Download** (Enter in a missing set's details) opens that ZIP in your browser instead, and keeps doing so for 15 minutes. **O** opens the selected ZIP, the PNG in a screenshot preview, or `mods.xml` in an empty catalog. Keep the original filename in Downloads. The game checks for finished files every eight seconds. Set `SDLPOPMOD_IMPORT_DIR` before launch to import from another folder.

## License

This project is licensed under the GNU General Public License v3.0 (GPL-3.0).

If you publish or distribute this repository, add a top-level `LICENSE` file containing the GPL-3.0 text so GitHub can detect the license automatically.

## Requirements

### Core tools

- CMake 3.23 or newer for the provided presets
- a C11 compiler
- Ninja
- Git
- libcurl

### Runtime and integration dependencies

- SDL2
- SDL2_image

On Windows, the project is set up to work with vcpkg. On Linux, you can use either system packages or vcpkg, as long as CMake can resolve the required libraries.

## Installation

If you want a prebuilt package, download the archive for your platform from the repository's GitHub Releases page and extract it.

To build from source, clone the repository:

```bash
git clone https://github.com/<your-user>/SDLPopMod.git
cd SDLPopMod
```

Install the required build dependencies for your platform.

### Linux example

Install CMake, Ninja, Git, a C compiler, curl development headers, SDL2, and SDL2_image using your package manager.

Example package names on Debian/Ubuntu:

```bash
sudo apt install build-essential cmake ninja-build git curl libcurl4-openssl-dev libsdl2-dev libsdl2-image-dev pkg-config
```

### Windows example

- Install Visual Studio Build Tools with C/C++ support
- Install CMake and Git
- Install or configure vcpkg, and make sure `VCPKG_ROOT` is available

## Build

You can build SDLPopMod through the helper scripts in `scripts/`.

### Option 1: Linux helper script

The Linux build script can build and package the project, and can also prepare an integrated SDLPoP checkout under `build/integrated-sdlpop/SDLPoP`.

```bash
./scripts/build-linux.sh
./scripts/build-linux.sh rebuild dist
./scripts/build-linux.sh dist --configuration Release
```

Default output directories:

- Debug build: `build/default`
- Release build: `build/release`
- integrated SDLPoP checkout: `build/integrated-sdlpop/SDLPoP`

Release packaging creates archives in `dist/releases/` by default.

These release archives are the same kind of distribution packages that can be published on GitHub Releases for download.

### Option 2: Windows helper script

PowerShell entry point:

```powershell
.\scripts\build-win.ps1
.\scripts\build-win.ps1 rebuild dist
.\scripts\build-win.ps1 dist -Configuration Release
```

The Windows workflow expects vcpkg-backed dependency resolution and builds into `build\vcpkg-debug` by default.

When packaging is enabled, the generated archive is suitable for publishing on GitHub Releases as a downloadable distribution package.

## Project Layout

- `src/`: core libraries, downloader, database, save handling, and UI integration
- `scripts/`: Linux and Windows build helpers
- `sdlpop_patch/`: patches applied to the upstream SDLPoP source tree
- `build/integrated-sdlpop/SDLPoP/`: disposable integrated checkout used by the helper scripts

## Notes

- The integrated SDLPoP checkout under `build/` is treated as disposable by the build scripts.
- Packaging builds disable the standalone shared library and embed the SDLPopMod sources into the integrated SDLPoP build.

# SDLPopMod — Detailed Implementation Plan

## Table of Contents

1. [Overview and Goals](#1-overview-and-goals)
2. [Architecture Decision: Non-Invasive Integration Strategy](#2-architecture-decision-non-invasive-integration-strategy)
3. [Repository and Directory Structure](#3-repository-and-directory-structure)
4. [Technology Stack and Dependencies](#4-technology-stack-and-dependencies)
5. [Data Sources and Scraping Layer](#5-data-sources-and-scraping-layer)
6. [Database Schema](#6-database-schema)
7. [Download and Extraction Pipeline](#7-download-and-extraction-pipeline)
8. [UI Layer: In-Menu Mod List](#8-ui-layer-in-menu-mod-list)
9. [SDLPoP Integration — Hook Mechanism](#9-sdlpop-integration--hook-mechanism)
10. [Save Game Management](#10-save-game-management)
11. [SDLPoP.ini and Levelset Configuration](#11-sdlpopini-and-levelset-configuration)
12. [Build System Integration](#12-build-system-integration)
13. [Module-by-Module Implementation Details](#13-module-by-module-implementation-details)
14. [Security Considerations](#14-security-considerations)
15. [Phased Implementation Roadmap](#15-phased-implementation-roadmap)
16. [Open Questions / Future Extensions](#16-open-questions--future-extensions)

---

## 1. Overview and Goals

**SDLPopMod** (`sdlpopmod`) is an extension to the [SDLPoP](https://github.com/NagyD/SDLPoP) Prince of Persia remake that adds an in-game mod catalogue, browser, downloader, and save manager. It is implemented as a companion module that integrates with SDLPoP **without modifying any existing SDLPoP `.c` or `.h` source files**. It survives upstream SDLPoP updates because the only shared artifact is:

- A two-line addition to `CMakeLists.txt` (optionally delivered as a patch file)
- A set of new source files compiled alongside SDLPoP

### Functional Requirements

| # | Requirement |
|---|-------------|
| R1 | Scrape and mirror all mods from `https://www.popot.org/xml/mods.xml` (the official machine-readable feed) |
| R2 | Download ZIP archives and screenshots; unpack to a local `mods/` folder with per-mod subdirectories |
| R3 | Maintain a local SQLite database of mod metadata, play counts, and last-play timestamps |
| R4 | Add a "**Custom Levels**" entry to SDLPoP's existing main/pause menu that opens a list of all locally stored mods, ordered by release date (descending), showing title, installed marker, last-played date, release date, and description |
| R5 | Allow the player to select and activate a mod directly from the in-menu list; the list is rendered within the existing menu flow, not as a separate screen |
| R6 | Maintain per-mod save game slots, swapped in/out transparently when a mod is selected or the player returns to the menu |

### Non-Functional Requirements

| # | Requirement |
|---|-------------|
| NR1 | **Zero source modification** of SDLPoP — patches touch only `CMakeLists.txt` |
| NR2 | Survives future SDLPoP releases; hook is resilient to changes in game logic |
| NR3 | Polite scraping: respects `mods.xml` as the primary data source; HTML scraping is fallback only |
| NR4 | Graceful degradation: if the network is unavailable, already-downloaded mods still work |
| NR5 | Cross-platform: Linux, Windows, macOS (SDL2 handles portability) |

---

## 2. Architecture Decision: Non-Invasive Integration Strategy

### Constraint Analysis

SDLPoP is a single-executable C application. "Not touching source files" rules out direct function-body edits. However, several standard C/CMake techniques allow safe injection:

### Chosen Approach: Menu-Integrated Hook via `SDL_RenderPresent` Override + Event Filter

The goal is to embed "Custom Levels" seamlessly into SDLPoP's existing main menu and pause menu, rather than launching a separate mod browser screen. The integration uses two complementary techniques:

1. **`SDL_RenderPresent` override** — Our hook file provides a strong symbol for `SDL_RenderPresent`. After forwarding the call to the real implementation (resolved via `dlsym(RTLD_NEXT, ...)` on Linux/macOS), the override draws the "Custom Levels" menu item when the game is on the main or pause menu. When the user activates "Custom Levels", the same override renders the mod list view directly, using SDLPoP's existing SDL_Renderer — no window switch, no separate screen.

2. **`SDL_SetEventFilter`** — A global event filter registered via a `__attribute__((constructor))` function intercepts keyboard/gamepad events to handle navigation within the "Custom Levels" list (scrolling, selection, back) and suppresses events that would otherwise fall through to SDLPoP's own menu handler while the mod list is active.

The mod list is rendered as a simple text-based interface that matches the aesthetic of SDLPoP's menus — same color palette, same rendering context. This makes it feel like a natural extension of the game's UI rather than a bolted-on external tool.

**Advantages:**
- `__attribute__((constructor))` is supported on GCC (Linux), Clang (macOS/Linux), and MSVC equivalents (`#pragma section(".CRT$XCU")`).
- The mod list lives inside the same rendering pass as the menu — no full-screen takeover, no separate event loop.
- No linker wrapping (`--wrap`) needed, avoiding fragility to symbol name changes.
- If SDLPoP's menu changes, only the position/offset constants in the hook need updating.

### Alternative Considered (and Rejected): Standalone Companion App

A fully separate executable (a "launcher") was also evaluated. While it would be even more decoupled, it cannot provide an **in-game** menu experience — the player would need to exit SDLPoP and use a separate application. Rejected.

### Alternative Considered (and Rejected): Separate Full-Screen Mod Browser

An earlier design called for a dedicated SDL2-rendered mod browser with screenshot grids, filter bars, and a detail panel — essentially a full application screen replacing SDLPoP's display. This was rejected in favor of embedding the mod list directly within the existing menu flow. The separate browser approach created a jarring context switch; the menu-integrated list is simpler, more cohesive, and requires less UI code.

### Alternative Considered (and Rejected): `LD_PRELOAD` / Dynamic Library Shim

This approach (preloading a shared library to override SDL2 symbols) works on Linux but is fragile on Windows and macOS, and is harder to package. Ruled out on portability grounds.

---

## 3. Repository and Directory Structure

```
sdlpopmod/                              ← root of this extension
│
├── CMakeLists.txt                      ← standalone build for sdlpopmod tooling
├── sdlpop_patch/
│   ├── CMakeLists.patch                ← the ONE patch to SDLPoP's build system
│   └── apply_patch.sh                  ← helper script to apply the patch
│
├── src/
│   ├── sdlpopmod_hook.c                ← __attribute__((constructor)) + event filter
│   ├── sdlpopmod_hook.h
│   ├── scraper.c                       ← mods.xml fetch + parse
│   ├── scraper.h
│   ├── database.c                      ← SQLite3 operations
│   ├── database.h
│   ├── downloader.c                    ← libcurl download + libzip extraction
│   ├── downloader.h
│   ├── ui.c                            ← SDL2 mod browser UI
│   ├── ui.h
│   ├── saves.c                         ← per-mod save slot management
│   ├── saves.h
│   ├── ini_manager.c                   ← SDLPoP.ini read/write
│   ├── ini_manager.h
│   └── launcher.c                      ← standalone fallback launcher
│
└── third_party/
    ├── sqlite3.c                       ← amalgamation, bundled to avoid dep
    └── sqlite3.h
```

### Runtime Data Directory

At startup, `sdlpopmod` resolves a data directory. Priority order:

1. `$SDLPOPMOD_DATA` environment variable (if set)
2. `./sdlpopmod_data/` relative to the SDLPoP executable (recommended for portable installations)
3. `$XDG_DATA_HOME/sdlpop-sdlpopmod/` on Linux, `%APPDATA%\sdlpop-sdlpopmod\` on Windows, `~/Library/Application Support/sdlpop-sdlpopmod/` on macOS

```
<data_dir>/
├── sdlpopmod.db                        ← SQLite database
├── mods/
│   ├── 0000156/                        ← one directory per mod ID
│   │   ├── meta.json                   ← cached metadata snapshot
│   │   ├── archive.zip                 ← original downloaded ZIP (kept for reinstall)
│   │   └── extracted/                  ← unpacked files; SDLPoP reads from here
│   │       ├── LEVELS.DAT
│   │       ├── PRINCE.DAT              ← optional (custom graphics)
│   │       ├── SDLPoP.ini              ← mod-specific ini overrides (if present)
│   │       └── ...
│   └── ...
└── saves/
    ├── 0000156/
    │   ├── PRINCE.SAV
    │   └── quicksave.bin
    ├── 0000047/
    │   └── PRINCE.SAV
    └── _original/                      ← backup of original game saves
        └── PRINCE.SAV
```

---

## 4. Technology Stack and Dependencies

| Component | Library | Rationale |
|-----------|---------|-----------|
| GUI rendering | `SDL2` (already linked by SDLPoP) | The mod list is rendered using SDLPoP's existing `SDL_Renderer`; no additional GUI libraries needed |
| HTTP transfer | `libcurl` | Mature, cross-platform, supports HTTPS, resume |
| XML parsing | Custom minimal SAX parser (no external dep) OR `expat` | `mods.xml` has simple structure; bundled expat if needed |
| Database | `SQLite3` (amalgamation bundled) | Zero deployment friction |
| ZIP extraction | `libzip` OR `miniz` (header-only, bundled) | `miniz.h` preferred; avoids system dep |
| Build | `CMake ≥ 3.16` | Matches SDLPoP's build system |
| Language | `C11` | Consistent with SDLPoP |

### Dependency Justification

- `libcurl` is the only non-trivial new system dependency. On most desktop Linux distros it is already installed. On Windows, it ships as a DLL alongside the extension. A fallback "download via browser" mode (where the user manually places ZIPs in `mods/<id>/archive.zip`) is provided for environments where network access is blocked.
- `miniz` is a public-domain, single-header ZIP library. Bundling it eliminates `libzip`/`zlib` versioning issues.
- **No `SDL2_image` or `SDL2_ttf` dependency**: The mod list UI uses SDLPoP's own text rendering functions (which already handle the game's bitmap font). This eliminates two external dependencies and ensures visual consistency with the game's existing menus.

---

## 5. Data Sources and Scraping Layer

### Primary Source: `mods.xml`

The site provides a machine-readable XML feed at `https://www.popot.org/xml/mods.xml`. This is **strongly preferred** over HTML scraping because it is:
- Structured and stable
- Explicitly provided by the site for tool use (the site itself references it as a tool feed used by "Total Packs" and "poplaun")
- Less sensitive to CSS/layout changes

A secondary feed `modsu.xml` exists for updates. Both should be checked.

#### mods.xml Field Mapping

Each `<mod>` element in `mods.xml` contains:

```xml
<mod id="0000156">
  <s_name>Princess of Persia</s_name>
  <i_number>156</i_number>
  <s_number>0000156</s_number>
  <i_creation_year>2015</i_creation_year>
  <i_pop_version>1</i_pop_version>
  <s_pop_version>PoP1</s_pop_version>
  <s_description>Play as a princess! ...</s_description>
  <i_starting_minutes>60</i_starting_minutes>
  <i_author1_id>225</i_author1_id>
  <s_author1_name>Clive Dent (jeminacek)</s_author1_name>
  <i_author1_type>1</i_author1_type>   <!-- 1=Author, 2=Contributor, etc. -->
  <i_altered_graphics>1</i_altered_graphics>
  <i_altered_audio>1</i_altered_audio>
  <s_executable_sdlpop></s_executable_sdlpop>  <!-- empty = no SDLPoP special exe -->
  <s_cheat_code>megahit</s_cheat_code>
  <f_enjoyment>4.67</f_enjoyment>
  <f_difficulty>2.5</f_difficulty>
  <i_levels_changed>0</i_levels_changed>
  <i_screenshots>9</i_screenshots>
  <i_comments>5</i_comments>
  <tags>
    <tag id="5">custom-story</tag>
    <tag id="17">unaltered-levels</tag>
  </tags>
</mod>
```

> **Note**: If `modsu.xml` provides an updated `<mods version="...">` timestamp newer than the last fetch, only changed entries need re-processing.

#### Download URLs (derived, not in XML)

```
ZIP:         https://www.popot.org/custom_levels/software/{s_number}.zip
```

#### Scraping Etiquette

- Fetch `mods.xml` at most once per session; cache it locally with a timestamp.
- Re-fetch only if the local copy is older than 24 hours (`mods.xml` is updated weekly).
- Download individual ZIPs with a polite inter-request delay of 500 ms.
- Send a descriptive `User-Agent` header: `sdlpopmod/1.0 (SDLPoP mod manager; +https://github.com/YOUR_REPO)`.

#### `scraper.c` — Key Functions

```c
// Fetch mods.xml; returns allocated XML string or NULL on error
char* scraper_fetch_mods_xml(const char *cache_path);

// Parse XML into an array of ModMetadata structs
int scraper_parse_mods_xml(const char *xml, ModMetadata **out_mods, int *out_count);

// Download a single mod ZIP; supports resuming (Content-Range)
int scraper_download_mod(const char *mod_id, const char *dest_path,
                         scraper_progress_cb progress_cb, void *userdata);
```

---

## 6. Database Schema

The database lives at `<data_dir>/sdlpopmod.db`. The SQLite amalgamation is bundled.

### 6.1 `mods` Table

```sql
CREATE TABLE mods (
    id              TEXT PRIMARY KEY,    -- e.g. "0000156"
    name            TEXT NOT NULL,
    pop_version     INTEGER NOT NULL,    -- 1 = PoP1, 2 = PoP2, etc.
    creation_year   INTEGER,
    description     TEXT,
    starting_minutes INTEGER,
    cheat_code      TEXT,
    altered_graphics INTEGER DEFAULT 0,
    altered_audio   INTEGER DEFAULT 0,
    levels_changed  INTEGER DEFAULT 0,
    n_screenshots   INTEGER DEFAULT 0,
    enjoyment_score REAL DEFAULT 0.0,
    difficulty_score REAL DEFAULT 0.0,
    s_executable_sdlpop TEXT,
    -- Local state
    is_downloaded   INTEGER DEFAULT 0,   -- 0=no, 1=zip only, 2=extracted
    downloaded_at   TEXT,                -- ISO-8601
    extracted_path  TEXT,                -- absolute path to extracted/
    -- Play tracking
    play_count      INTEGER DEFAULT 0,
    last_played_at  TEXT,                -- ISO-8601
    -- Metadata freshness
    xml_fetched_at  TEXT                 -- ISO-8601
);
```

### 6.2 `authors` Table

```sql
CREATE TABLE authors (
    mod_id          TEXT NOT NULL REFERENCES mods(id),
    author_id       INTEGER NOT NULL,
    author_name     TEXT NOT NULL,
    author_type     INTEGER NOT NULL,    -- 1=Author, 2=Porter, 3=Graphics, etc.
    PRIMARY KEY (mod_id, author_id)
);
```

### 6.3 `tags` Table

```sql
CREATE TABLE tags (
    mod_id          TEXT NOT NULL REFERENCES mods(id),
    tag_id          INTEGER NOT NULL,
    tag_name        TEXT NOT NULL,
    PRIMARY KEY (mod_id, tag_id)
);
```

### 6.4 `screenshots` Table

```sql
CREATE TABLE screenshots (
    mod_id          TEXT NOT NULL REFERENCES mods(id),
    idx             INTEGER NOT NULL,    -- 1-based
    local_path      TEXT,               -- NULL if not yet downloaded
    PRIMARY KEY (mod_id, idx)
);
```

### 6.5 `saves` Table

```sql
CREATE TABLE saves (
    mod_id          TEXT NOT NULL REFERENCES mods(id),
    slot_name       TEXT NOT NULL,       -- e.g. "PRINCE.SAV", "quicksave.bin"
    backup_path     TEXT NOT NULL,       -- path in saves/<mod_id>/
    updated_at      TEXT,
    PRIMARY KEY (mod_id, slot_name)
);
```

### 6.6 `settings` Table (key-value)

```sql
CREATE TABLE settings (
    key             TEXT PRIMARY KEY,
    value           TEXT
);
-- Populated entries:
-- 'last_xml_fetch'    → ISO-8601 timestamp
-- 'active_mod_id'     → currently installed mod ID (or NULL for original)
-- 'sdlpop_exe_path'   → path to SDLPoP executable
-- 'sdlpop_data_dir'   → path to SDLPoP data directory
```

---

## 7. Download and Extraction Pipeline

### 7.1 Workflow

```
[scraper] mods.xml → [database] upsert metadata
                ↓
[downloader] queue new/missing mods
                ↓
  download ZIP → verify SHA-1/MD5 (if provided) → save as archive.zip
                ↓
  extract ZIP  → write to extracted/
                ↓
  download screenshots → save to screenshots/
                ↓
[database] update is_downloaded=2, extracted_path
```

### 7.2 ZIP Extraction Rules

SDLPoP custom levels ship in various ZIP layouts. The extraction logic must handle:

1. **Flat layout**: all files at ZIP root → extract into `extracted/`
2. **Subfolder layout**: single top-level directory → extract contents of that directory into `extracted/`
3. **Multi-folder layout**: multiple directories → extract everything as-is into `extracted/`

After extraction, scan for `SDLPoP.ini` inside the extracted tree. If found, merge its settings into the mod's configuration record in the database.

The target location that SDLPoP reads when `levelset_name` is set is `mods/<id>/extracted/` — this is the extraction target.

### 7.3 `downloader.c` — Key Functions

```c
// Download all pending mods from the queue (background-safe)
void downloader_run_queue(DownloadQueue *q, downloader_progress_cb cb, void *ud);

// Extract a previously downloaded ZIP to extracted/
int downloader_extract(const char *zip_path, const char *dest_dir);

// Verify downloaded file checksum (if available from metadata)
int downloader_verify(const char *path, const char *expected_md5);
```

### 7.4 Resumable Downloads

The downloader uses `libcurl`'s `CURLOPT_RESUME_FROM_LARGE` to resume interrupted downloads. A `.part` file is written during download; it is renamed to `archive.zip` on success or left for retry on failure.

---

## 8. UI Layer: Mod Browser

### 8.1 Overview

The mod browser is a full-window SDL2-rendered screen that replaces SDLPoP's normal display while active. It uses SDL2_ttf for text and SDL2_image for PNG loading. The visual style echoes the game's dungeon/palace aesthetic using a dark stone background.

### 8.2 Screen Layout

```
┌──────────────────────────────────────────────────────────────────────┐
│  [◄ BACK]   MOD BROWSER                           [REFRESH CATALOG]  │  ← top bar
├────────────────────────────────────────────────────────────┬─────────┤
│  Filter: [All ▼] [Tags: ________] [Year: ____] [Author: _] │  SORT   │  ← filter bar
├────────────────────────────────────────────────────────────┴─────────┤
│                                                                       │
│  ┌──────────┐  ┌──────────┐  ┌──────────┐  ┌──────────┐             │  ← mod grid
│  │[screenshot│  │[screenshot│  │[screenshot│  │[screenshot│            │
│  │          │  │          │  │          │  │  + PLAY  │            │
│  │          │  │          │  │          │  │  (active)│            │
│  └──────────┘  └──────────┘  └──────────┘  └──────────┘            │
│  Mod Title     Mod Title     Mod Title     Mod Title                 │
│  2015 • 14lv   2012 • 4lv    2018 • 10lv   2020 • 8lv               │
│                                                                       │
│  ┌──────────┐  ┌──────────┐  ┌──────────┐  ┌──────────┐             │
│  ...        │  ...        │  ...        │  ...        │             │
│                                                                       │
├──────────────────────────────────────────────────────────────────────┤
│  SELECTED: Princess of Persia (2015)   Author: Clive Dent            │  ← detail bar
│  Tags: custom-story, unaltered-levels  Starting time: 60 min         │
│  Played: 3 times · Last: 2026-03-10   [▶ PLAY]  [⬇ DOWNLOAD]       │
└──────────────────────────────────────────────────────────────────────┘
```

### 8.3 Navigation

- **Keyboard**: Arrow keys to navigate grid; Enter to select/play; Escape to return to SDLPoP title screen; `F5` to refresh catalog.
- **Mouse**: Click to select; double-click to play; scroll to browse.
- **Gamepad**: D-pad to navigate; A/Cross to play; B/Circle to go back.

### 8.4 Filtering

Filter state is persisted in the `settings` table between sessions.

| Filter | Type | Implementation |
|--------|------|----------------|
| PoP version | Dropdown (All / PoP1 / PoP2) | `WHERE pop_version = ?` |
| Tags | Multi-select checkbox panel | `JOIN tags WHERE tag_name IN (...)` |
| Year range | Min/max sliders | `WHERE creation_year BETWEEN ? AND ?` |
| Author name | Free-text | `WHERE author_name LIKE ?` |
| Has custom graphics | Toggle | `WHERE altered_graphics = 1` |
| Has custom audio | Toggle | `WHERE altered_audio = 1` |
| Downloaded only | Toggle | `WHERE is_downloaded = 2` |
| Min levels changed | Number input | `WHERE levels_changed >= ?` |
| Sort by | Dropdown | `ORDER BY name|creation_year|enjoyment_score|play_count|last_played_at` |

### 8.5 Screenshot Carousel

Each mod card displays a slideshow of up to 3 downloaded screenshots. Screenshots are lazy-loaded from disk using `SDL_LoadBMP`/`IMG_Load` and cached as `SDL_Texture*` in an LRU texture cache (max 64 entries × ~200 KB = \~12 MB GPU memory).

### 8.6 `ui.c` — Key Functions

```c
// Initialize the UI; call once after SDL is already initialized by SDLPoP
int ui_init(SDL_Window *window, SDL_Renderer *renderer);

// Run the mod browser; blocks until user exits the browser
// Returns the selected mod ID (or NULL if cancelled)
const char* ui_run_browser(SDL_Window *window, SDL_Renderer *renderer);

// Render a single frame (used in the event loop)
void ui_render(UIState *s);

// Destroy all UI resources
void ui_shutdown(void);
```

---

## 9. SDLPoP Integration — Hook Mechanism

### 9.1 The Hook File: `sdlpopmod_hook.c`

This file is compiled alongside SDLPoP (added to `CMakeLists.txt`). It contains no modifications to existing SDLPoP symbols.

```c
// sdlpopmod_hook.c
// Compiled as part of the SDLPoP binary via CMakeLists.txt patch.
// No existing SDLPoP source file is modified.

#include "SDL.h"
#include "sdlpopmod_hook.h"
#include "database.h"
#include "ui.h"

// Custom SDL event type registered at startup
static Uint32 SDLPOPMOD_EVENT_OPEN_BROWSER = 0;

// State: has the user navigated to the "Mods" option?
static int g_mods_option_selected = 0;

// SDL event filter: intercepts title-screen navigation
static int event_filter(void *userdata, SDL_Event *event) {
    (void)userdata;

    // We watch for the key sequence that would mean "Mods" menu item activated.
    // The actual detection strategy is described in §9.2.
    if (event->type == SDL_KEYDOWN) {
        if (g_mods_option_selected && event->key.keysym.sym == SDLK_RETURN) {
            // Push a user event to open the mod browser
            SDL_Event open_ev;
            SDL_zero(open_ev);
            open_ev.type = SDLPOPMOD_EVENT_OPEN_BROWSER;
            SDL_PushEvent(&open_ev);
            g_mods_option_selected = 0;
            return 0; // suppress the original Enter keypress
        }
        // Other title-screen key logic (see §9.2)
    }
    return 1; // pass all other events through
}

// Runs before main(); initializes sdlpopmod subsystems
__attribute__((constructor))
static void sdlpopmod_init(void) {
    // Must be called after SDL_Init; defer actual SDL work to first event
    // by registering the filter (SDL_SetEventFilter is safe before SDL_Init)
    SDLPOPMOD_EVENT_OPEN_BROWSER = SDL_RegisterEvents(1);
    SDL_SetEventFilter(event_filter, NULL);

    // Initialize database (non-SDL; safe to call early)
    const char *data_dir = sdlpopmod_resolve_data_dir();
    db_open(data_dir);

    // Schedule a background refresh of mods.xml (non-blocking)
    sdlpopmod_schedule_catalog_refresh();
}
```

### 9.2 Title Screen Menu Extension Strategy

SDLPoP's title screen (implemented in `seg000.c` around `draw_title_screen()`) renders the main menu options (Story, Practice, etc.) using static arrays. Since we cannot modify that code, the Mods menu entry is injected visually using the **SDL render layer**:

1. After SDLPoP renders its frame, the event filter detects that the current game state is `Gamestate_title` (value `0`, a constant defined in SDLPoP's headers, which we can include read-only).
2. In the event filter's `SDL_RENDER_TARGETS_RESET` callback (or, more reliably, by hooking `SDL_RenderPresent` via the approach below), a "MODS" option is drawn below the existing menu.
3. The Up/Down key tracking in the filter detects when the highlight moves to the "MODS" position.

**Hooking `SDL_RenderPresent` without source modification**: `SDL_RenderPresent` is a standard SDL2 symbol. On all platforms, we can provide a **strong override** of this symbol in our hook file. Since our `.c` file is compiled and linked *after* the SDL2 shared library, the linker will prefer our definition at compile time, while we call the real one via `dlsym(RTLD_NEXT, "SDL_RenderPresent")` on Linux/macOS, or via an import-by-ordinal trick on Windows.

```c
// Override SDL_RenderPresent to inject the Mods menu item overlay
void SDL_RenderPresent(SDL_Renderer *renderer) {
    // Call real implementation first
    static void (*real_RenderPresent)(SDL_Renderer*) = NULL;
    if (!real_RenderPresent)
        real_RenderPresent = (void(*)(SDL_Renderer*)) dlsym(RTLD_NEXT, "SDL_RenderPresent");

    // Draw the Mods option overlay if on the title screen
    if (sdlpopmod_is_title_screen_active()) {
        sdlpopmod_draw_mods_option(renderer);
    }

    real_RenderPresent(renderer);
}
```

> **Portability note for Windows**: On Windows, `SDL_RenderPresent` is exported from `SDL2.dll`. The override can be achieved by defining the function in the hook DLL and using a `.def` file or `__declspec(dllexport)`, forcing the linker to use the override. A `#ifdef _WIN32` preprocessor block handles the platform difference.

> **Stability guarantee**: This hook depends only on `SDL_RenderPresent` being called by SDLPoP (which is guaranteed as long as SDLPoP uses SDL2 for rendering) and on the existence of the title-screen game-state constant. The constant's value is stable across SDLPoP versions and is read from SDLPoP's own `common.h` header (included read-only).

### 9.3 Detecting the Title Screen State

SDLPoP exposes a global `gamestate` variable (type `int`) in `types.h`. The hook reads its value to determine when display of the title screen is active. Since this header is included read-only (not modified), future SDLPoP versions that rename this variable would require only a one-line update to the hook header `sdlpopmod_hook.h`.

```c
// sdlpopmod_hook.h — read-only reference to SDLPoP internals
// This header is NOT generated; it is maintained manually and updated
// when SDLPoP changes the symbols we depend on.
// Currently depends on: gamestate (int), Gamestate_title (0)

extern int gamestate;     // defined in SDLPoP's globals.c
#define GAMESTATE_TITLE 0 // defined in SDLPoP's common.h
```

### 9.4 Mod Browser Invocation Flow

```
Title screen displayed
    ↓
sdlpopmod_draw_mods_option() draws "MODS" item via SDL_RenderPresent override
    ↓
User navigates to "MODS" and presses Enter
    ↓
event_filter suppresses Enter, pushes SDLPOPMOD_EVENT_OPEN_BROWSER
    ↓
SDLPoP's main event loop receives SDLPOPMOD_EVENT_OPEN_BROWSER
    ↓  (SDLPoP doesn't know this event; ignores it)
    ↓
event_filter's userdata thread picks up the event (secondary event loop
    inside the filter thread), calls ui_run_browser()
    ↓ (full-screen mod browser replaces SDLPoP rendering)
User selects a mod and presses "PLAY"
    ↓
ui_run_browser() returns the selected mod ID
    ↓
Hook: saves_swap_in(mod_id), ini_set_levelset(mod_id), db_record_play_start(mod_id)
    ↓
Hook: SDL_PushEvent(synthesized "start game" keypress)
    ↓
SDLPoP's main loop starts the game with the configured levelset
    ↓
[Game runs]
    ↓
Player exits to title screen
    ↓
Hook detects return to title screen, calls saves_swap_out(mod_id)
```

---

## 10. Save Game Management

### 10.1 Save File Locations

SDLPoP saves games to:
- `PRINCE.SAV` — main save file
- `quicksave.bin` — quick save (enabled in SDLPoP.ini)

These paths are configurable in `SDLPoP.ini` via `savefile_location`. The hook reads this ini value to determine the actual paths.

### 10.2 Per-Mod Save Workflow

**When a mod is activated (before game start):**
1. If `_original/PRINCE.SAV` doesn't exist, copy current `PRINCE.SAV` to `saves/_original/`
2. If `saves/<mod_id>/PRINCE.SAV` exists, copy it to the active save location (restoring prior progress)
3. If `saves/<mod_id>/` doesn't exist, the game starts fresh for this mod

**When returning to the title screen (after game exit):**
1. Copy current `PRINCE.SAV` to `saves/<mod_id>/PRINCE.SAV` (preserving progress)
2. Restore `saves/_original/PRINCE.SAV` to the active save location
3. Update `db_update_play_stats(mod_id)`: increment `play_count`, set `last_played_at`

**When the user selects "Original Game" in the browser:**
1. Restore `saves/_original/` saves
2. Set `levelset_name` in SDLPoP.ini to empty (loads the original game)

### 10.3 `saves.c` — Key Functions

```c
// Determine the active save file paths from SDLPoP.ini
void saves_init(const char *sdlpop_data_dir, const char *ini_path);

// Save current game state for mod_id; call before switching mods
int saves_swap_out(const char *mod_id);

// Restore saved state for mod_id; call before launching with mod_id
int saves_swap_in(const char *mod_id);

// Snapshot original saves if not already backed up
int saves_backup_original(void);
```

---

## 11. SDLPoP.ini and Levelset Configuration

SDLPoP reads `levelset_name` from `SDLPoP.ini` to load a custom level set. Setting this to a path pointing to a mod's `extracted/` directory is sufficient to load that mod.

```ini
; Example SDLPoP.ini snippet managed by sdlpopmod
[levelset]
levelset_name = sdlpopmod_data/mods/0000156/extracted
```

The `ini_manager.c` module provides safe read/write of INI files without disrupting existing settings:

### `ini_manager.c` — Key Functions

```c
// Load INI from path; returns IniDoc* (opaque)
IniDoc* ini_load(const char *path);

// Get/set a key in a section; set to NULL to remove
const char* ini_get(IniDoc *doc, const char *section, const char *key);
void ini_set(IniDoc *doc, const char *section, const char *key, const char *value);

// Save back to disk (atomic write via temp file + rename)
int ini_save(IniDoc *doc, const char *path);

void ini_free(IniDoc *doc);
```

Atomic save (write to `SDLPoP.ini.tmp`, then `rename()`) prevents corruption if the process is interrupted.

---

## 12. Build System Integration

### 12.1 The Patch: `sdlpop_patch/CMakeLists.patch`

This is the **only change to SDLPoP's repository**. It is delivered as a unified diff:

```diff
--- a/CMakeLists.txt
+++ b/CMakeLists.txt
@@ -50,6 +50,13 @@ set(SOURCE_FILES
     src/seg009.c src/text.c
 )
 
+# sdlpopmod integration — add these lines to enable the mod manager
+if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../sdlpopmod/src/sdlpopmod_hook.c")
+    list(APPEND SOURCE_FILES
+        ../sdlpopmod/src/sdlpopmod_hook.c
+        ../sdlpopmod/src/database.c
+        ../sdlpopmod/src/scraper.c
+        ../sdlpopmod/src/downloader.c
+        ../sdlpopmod/src/ui.c
+        ../sdlpopmod/src/saves.c
+        ../sdlpopmod/src/ini_manager.c
+        ../sdlpopmod/third_party/sqlite3.c
+    )
+    target_link_libraries(SDLPoP PRIVATE ${CURL_LIBRARIES})
+    find_package(CURL REQUIRED)
+    target_include_directories(SDLPoP PRIVATE ../sdlpopmod/src ../sdlpopmod/third_party)
+    target_compile_definitions(SDLPoP PRIVATE SDLPOPMOD_ENABLED=1)
+endif()
```

The `if(EXISTS ...)` guard ensures that the patch is a no-op if `sdlpopmod/` is not present — the SDLPoP build is unaffected when the mod manager is removed or not yet placed.

### 12.2 Applying the Patch

```bash
cd /path/to/SDLPoP
patch -p1 < ../sdlpopmod/sdlpop_patch/CMakeLists.patch
mkdir build && cd build
cmake .. && make -j$(nproc)
```

### 12.3 Standalone Build (Companion Launcher Mode)

For use without patching, `sdlpopmod` builds as a standalone executable:

```cmake
# sdlpopmod/CMakeLists.txt
cmake_minimum_required(VERSION 3.16)
project(sdlpopmod C)

find_package(SDL2 REQUIRED)
find_package(SDL2_image REQUIRED)
find_package(SDL2_ttf REQUIRED)
find_package(CURL REQUIRED)

add_executable(sdlpopmod
    src/launcher.c      # standalone entry point
    src/database.c
    src/scraper.c
    src/downloader.c
    src/ui.c
    src/saves.c
    src/ini_manager.c
    third_party/sqlite3.c
)

target_link_libraries(sdlpopmod PRIVATE
    SDL2::SDL2 SDL2_image::SDL2_image SDL2_ttf::SDL2_ttf
    ${CURL_LIBRARIES}
)
target_include_directories(sdlpopmod PRIVATE src third_party)
target_compile_definitions(sdlpopmod PRIVATE SDLPOPMOD_STANDALONE=1)
```

The standalone binary `sdlpopmod` presents the same mod browser UI, and on "PLAY" it:
1. Configures `SDLPoP.ini`
2. Swaps saves
3. `exec()`s (or `CreateProcess()`es) `SDLPoP`
4. Monitors for SDLPoP exit
5. Swaps saves back

---

## 13. Module-by-Module Implementation Details

### 13.1 `scraper.c` Implementation Notes

- Uses `libcurl` with `CURLOPT_WRITEFUNCTION` to stream directly to disk (no full-file buffering).
- Caches `mods.xml` as `<data_dir>/cache/mods.xml` with a companion `mods.xml.timestamp` file.
- The XML parser is a simple state-machine SAX parser (300–400 lines of C) scanning for `<mod>`, its child elements, and `</mod>`. No DOM tree is built.
- All string fields are HTML-entity decoded (`&amp;` → `&`, `&#039;` → `'`, etc.).
- Thread safety: scraping runs on a background thread using SDL threads (`SDL_CreateThread`). Progress is communicated via an `SDL_mutex`-protected queue that the UI polls each frame.

### 13.2 `database.c` Implementation Notes

- Database is opened once at startup with `SQLITE_OPEN_RWCREAT | SQLITE_OPEN_FULLMUTEX`.
- Schema is created/migrated via a `db_migrate()` function that checks a `schema_version` in the `settings` table and applies incremental migration SQL. This allows future schema additions without losing data.
- All queries use prepared statements with bound parameters (no string interpolation → no SQL injection risk).
- `PRAGMA journal_mode = WAL` is set for better concurrency between the background scraper thread and the UI thread.
- `PRAGMA foreign_keys = ON` ensures referential integrity.

### 13.3 `downloader.c` Implementation Notes

- `miniz` (bundled single-header) handles ZIP extraction. It is the same ZIP format used by all mods on popot.org.
- Before extraction, the ZIP's central directory is scanned to detect:
  - **Path traversal attacks**: any entry with `..` in its path is rejected.
  - **Symlinks**: all symlinks in the ZIP are skipped.
  - **Excessive file count or total size**: hard limits (e.g., 10,000 files or 500 MB) prevent ZIP bomb attacks.
- Files are extracted with sanitized, lowercase filenames to avoid case-sensitivity issues on Linux vs. Windows.

### 13.4 `ui.c` Implementation Notes

- The UI is built with direct SDL2 `SDL_Renderer` calls. No third-party immediate-mode GUI library is used, keeping the dependency footprint minimal.
- A simple retained-mode widget model: `UIWidget` structs with `rect`, `on_click`, `on_key`, and `render` function pointers.
- Screenshot textures are loaded asynchronously (on a background SDL thread). While loading, a placeholder "dungeon tile" pattern is shown.
- The font is loaded from `assets/font_ui.ttf` using `SDL2_ttf`. If the font file is absent, the UI falls back to SDL2's built-in 8×8 bitmap font.
- All UI strings are UTF-8. `SDL2_ttf`'s `TTF_RenderUTF8_Blended` handles Unicode mod names.

### 13.5 `sdlpopmod_hook.c` Implementation Notes

- The `__attribute__((constructor))` entry point runs very early. It must not call any SDL function that requires SDL to be initialized. It only: (a) calls `SDL_SetEventFilter`, (b) calls `db_open` (pure C, no SDL), (c) stores a flag.
- Full initialization (registering the `SDL_RenderPresent` override, loading UI resources) is deferred to the first time `GAMESTATE_TITLE` is detected.
- A compile-time check (`#ifndef SDLPOPMOD_ENABLED ... #error`)  prevents this file from being compiled without the CMakeLists.txt patch.
- The `SDL_RenderPresent` override is conditionally compiled (`#ifdef __linux__` / `#elif defined(_WIN32)` / `#elif defined(__APPLE__)`).

---

## 14. Security Considerations

| Risk | Mitigation |
|------|-----------|
| ZIP path traversal (e.g., `../../somefile`) | `downloader.c` rejects any ZIP entry whose normalized path escapes the extraction directory |
| ZIP bomb (large compressed → large decompressed) | Hard limits: max 500 MB extracted, max 10,000 files |
| HTTPS certificate validation | `libcurl` used with `CURLOPT_SSL_VERIFYPEER = 1`. No self-signed certificates accepted |
| SQL injection | All DB queries use parameterized `sqlite3_prepare_v2` + `sqlite3_bind_*` |
| Malicious mod INI overwriting system paths | `ini_manager` validates that `savefile_location` and `levelset_name` values resolve to paths within the known data directory |
| Downloaded executable in ZIP | `downloader.c` does **not** give execute permissions to any extracted file; it uses `0644` for all extracted files |
| SSRF via mod metadata redirects | `libcurl` is configured with `CURLOPT_FOLLOWLOCATION=1` but `CURLOPT_MAXREDIRS=3` and `CURLOPT_PROTOCOLS` restricted to `CURLPROTO_HTTPS | CURLPROTO_HTTP` |
| Overwriting existing user files | Extraction target is always inside `<data_dir>/mods/<id>/extracted/`; no writes go outside this boundary |

---

## 15. Phased Implementation Roadmap

### Phase 1 — Data Layer (Weeks 1–2)

**Goal**: Fetch, parse, and store mod metadata locally.

- [ ] Set up `sdlpopmod/` project skeleton with `CMakeLists.txt`
- [ ] Implement `scraper_fetch_mods_xml()` using libcurl (HTTPS, certificate validation, caching)
- [ ] Implement XML SAX parser for `mods.xml` into `ModMetadata` struct array
- [ ] Implement `database.c`: SQLite schema creation, migration, upsert for all tables
- [ ] Implement `downloader_download_mod()`: ZIP download with resume, `.part` file
- [ ] Implement `downloader_extract()`: `miniz`-based extraction with security checks
- [ ] Implement `scraper_download_screenshots()`
- [ ] CLI test harness: `sdlpopmod --sync` to fetch and store all metadata, `sdlpopmod --download <id>` to download one mod
- [ ] Unit tests: XML parser edge cases, path traversal detection, INI read/write

**Deliverable**: Command-line tool that syncs the full mod catalog and downloads mods on request.

### Phase 2 — SDL2 UI (Weeks 3–4)

**Goal**: Standalone graphical mod browser.

- [ ] Implement `ui.c` widget system (label, button, grid, scrollbar)
- [ ] Implement mod grid with lazy screenshot loading
- [ ] Implement filter/search bar with live SQL query
- [ ] Implement detail panel (description, metadata, play stats)
- [ ] Implement standalone launcher mode (`SDLPOPMOD_STANDALONE=1`): configure ini, swap saves, exec SDLPoP
- [ ] Keyboard and mouse navigation
- [ ] Basic gamepad support (SDL2 joystick API)

**Deliverable**: `sdlpopmod` standalone executable that browsers mods and launches SDLPoP.

### Phase 3 — SDLPoP Integration (Weeks 5–6)

**Goal**: In-game "Mods" menu entry accessible from SDLPoP's title screen.

- [ ] Implement `sdlpopmod_hook.c`: constructor function, event filter, `SDL_RenderPresent` override
- [ ] Implement `sdlpopmod_draw_mods_option()`: renders blended "MODS" text on title screen
- [ ] Implement gamestate detection via `extern int gamestate`
- [ ] Author and test `CMakeLists.patch`
- [ ] Test hook with SDLPoP on Linux, Windows, macOS
- [ ] Handle edge cases: SDLPoP compiled without `sdlpopmod`, different SDLPoP versions

**Deliverable**: Patched SDLPoP build with integrated "Mods" menu entry.

### Phase 4 — Save Management (Week 7)

**Goal**: Per-mod save game isolation.

- [ ] Implement `saves.c`: backup, swap-in, swap-out functions
- [ ] Integrate save swap into the "PLAY" and "return to title" flow
- [ ] Handle original game saves preservation
- [ ] Test: save in mod A, switch to mod B, return to mod A — progress preserved

**Deliverable**: Save game isolation working across mod switches.

### Phase 5 — Background Sync and Polish (Week 8)

**Goal**: Background catalog refresh, UX polish, packaging.

- [ ] Background SDL thread for `mods.xml` refresh (non-blocking during gameplay)
- [ ] "New mods available" notification badge on title screen Mods option
- [ ] Download queue with progress UI (per-mod progress bars)
- [ ] Export `CMakeLists.patch` as a clean unified diff with apply instructions
- [ ] Write `README.md` for the extension
- [ ] Packaging: Linux AppImage / Windows zip / macOS app bundle alongside SDLPoP

**Deliverable**: Polished, shippable extension.

---

## 16. Open Questions / Future Extensions

| Topic | Notes |
|-------|-------|
| **`modsu.xml`** | The site exposes `modsu.xml` as an incremental updates feed. Phase 5 should parse this to avoid re-downloading the full `mods.xml` every session |
| **PoP2 mod support** | The schema stores `pop_version`; the UI currently filters to PoP1. PoP2 mods need a different executable; future work |
| **Ratings and comments** | `mods.xml` includes `f_enjoyment`, `f_difficulty`, and comments. A future "Reviews" sub-panel could display these |
| **Mod verification / integrity** | popot.org does not publish checksums; a future version could compute and store SHA-256 of the downloaded ZIP on first download for local integrity checks |
| **Replay support** | popot.org supports replay uploads per mod. A future "Replays" panel could list and download replays, feeding them to SDLPoP's built-in replay player |
| **Offline installation** | Support copying a collection of pre-downloaded ZIPs into `mods/` without network access — useful for curated bundles |
| **Automatic mod updates** | Track mod versions (re-download if the remote ZIP is newer than the local `downloaded_at`) |
| **Search API** | The site has `?action=Search`; while `mods.xml` covers the full catalog locally, future server-side search could accelerate filtering for very large catalogs |
| **Windows DLL hook** | The `SDL_RenderPresent` override on Windows requires a `.def` export file or `__declspec(dllexport)`. This needs a Windows-specific `sdlpopmod_hook_win32.c` variant |

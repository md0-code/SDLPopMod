# SDLPopMod — Detailed Implementation Plan

## Table of Contents

1. [Overview and Goals](#1-overview-and-goals)
2. [Architecture Decision: Patch-Based Native Integration](#2-architecture-decision-patch-based-native-integration)
3. [Repository and Directory Structure](#3-repository-and-directory-structure)
4. [Technology Stack and Dependencies](#4-technology-stack-and-dependencies)
5. [Data Sources and Scraping Layer](#5-data-sources-and-scraping-layer)
6. [Database Schema](#6-database-schema)
7. [Download and Extraction Pipeline](#7-download-and-extraction-pipeline)
8. [UI Layer: In-Menu Mod List](#8-ui-layer-in-menu-mod-list)
9. [SDLPoP Integration — Source Patches](#9-sdlpop-integration--source-patches)
10. [Save Game Management](#10-save-game-management)
11. [SDLPoP.ini and Levelset Configuration](#11-sdlpopini-and-levelset-configuration)
12. [Build System Integration](#12-build-system-integration)
13. [Module-by-Module Implementation Details](#13-module-by-module-implementation-details)
14. [Security Considerations](#14-security-considerations)
15. [Phased Implementation Roadmap](#15-phased-implementation-roadmap)
16. [Open Questions / Future Extensions](#16-open-questions--future-extensions)

---

## 1. Overview and Goals

**SDLPopMod** (`sdlpopmod`) is an extension to the [SDLPoP](https://github.com/NagyD/SDLPoP) Prince of Persia remake that adds an in-game mod catalogue, browser, downloader, and save manager. It integrates directly into SDLPoP's source code via a set of **reapplicable patch files**. All modifications to SDLPoP's existing `.c` and `.h` files are delivered as unified diffs, so they can be cleanly reapplied when SDLPoP is updated to a new version. The integration consists of:

- Patch files modifying SDLPoP's `CMakeLists.txt` and relevant source files (menu code, main loop)
- A set of new source files compiled alongside SDLPoP

### Functional Requirements

| # | Requirement |
|---|-------------|
| R1 | Scrape and mirror all mods from `https://www.popot.org/xml/mods.xml` (the official machine-readable feed) |
| R2 | Download ZIP archives; unpack to a local `mods/` folder with per-mod subdirectories |
| R3 | Maintain a local SQLite database of mod metadata, play counts, and last-play timestamps |
| R4 | Add a "**Custom Levels**" entry to SDLPoP's existing **pause menu**, placed between "Restart Level" and "Settings", that opens a scrollable list of locally stored mods. The list's first entry is a fixed **"Original Game"** entry; remaining entries are ordered by release year (descending), showing title, installed marker, last-played date, and release year |
| R5 | Allow the player to select and activate a mod (or the original game) directly from the in-menu list; the list is rendered within the existing menu flow, not as a separate screen |
| R6 | Maintain per-mod save game slots, swapped in/out transparently when a mod is selected or the player returns to the menu |

### Non-Functional Requirements

| # | Requirement |
|---|-------------|
| NR1 | **Patch-based integration** — all modifications to SDLPoP source are delivered as reapplicable `.patch` files; patches are minimal, well-documented, and designed to survive upstream updates with minimal merge conflicts |
| NR2 | Survives future SDLPoP releases; patches are small, localized, and target stable code paths |
| NR3 | Polite scraping: respects `mods.xml` as the primary data source; HTML scraping is fallback only |
| NR4 | Graceful degradation: if the network is unavailable, already-downloaded mods still work |
| NR5 | Cross-platform: Linux, Windows, macOS (SDL2 handles portability) |

---

## 2. Architecture Decision: Patch-Based Native Integration

### Approach

SDLPoP is a single-executable C application with a well-structured codebase. The integration strategy is to **patch SDLPoP's own source files** — menu code, main loop, and build system — to add "Custom Levels" as a first-class native menu entry. All patches are delivered as unified diff files that can be reapplied to future SDLPoP releases.

This means "Custom Levels" is not an overlay, a hook, or an approximation of the menu — it **is** the original menu, with one additional entry handled by the original menu code. When the player navigates to it, SDLPoP's own menu system calls into our mod list code.

### What Gets Patched

| File | Change | Size |
|------|--------|------|
| `CMakeLists.txt` | Add sdlpopmod source files and dependencies to the build | ~15 lines |
| Menu source (e.g. `seg000.c`) | Add "Custom Levels" to the menu item array; add a case branch in the menu handler to call `sdlpopmod_open_mod_list()` | ~10 lines |
| Main loop / initialization | Call `sdlpopmod_init()` at startup (after SDL is initialized) so the database is opened and ready | ~3 lines |

All patches are small, localized, and target stable parts of the codebase (the menu structure and initialization sequence rarely change between SDLPoP versions).

### What Does NOT Get Patched

Everything else is in new files (under `src/`) that are compiled alongside SDLPoP:
- `sdlpopmod_hook.c` — initialization, mod list UI rendering, event handling
- `database.c`, `scraper.c`, `downloader.c`, `ui.c`, `saves.c`, `ini_manager.c` — all self-contained modules

### Advantages

- **It IS the original menu** — not a simulation. Navigation, rendering, font, colors, timing — everything is native SDLPoP.
- No `SDL_RenderPresent` override, no `dlsym` hacks, no `__attribute__((constructor))`, no shadow cursor tracking.
- The patches are tiny and human-readable. When SDLPoP updates, `git apply` or `patch -p1` will either apply cleanly or produce a clear conflict that takes seconds to resolve.
- Cross-platform by default — no platform-specific symbol interposition needed.

### Alternative Considered (and Rejected): Symbol Override / Hook-Only Approach

An earlier design attempted zero source modification by overriding `SDL_RenderPresent` to inject menu items and using `__attribute__((constructor))` + event filters to intercept input. This was fragile (platform-specific `dlsym`/`GetProcAddress` tricks), required a shadow cursor to track menu state, and produced a menu entry that merely *resembled* the original rather than *being* the original. Rejected in favor of direct patching.

### Alternative Considered (and Rejected): Standalone Companion App

A fully separate executable would avoid touching SDLPoP entirely but cannot provide an in-game menu. The player would need to quit the game to select mods. Rejected.

---

## 3. Repository and Directory Structure

```
sdlpopmod/                              ← root of this extension
│
├── CMakeLists.txt                      ← standalone build for sdlpopmod tooling
├── sdlpop_patch/
│   ├── CMakeLists.patch                ← adds sdlpopmod sources to the build
│   ├── menu.patch                      ← adds "Custom Levels" to the menu
│   ├── init.patch                      ← adds sdlpopmod_init() + return-to-menu callback
│   └── apply_patch.sh                  ← helper script to apply all patches
│
├── src/
│   ├── sdlpopmod_hook.c                ← init, mod list entry point, save swap callbacks
│   ├── sdlpopmod_hook.h
│   ├── scraper.c                       ← mods.xml fetch + parse
│   ├── scraper.h
│   ├── database.c                      ← SQLite3 operations
│   ├── database.h
│   ├── downloader.c                    ← libcurl download + libzip extraction
│   ├── downloader.h
│   ├── ui.c                            ← SDL2 mod list UI (in-menu rendering)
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

### 6.4 `saves` Table

```sql
CREATE TABLE saves (
    mod_id          TEXT NOT NULL REFERENCES mods(id),
    slot_name       TEXT NOT NULL,       -- e.g. "PRINCE.SAV", "quicksave.bin"
    backup_path     TEXT NOT NULL,       -- path in saves/<mod_id>/
    updated_at      TEXT,
    PRIMARY KEY (mod_id, slot_name)
);
```

### 6.5 `settings` Table (key-value)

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

## 8. UI Layer: In-Menu Mod List

### 8.1 Overview

The mod list is rendered **within SDLPoP's existing menu flow** — not as a separate full-screen browser. When the player selects "Custom Levels" from the **pause menu**, `sdlpopmod_open_mod_list()` takes over rendering and presents a scrollable text-based list of all locally stored (downloaded) mods. The rendering uses SDLPoP's own `SDL_Renderer` and matches the game's visual style (same color palette, same rendering context).

There is no separate UI event loop in normal menu operation — SDLPoP's own menu code calls `sdlpopmod_open_mod_list()` (see §9), which runs a local event loop to present the mod list. When the player selects a mod or presses Escape, the function returns and SDLPoP's menu resumes.

### 8.2 Screen Layout

```
┌──────────────────────────────────────────────────────────────────────┐
│                         CUSTOM LEVELS                                │  ← title
├──────────────────────────────────────────────────────────────────────┤
│                                                                       │
│  ▸   [          ] Original Game                                      │  ← fixed first entry
│      [2026-03-10] Prince of Darkness                          2024   │
│      [2026-01-05] The Lost Temples                            2023   │
│  [*] [          ] Forgotten Sands                             2022   │  ← active mod
│      [2025-12-20] Princess of Persia                          2021   │
│      [2025-11-01] Shadow and Flame                            2020   │
│      [          ] The Palace Reborn                            2019   │
│      [2025-08-15] Dark Dungeon                                2018   │
│      ...                                                              │
│                                                                       │
├──────────────────────────────────────────────────────────────────────┤
│  Princess of Persia (2021) by Clive Dent                             │  ← detail area
│  Play as a princess! A complete reimagining of the original game     │
│  with new graphics, new levels, and a new story.                     │
│                                                                       │
│  [Enter] Play   [Esc] Back   [D] Download                           │  ← controls
└──────────────────────────────────────────────────────────────────────┘
```

**List columns (left to right):**
- `[*]` — Currently installed/active entry marker; shown on the "Original Game" entry when no mod is active, or on the active mod
- `[last_played]` — Last played date (ISO short format: `YYYY-MM-DD`), or blank if never played. Blank for "Original Game" if not tracked
- **Title** — Mod name (left-aligned, truncated if too long for available width). "Original Game" is always first and does not sort with other entries
- **Release year** — `creation_year` from metadata (right-aligned); empty for the "Original Game" entry

**Detail area (bottom):**
- Mod name, year, and primary author
- Full description text (word-wrapped, scrollable if long)
- For the "Original Game" entry: static text ("The original Prince of Persia levels, no modifications")

**Cursor** (`▸`) indicates the currently highlighted entry. Only one entry is highlighted at a time.

### 8.3 Navigation

- **Up/Down arrows**: Move cursor through the mod list
- **Page Up/Page Down**: Scroll one page (number of visible entries) at a time
- **Enter**: Activate the highlighted entry — swap saves, set `levelset_name` (or clear it for Original Game), return to pause menu so the game starts
- **Escape**: Return to the pause menu without changing the active mod
- **D**: Download the highlighted catalog entry if it is not yet locally available (only shown/active when cursor is on an un-downloaded entry)
- **Gamepad**: D-pad up/down to navigate; A/Cross to activate; B/Circle to go back

Catalog refresh from `mods.xml` is **fully automatic** — it runs in a background thread on application launch (see §9.3) and requires no user action.

### 8.4 Data Source: Local Mods Only

The list's **first entry is always "Original Game"** (hardcoded, not from the database). The remaining entries display only mods that are **locally stored** (downloaded and extracted, i.e. `is_downloaded = 2`). Mods that exist only in the catalog but have not been downloaded do not appear in the main list; they can be downloaded via the **D** key.

Sorting (applied to all entries except the fixed "Original Game") is by `creation_year DESC, downloaded_at DESC, id DESC`. `creation_year` is the primary sort key (newest first). Within the same year, `downloaded_at` acts as a secondary (hidden) tiebreaker — mods downloaded more recently appear higher. `id` is the final tiebreaker for deterministic ordering.

### 8.5 `ui.c` — Key Functions

```c
// Initialize the mod list UI state; call once after SDL is initialized
int ui_init(SDL_Renderer *renderer);

// Render the mod list overlay onto the current frame
// Called from sdlpopmod_open_mod_list() when the mod list is active
void ui_render_mod_list(SDL_Renderer *renderer, UIState *s);

// Handle a keyboard/gamepad event while the mod list is active
// Returns: UI_RESULT_NONE, UI_RESULT_PLAY(mod_id), or UI_RESULT_BACK
int ui_handle_event(UIState *s, const SDL_Event *event);

// Destroy all UI resources
void ui_shutdown(void);
```

---

## 9. SDLPoP Integration — Source Patches

### 9.1 Patch Strategy

All integration with SDLPoP's existing code is done through patch files in `sdlpop_patch/`. The patches add "Custom Levels" as a **native menu item** in SDLPoP's own menu system — the same code that renders "Start Game", "Restart Level", etc. also renders and handles "Custom Levels". There are no overlays, no symbol overrides, no constructor hooks.

Three patches are needed:

1. **`CMakeLists.patch`** — Adds sdlpopmod source files and dependencies to the build.
2. **`menu.patch`** — Adds "Custom Levels" to SDLPoP's menu item array and handler switch.
3. **`init.patch`** — Adds a `sdlpopmod_init()` call in the startup sequence (after `SDL_Init`).

### 9.2 Menu Patch: `menu.patch`

SDLPoP's **pause menu** is implemented with a menu item array and a switch statement. The patch inserts one entry into the pause-menu array (not the title/start-game menu) and adds the corresponding dispatch case.

**Placement**: "Custom Levels" is inserted **between "Restart Level" and "Settings"** in the pause menu. The exact array index must be verified from the current `main` branch of the SDLPoP repository (`seg000.c` or equivalent), since line numbers are not fixed.

**Conceptual patch** (targets the pause-menu item array; exact lines TBC from source study):

```c
// --- In the PAUSE menu item array definition ---
// Existing items (pause menu):
//   "Restart Level", "Settings", ...
// Patch inserts after "Restart Level":
+   "Custom Levels",

// --- In the pause menu selection handler ---
// Existing cases:
//   case PAUSE_MENU_RESTART: ...
//   case PAUSE_MENU_SETTINGS: ...
// Patch inserts between them:
+   case PAUSE_MENU_CUSTOM_LEVELS:
+       sdlpopmod_open_mod_list();
+       break;
```

Because "Custom Levels" is a real entry in the menu array, SDLPoP's own code handles:
- Rendering the text using the game's native font and colors
- Highlight/cursor movement via Up/Down keys
- Selection via Enter
- Gamepad navigation

No shadow cursor tracking or rendering override is needed.

### 9.3 Init Patch: `init.patch`

Two function calls are added to SDLPoP's initialization sequence:

```c
// --- In SDLPoP's main() or init function, after SDL_Init() ---
+   sdlpopmod_init();  // opens database, resolves data dir, starts background sync
```

`sdlpopmod_init()` is safe to call immediately after `SDL_Init()` — it opens the database, resolves the data directory, and spawns a background SDL thread that fetches and processes `mods.xml`. No SDL rendering occurs during init. The mod list UI is initialized lazily on first call to `sdlpopmod_open_mod_list()`.

### 9.4 The Entry Point: `sdlpopmod_hook.c`

Despite its name (retained for continuity), this file is no longer a "hook" — it's the sdlpopmod entry point called directly by patched SDLPoP code. It provides two public functions:

```c
// sdlpopmod_hook.c
// Called from patched SDLPoP source. Provides init and mod list entry points.

#include "SDL.h"
#include "sdlpopmod_hook.h"
#include "database.h"
#include "ui.h"
#include "saves.h"
#include "ini_manager.h"

static UIState g_ui_state;
static int     g_initialized = 0;

// Called once from SDLPoP's main(), after SDL_Init.
// Opens the database and starts a background sync thread.
void sdlpopmod_init(void) {
    const char *data_dir = sdlpopmod_resolve_data_dir();
    db_open(data_dir);
    g_initialized = 1;
    // Spawn background thread to fetch mods.xml and update catalog.
    // Non-blocking: the game continues normally; catalog updates arrive silently.
    SDL_CreateThread(sdlpopmod_sync_thread, "sdlpopmod_sync", (void*)data_dir);
}

// Called from the menu handler when "Custom Levels" is selected.
// Runs its own event loop to display the mod list.
// Returns when the user either selects a mod (and it's activated)
// or presses Escape to go back to the menu.
void sdlpopmod_open_mod_list(void) {
    if (!g_initialized) return;

    SDL_Window   *window   = /* obtained from SDLPoP globals */;
    SDL_Renderer *renderer = /* obtained from SDLPoP globals */;

    ui_init_mod_list(&g_ui_state);

    int running = 1;
    while (running) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_QUIT) {
                running = 0;
                break;
            }
            int result = ui_handle_event(&g_ui_state, &event);
            if (result == UI_RESULT_BACK) {
                running = 0; // return to menu
            } else if (result == UI_RESULT_PLAY) {
                const char *mod_id = g_ui_state.selected_mod_id;
                saves_swap_in(mod_id);
                ini_set_levelset(mod_id);
                db_record_play_start(mod_id);
                running = 0;
                // SDLPoP's menu handler resumes; the game starts
                // with the configured levelset on the next frame
            }
        }

        // Render the mod list using SDLPoP's renderer
        ui_render_mod_list(renderer, &g_ui_state);
        SDL_RenderPresent(renderer);
        SDL_Delay(16); // ~60 fps
    }

    ui_cleanup_mod_list(&g_ui_state);
}
```

**Key design points:**
- `sdlpopmod_open_mod_list()` runs its own event loop. This is safe because SDLPoP's menu handler is already in a blocking call — it waits for the player to select a menu item. Our function simply takes over that wait.
- SDLPoP's `SDL_Window*` and `SDL_Renderer*` are accessible as globals (they're defined in SDLPoP's source and declared `extern` in our header).
- When the player selects a mod by pressing Enter, saves are swapped and the INI is configured *before* returning. SDLPoP then proceeds to start the game with the new `levelset_name`.
- When the player presses Escape, we simply return, and SDLPoP's menu code resumes normally.

### 9.5 Header: `sdlpopmod_hook.h`

```c
// sdlpopmod_hook.h — public API called from patched SDLPoP code

#ifndef SDLPOPMOD_HOOK_H
#define SDLPOPMOD_HOOK_H

// Initialize sdlpopmod subsystems. Call after SDL_Init().
void sdlpopmod_init(void);

// Open the mod list. Called from the menu handler.
// Blocks until the user selects a mod or presses Escape.
void sdlpopmod_open_mod_list(void);

#endif
```

### 9.6 Accessing SDLPoP Globals

The mod list renderer needs SDLPoP's `SDL_Window*` and `SDL_Renderer*`. These are global variables in SDLPoP's source (typically in `seg009.c` or `main.c`). Our header declares them as `extern`:

```c
// In sdlpopmod_hook.c or a shared header
extern SDL_Window   *window_;    // SDLPoP's window (name TBC from source)
extern SDL_Renderer *renderer_;  // SDLPoP's renderer (name TBC from source)
```

The exact variable names need to be verified from SDLPoP's source. This is the only coupling to SDLPoP internals beyond the menu patch.

### 9.7 Activation Flow

```
Game is running; player opens the pause menu
    ↓
SDLPoP renders pause menu items: "Restart Level" / "Custom Levels" / "Settings" / ...
    ↓
Player navigates to "Custom Levels" and presses Enter
    ↓
SDLPoP's menu handler dispatches → case MENU_CUSTOM_LEVELS:
    ↓
sdlpopmod_open_mod_list() is called
    ↓
Mod list event loop runs (renders mod list, handles input)
    ↓
Player selects a mod → saves_swap_in(), ini_set_levelset()
  OR
Player selects "Original Game" → saves_swap_out(), ini_clear_levelset()
  OR
Player presses Escape → no-op
    ↓
sdlpopmod_open_mod_list() returns
    ↓
SDLPoP's pause menu handler resumes
    ↓
If a mod/Original was selected: player exits game to menu; on next "Start", new levelset loads
If Escape: pause menu continues normally
```

### 9.8 Save Swap on Return to Menu

When the game ends and the player returns to the menu, saves need to be swapped out. This requires a small addition to the init patch — a call to `sdlpopmod_on_return_to_menu()` at the point where SDLPoP transitions back to the menu state:

```c
// --- In SDLPoP's "return to menu" code path ---
+   sdlpopmod_on_return_to_menu();  // swaps saves back
```

This function checks if a mod was active and, if so, calls `saves_swap_out()` and restores the original INI settings.

---

## 10. Save Game Management

### 10.1 Save File Locations

SDLPoP saves games to:
- `PRINCE.SAV` — main save file
- `quicksave.bin` — quick save (enabled in SDLPoP.ini)

These paths are configurable in `SDLPoP.ini` via `savefile_location`. The `saves` module reads this ini value to determine the actual paths.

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

### 12.1 Patch Files: `sdlpop_patch/`

All modifications to SDLPoP's source files are delivered as patch files in `sdlpop_patch/`. There are three patches:

#### `CMakeLists.patch` — Build system

Adds sdlpopmod source files and dependencies:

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
+    find_package(CURL REQUIRED)
+    target_link_libraries(SDLPoP PRIVATE ${CURL_LIBRARIES})
+    target_include_directories(SDLPoP PRIVATE ../sdlpopmod/src ../sdlpopmod/third_party)
+    target_compile_definitions(SDLPoP PRIVATE SDLPOPMOD_ENABLED=1)
+endif()
```

The `if(EXISTS ...)` guard ensures that the patch is a no-op if `sdlpopmod/` is not present — the SDLPoP build is unaffected when the mod manager is removed.

#### `menu.patch` — "Custom Levels" menu entry

Adds "Custom Levels" to the menu item array and a dispatch case in the menu handler. Targets `seg000.c` (or equivalent menu source file). See §9.2 for the conceptual patch content. Exact line numbers depend on the target SDLPoP version.

#### `init.patch` — Initialization and return-to-menu hook

Adds two calls in SDLPoP's main code:
1. `sdlpopmod_init()` — called after `SDL_Init()` completes.
2. `sdlpopmod_on_return_to_menu()` — called when the game transitions back to the menu state.

Both patches include `#include "sdlpopmod_hook.h"` at the top of the modified file.

### 12.2 Applying All Patches

```bash
cd /path/to/SDLPoP

# Apply all sdlpopmod patches
for p in ../sdlpopmod/sdlpop_patch/*.patch; do
    patch -p1 < "$p"
done

# Or use the helper script
bash ../sdlpopmod/sdlpop_patch/apply_patch.sh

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
    SDL2::SDL2
    ${CURL_LIBRARIES}
)
target_include_directories(sdlpopmod PRIVATE src third_party)
target_compile_definitions(sdlpopmod PRIVATE SDLPOPMOD_STANDALONE=1)
```

The standalone binary `sdlpopmod` presents the same mod list UI, and on "PLAY" it:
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
- **Automatic background sync**: `sdlpopmod_init()` spawns an SDL thread (`sdlpopmod_sync_thread`) immediately on game launch. The thread fetches `mods.xml` (respecting the 24-hour local cache) and upserts all metadata into the database. The user sees no loading screen — catalog updates are delivered silently. The UI re-queries the database on next entry into the mod list.
- Thread safety: the background thread and the UI thread share the SQLite database; `PRAGMA journal_mode = WAL` and `SQLITE_OPEN_FULLMUTEX` ensure safe concurrent access.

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

- The mod list UI is rendered using direct SDL2 `SDL_Renderer` calls (`SDL_RenderDrawRect`, `SDL_RenderFillRect`, and text rendering via SDLPoP's own font functions).
- No widget framework — the mod list is a single scrollable list rendered procedurally from the database query results.
- When compiled as part of SDLPoP (the primary mode), text rendering uses SDLPoP's own bitmap font functions for native visual consistency. When running standalone, a minimal built-in bitmap font is used.
- The `UIState` struct holds: cursor position, scroll offset, cached mod list (array of `ModListEntry` structs loaded from SQLite), and the currently selected mod description.
- The first entry is always the synthetic **"Original Game"** record (hardcoded, not from the database). It bears the `[*]` marker when `active_mod_id` in the `settings` table is NULL.
- The mod list is re-queried from the database only on entry, not every frame. The cached array (excluding the fixed first entry) is sorted by `creation_year DESC, downloaded_at DESC, id DESC`.
- Description text in the detail area is word-wrapped at render time based on available width.

### 13.5 `sdlpopmod_hook.c` Implementation Notes

- `sdlpopmod_init()` is called from patched SDLPoP `main()` after `SDL_Init()` completes. It opens the database, resolves the data directory, and spawns a background SDL thread (`sdlpopmod_sync_thread`) to fetch and process `mods.xml`. No `__attribute__((constructor))` or event filter tricks.
- `sdlpopmod_open_mod_list()` is called from the patched **pause menu** handler when the player selects "Custom Levels" (positioned between "Restart Level" and "Settings"). It runs its own event loop using `SDL_PollEvent`, renders the mod list via SDLPoP's `SDL_Renderer`, and returns when the player selects an entry or presses Escape.
- `sdlpopmod_on_return_to_menu()` is called from a patched "return to menu" code path. It swaps saves back and restores the original INI if a mod was active.
- A compile-time check (`#ifndef SDLPOPMOD_ENABLED ... #error`) prevents this file from being compiled without the patches applied.
- No platform-specific symbol interposition — all integration is via direct function calls from patched code.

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
- [ ] Implement `scraper_fetch_mods_xml()` using libcurl (HTTPS, certificate validation, 24-hour cache)
- [ ] Implement XML SAX parser for `mods.xml` into `ModMetadata` struct array
- [ ] Implement `database.c`: SQLite schema creation, migration, upsert for all tables
- [ ] Implement `downloader_download_mod()`: ZIP download with resume, `.part` file
- [ ] Implement `downloader_extract()`: `miniz`-based extraction with security checks
- [ ] Implement `sdlpopmod_sync_thread()`: background SDL thread that fetches `mods.xml` and upserts all metadata; called from `sdlpopmod_init()`
- [ ] CLI test harness: `sdlpopmod --sync` to fetch and store all metadata, `sdlpopmod --download <id>` to download one mod
- [ ] Unit tests: XML parser edge cases, path traversal detection, INI read/write

**Deliverable**: Command-line tool that syncs the full mod catalog and downloads mods on request.

### Phase 2 — In-Menu Mod List UI (Weeks 3–4)

**Goal**: Text-based mod list rendered within the game menu.

- [ ] Implement `ui.c` mod list rendering (scrollable text list using SDL_Renderer)
- [ ] Implement mod detail area (description, author, year at bottom of screen)
- [ ] Implement fixed "Original Game" first entry in `UIState` (synthetic, not from DB; clears levelset on activation)
- [ ] Implement list sorting (`creation_year DESC, downloaded_at DESC, id DESC`)
- [ ] Implement `UIState` management (cursor, scroll offset, cached query results)
- [ ] Keyboard navigation (Up/Down, PgUp/PgDn, Enter, Escape, D for catalog download)
- [ ] Basic gamepad support (SDL2 joystick API)
- [ ] Standalone launcher mode (`SDLPOPMOD_STANDALONE=1`): configure ini, swap saves, exec SDLPoP

**Deliverable**: Working mod list UI that can be tested standalone and within the patched SDLPoP build.

### Phase 3 — SDLPoP Integration (Weeks 5–6)

**Goal**: "Custom Levels" as a native entry between "Restart Level" and "Settings" in SDLPoP's **pause menu** via source patches. Targets the current `main` branch of https://github.com/NagyD/SDLPoP.

- [ ] Study SDLPoP's current `main` branch source: identify pause-menu item array, handler dispatch, `SDL_Window`/`SDL_Renderer` global names, and initialization sequence
- [ ] Write `menu.patch`: insert "Custom Levels" between "Restart Level" and "Settings" in the pause-menu array + dispatch case calling `sdlpopmod_open_mod_list()`
- [ ] Write `init.patch`: add `sdlpopmod_init()` call after `SDL_Init()` and `sdlpopmod_on_return_to_menu()` at menu-return transition
- [ ] Implement `sdlpopmod_hook.c`: `sdlpopmod_init()`, `sdlpopmod_open_mod_list()`, `sdlpopmod_on_return_to_menu()`
- [ ] Test `sdlpopmod_open_mod_list()` event loop: renders mod list, handles input, returns cleanly
- [ ] Verify patches apply cleanly to latest SDLPoP release
- [ ] Test on Linux, Windows, macOS
- [ ] Document patch application in `sdlpop_patch/apply_patch.sh`

**Deliverable**: Patched SDLPoP build with "Custom Levels" as a native menu item.

### Phase 4 — Save Management (Week 7)

**Goal**: Per-mod save game isolation.

- [ ] Implement `saves.c`: backup, swap-in, swap-out functions
- [ ] Integrate save swap into the "activate mod" and "return to menu" flow
- [ ] Handle original game saves preservation
- [ ] Test: save in mod A, switch to mod B, return to mod A — progress preserved

**Deliverable**: Save game isolation working across mod switches.

### Phase 5 — Polish and Packaging (Week 8)

**Goal**: UX polish and packaging.

- [ ] "New mods available" count badge visible on "Custom Levels" pause-menu text (if background sync found new entries since last open)
- [ ] Download progress feedback within the mod list (inline status text per entry)
- [ ] Export all patches as clean unified diffs with apply instructions
- [ ] Write `README.md` for the extension
- [ ] Packaging: Linux AppImage / Windows zip / macOS app bundle alongside SDLPoP

**Deliverable**: Polished, shippable extension.

---

## 16. Open Questions / Future Extensions

| Topic | Notes |
|-------|-------|
| **`modsu.xml`** | The site exposes `modsu.xml` as an incremental updates feed. Phase 5 should parse this to avoid re-downloading the full `mods.xml` every session |
| **PoP2 mod support** | The schema stores `pop_version`; the UI currently filters to PoP1. PoP2 mods need a different executable; future work |
| **Ratings and comments** | `mods.xml` includes `f_enjoyment`, `f_difficulty`, and comments. Could be shown in the detail area as secondary metadata |
| **Mod verification / integrity** | popot.org does not publish checksums; a future version could compute and store SHA-256 of the downloaded ZIP on first download for local integrity checks |
| **Replay support** | popot.org supports replay uploads per mod. A future extension could list and download replays, feeding them to SDLPoP's built-in replay player |
| **Offline installation** | Support copying a collection of pre-downloaded ZIPs into `mods/` without network access — useful for curated bundles |
| **Automatic mod updates** | Track mod versions (re-download if the remote ZIP is newer than the local `downloaded_at`) |
| **Filtering / search** | The current design shows all local mods in a flat list. If the local collection grows very large, a future version could add text search or tag filtering within the list |
| **Target SDLPoP version** | Patches target the current `main` branch of https://github.com/NagyD/SDLPoP at the time of authoring (no specific release tag required). Global variable names (`SDL_Window*`, `SDL_Renderer*`, `gamestate`), pause-menu item array location, and initialization sequence must be verified from the live source before writing the patches |
| **Patch maintenance across versions** | When SDLPoP's `main` branch changes menu structure or global variable names, patches may need rebasing. Because all three patches total ~15 lines, conflicts are expected to be trivial. The `apply_patch.sh` script should print a warning if patch application fails |

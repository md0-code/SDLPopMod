#include "sdlpopmod_hook.h"

#include "database.h"
#include "downloader.h"
#include "ini_manager.h"
#include "saves.h"
#include "scraper.h"
#include "ui.h"
#include "util.h"

#include <SDL.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef SDLPOPMOD_ENABLED
#error "sdlpopmod_hook.c must only be compiled in the SDLPoP-integrated build."
#endif

/*
 * SDLPoP globals — exact names must be confirmed from the target SDLPoP source
 * (typically declared in seg009.c / main.c). Update once the target commit has
 * been reviewed as part of the Phase 3 source study task.
 */
extern SDL_Window   *window_;
extern SDL_Renderer *renderer_;

typedef struct {
    char *data_dir;
    char *ini_path;
    char  active_mod_id[32];
    int   initialized;
} SDLPopModState;

static SDLPopModState g_state;

/* Public domain 8x8 bitmap font, same visual style as the standalone UI. */
static const unsigned char font8x8_basic[128][8] = {
    {0,0,0,0,0,0,0,0},{126,129,165,129,189,153,129,126},{126,255,219,255,195,231,255,126},
    {108,254,254,254,124,56,16,0},{16,56,124,254,124,56,16,0},{56,124,56,254,254,124,56,124},
    {16,16,56,124,254,124,56,124},{0,0,24,60,60,24,0,0},{255,255,231,195,195,231,255,255},
    {0,60,102,66,66,102,60,0},{255,195,153,189,189,153,195,255},{15,7,15,125,204,204,204,120},
    {60,102,102,102,60,24,126,24},{63,51,63,48,48,112,240,224},{127,99,127,99,99,103,230,192},
    {24,219,60,231,231,60,219,24},{128,224,248,254,248,224,128,0},{2,14,62,254,62,14,2,0},
    {24,60,126,24,24,126,60,24},{102,102,102,102,102,0,102,0},{127,219,219,123,27,27,27,0},
    {62,99,56,108,108,56,204,120},{0,0,0,0,126,126,126,0},{24,60,126,24,126,60,24,255},
    {24,60,126,24,24,24,24,0},{24,24,24,24,126,60,24,0},{0,24,12,254,12,24,0,0},
    {0,48,96,254,96,48,0,0},{0,0,192,192,192,254,0,0},{0,36,102,255,102,36,0,0},
    {0,24,60,126,255,255,0,0},{0,255,255,126,60,24,0,0},{0,0,0,0,0,0,0,0},{24,60,60,24,24,0,24,0},
    {102,102,36,0,0,0,0,0},{102,102,255,102,255,102,102,0},{24,62,96,60,6,124,24,0},
    {0,198,204,24,48,102,198,0},{56,108,56,118,220,204,118,0},{24,24,48,0,0,0,0,0},
    {12,24,48,48,48,24,12,0},{48,24,12,12,12,24,48,0},{0,102,60,255,60,102,0,0},
    {0,24,24,126,24,24,0,0},{0,0,0,0,0,24,24,48},{0,0,0,126,0,0,0,0},{0,0,0,0,0,24,24,0},
    {6,12,24,48,96,192,128,0},{124,198,206,222,246,230,124,0},{24,56,24,24,24,24,126,0},
    {124,198,6,28,48,102,254,0},{124,198,6,60,6,198,124,0},{28,60,108,204,254,12,30,0},
    {254,192,248,12,6,204,120,0},{60,96,192,252,198,198,124,0},{254,198,12,24,48,48,48,0},
    {124,198,198,124,198,198,124,0},{124,198,198,126,6,12,120,0},{0,24,24,0,0,24,24,0},
    {0,24,24,0,0,24,24,48},{12,24,48,96,48,24,12,0},{0,0,126,0,0,126,0,0},{48,24,12,6,12,24,48,0},
    {124,198,12,24,24,0,24,0},{124,198,222,222,222,192,120,0},{56,108,198,198,254,198,198,0},
    {252,102,102,124,102,102,252,0},{60,102,192,192,192,102,60,0},{248,108,102,102,102,108,248,0},
    {254,98,104,120,104,98,254,0},{254,98,104,120,104,96,240,0},{60,102,192,192,206,102,62,0},
    {198,198,198,254,198,198,198,0},{60,24,24,24,24,24,60,0},{30,12,12,12,204,204,120,0},
    {230,102,108,120,108,102,230,0},{240,96,96,96,98,102,254,0},{198,238,254,214,198,198,198,0},
    {198,230,246,222,206,198,198,0},{124,198,198,198,198,198,124,0},{252,102,102,124,96,96,240,0},
    {124,198,198,198,214,204,118,0},{252,102,102,124,108,102,230,0},{124,198,224,120,28,198,124,0},
    {126,126,90,24,24,24,60,0},{198,198,198,198,198,198,124,0},{198,198,198,198,198,108,56,0},
    {198,198,198,214,254,238,198,0},{198,198,108,56,56,108,198,0},{102,102,102,60,24,24,60,0},
    {254,198,140,24,50,102,254,0},{60,48,48,48,48,48,60,0},{192,96,48,24,12,6,2,0},
    {60,12,12,12,12,12,60,0},{16,56,108,198,0,0,0,0},{0,0,0,0,0,0,0,255},{24,24,12,0,0,0,0,0},
    {0,0,120,12,124,204,118,0},{224,96,96,124,102,102,220,0},{0,0,124,198,192,198,124,0},
    {28,12,12,124,204,204,118,0},{0,0,124,198,254,192,124,0},{28,54,48,120,48,48,120,0},
    {0,0,118,204,204,124,12,248},{224,96,108,118,102,102,230,0},{24,0,56,24,24,24,60,0},
    {6,0,6,6,6,102,102,60},{224,96,102,108,120,108,230,0},{56,24,24,24,24,24,60,0},
    {0,0,236,254,214,214,214,0},{0,0,220,102,102,102,102,0},{0,0,124,198,198,198,124,0},
    {0,0,220,102,102,124,96,240},{0,0,118,204,204,124,12,30},{0,0,220,118,102,96,240,0},
    {0,0,118,192,124,6,236,0},{16,48,124,48,48,54,28,0},{0,0,204,204,204,204,118,0},
    {0,0,198,198,198,108,56,0},{0,0,198,214,214,254,108,0},{0,0,198,108,56,108,198,0},
    {0,0,198,198,198,126,6,124},{0,0,254,152,48,100,254,0},{14,24,24,112,24,24,14,0},
    {24,24,24,0,24,24,24,0},{112,24,24,14,24,24,112,0},{118,220,0,0,0,0,0,0},{0,16,56,108,198,198,254,0}
};

/* ---------------------------------------------------------------------------
 * Levelset helper
 * ---------------------------------------------------------------------------*/

static int set_levelset(const char *ini_path, const char *levelset_path)
{
    IniDoc *doc = spm_ini_load(ini_path);
    int rc;

    if (!doc) {
        return -1;
    }
    spm_ini_set(doc, "levelset", "levelset_name",
                levelset_path ? levelset_path : "");
    rc = spm_ini_save(doc, ini_path);
    spm_ini_free(doc);
    return rc;
}

/* ---------------------------------------------------------------------------
 * Background catalog sync
 * ---------------------------------------------------------------------------*/

static int sync_thread_fn(void *data)
{
    const char   *data_dir   = (const char *)data;
    char         *cache_dir  = util_path_join(data_dir, "cache");
    char         *cache_path = util_path_join(cache_dir, "mods.xml");
    char         *xml        = NULL;
    ModMetadata  *mods       = NULL;
    int           count      = 0;
    char         *fetched_at = NULL;

    if (!cache_dir || !cache_path || util_mkdir_p(cache_dir) != 0) {
        goto cleanup;
    }

    xml = scraper_fetch_mods_xml(cache_path);
    if (!xml || scraper_parse_mods_xml(xml, &mods, &count) != 0) {
        goto cleanup;
    }

    fetched_at = util_iso8601_now();
    if (fetched_at) {
        db_upsert_mods(mods, count, fetched_at);
        db_set_setting("last_xml_fetch", fetched_at);
    }

cleanup:
    mod_metadata_array_free(mods, count);
    free(fetched_at);
    free(xml);
    free(cache_path);
    free(cache_dir);
    return 0;
}

/* ---------------------------------------------------------------------------
 * Download helper
 * ---------------------------------------------------------------------------*/

static void download_progress_cb(const char *label, long long current,
                                  long long total, void *userdata)
{
    (void)label; (void)current; (void)total; (void)userdata;
}

static int download_mod(const char *mod_id, const char *data_dir)
{
    char *mods_dir     = util_path_join(data_dir, "mods");
    char *mod_dir      = util_path_join(mods_dir, mod_id);
    char *archive_path = util_path_join(mod_dir, "archive.zip");
    char *extract_dir  = util_path_join(mod_dir, "extracted");
    char *downloaded_at = NULL;
    int   rc = -1;

    if (!mods_dir || !mod_dir || !archive_path || !extract_dir ||
        util_mkdir_p(mod_dir) != 0) {
        goto cleanup;
    }

    if (scraper_download_mod(mod_id, archive_path, download_progress_cb, NULL) != 0 ||
        downloader_extract(archive_path, extract_dir) != 0) {
        goto cleanup;
    }

    downloaded_at = util_iso8601_now();
    if (downloaded_at && db_mark_downloaded(mod_id, 2, downloaded_at, extract_dir) == 0) {
        rc = 0;
    }

cleanup:
    free(downloaded_at);
    free(mods_dir);
    free(mod_dir);
    free(archive_path);
    free(extract_dir);
    return rc;
}

/* ---------------------------------------------------------------------------
 * UICallbacks adapters
 * ---------------------------------------------------------------------------*/

static int cb_refresh_catalog(void *userdata)
{
    return sync_thread_fn(userdata);
}

static int cb_download_mod(const char *mod_id, void *userdata)
{
    return download_mod(mod_id, (const char *)userdata);
}

/* ---------------------------------------------------------------------------
 * Public API
 * ---------------------------------------------------------------------------*/

void sdlpopmod_init(void)
{
    char *active_mod_id;

    memset(&g_state, 0, sizeof(g_state));
    g_state.data_dir = util_resolve_data_dir(NULL);
    if (!g_state.data_dir) {
        return;
    }

    if (db_open(g_state.data_dir) != 0 || db_migrate() != 0) {
        return;
    }

    g_state.ini_path = util_strdup("SDLPoP.ini");

    active_mod_id = db_get_setting("active_mod_id");
    if (active_mod_id) {
        snprintf(g_state.active_mod_id, sizeof(g_state.active_mod_id),
                 "%s", active_mod_id);
        free(active_mod_id);
    }

    g_state.initialized = 1;

    /* Spawn background thread to sync catalog — non-blocking. */
    SDL_CreateThread(sync_thread_fn, "sdlpopmod_sync", g_state.data_dir);
}

void sdlpopmod_open_mod_list(void)
{
    UICallbacks  callbacks;
    char        *selected;
    char        *mods_dir    = NULL;
    char        *mod_dir     = NULL;
    char        *extract_dir = NULL;
    char        *played_at   = NULL;

    if (!g_state.initialized || !window_ || !renderer_) {
        return;
    }

    callbacks.refresh_catalog = cb_refresh_catalog;
    callbacks.download_mod    = cb_download_mod;
    callbacks.data_dir        = g_state.data_dir;
    callbacks.userdata        = g_state.data_dir;

    if (ui_init(window_, renderer_, &callbacks) != 0) {
        return;
    }

    selected = (char *)ui_run_browser(window_, renderer_);
    ui_shutdown();

    if (!selected) {
        return; /* Escape — no change */
    }

    /*
     * SDLPOPMOD_ORIGINAL_ID is the sentinel returned by the UI when the player
     * selects the fixed "Original Game" first entry (Phase 2). Activating it
     * clears the levelset and restores the vanilla saves.
     */
    if (strcmp(selected, SDLPOPMOD_ORIGINAL_ID) == 0) {
        if (g_state.active_mod_id[0] != '\0' &&
            saves_init(g_state.data_dir, g_state.ini_path) == 0) {
            saves_swap_out(g_state.active_mod_id);
        }
        set_levelset(g_state.ini_path, "");
        db_set_setting("active_mod_id", NULL);
        g_state.active_mod_id[0] = '\0';
        free(selected);
        return;
    }

    mods_dir    = util_path_join(g_state.data_dir, "mods");
    mod_dir     = util_path_join(mods_dir, selected);
    extract_dir = util_path_join(mod_dir, "extracted");
    if (!mods_dir || !mod_dir || !extract_dir) {
        goto cleanup;
    }

    if (saves_init(g_state.data_dir, g_state.ini_path) == 0) {
        saves_swap_in(selected);
    }
    if (set_levelset(g_state.ini_path, extract_dir) != 0) {
        goto cleanup;
    }

    snprintf(g_state.active_mod_id, sizeof(g_state.active_mod_id),
             "%s", selected);
    played_at = util_iso8601_now();
    db_record_mod_played(selected, played_at);
    db_set_setting("active_mod_id", selected);

cleanup:
    free(played_at);
    free(mods_dir);
    free(mod_dir);
    free(extract_dir);
    free(selected);
}

void sdlpopmod_on_return_to_menu(void)
{
    IniDoc *doc;

    if (!g_state.initialized || g_state.active_mod_id[0] == '\0') {
        return;
    }

    if (saves_init(g_state.data_dir, g_state.ini_path) == 0) {
        saves_swap_out(g_state.active_mod_id);
    }

    doc = spm_ini_load(g_state.ini_path);
    if (doc) {
        spm_ini_set(doc, "levelset", "levelset_name", "");
        spm_ini_save(doc, g_state.ini_path);
        spm_ini_free(doc);
    }

    db_set_setting("active_mod_id", NULL);
    g_state.active_mod_id[0] = '\0';
}

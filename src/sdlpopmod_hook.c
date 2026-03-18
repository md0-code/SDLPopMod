#include "sdlpopmod_hook.h"

#include "database.h"
#include "downloader.h"
#include "ini_manager.h"
#include "saves.h"
#include "scraper.h"
#include "ui.h"
#include "util.h"
#if !defined(SDLPOPMOD_HOOK_PREVIEW)
#include "common.h"
#endif

#include <SDL.h>
#include <curl/curl.h>
#include <time.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef SDLPOPMOD_ENABLED
#error "sdlpopmod_hook.c must only be compiled in the SDLPoP-integrated build."
#endif

#if defined(SDLPOPMOD_HOOK_PREVIEW)
extern SDL_Window   *window_;
extern SDL_Renderer *renderer_;
#endif

typedef struct {
    char *data_dir;
    char *ini_path;
    char  active_mod_id[32];
    int   pending_levelset_switch;
    int   saves_swapped_in;   /* 1 when per-mod saves are in the active save dir */
    int   initialized;
} SDLPopModState;

static SDLPopModState g_state;

static int sdlpopmod_parse_mod_id_from_levelset(const char *levelset, char out_mod_id[32])
{
    const char *slash;
    size_t len;

    if (!levelset || !*levelset || !out_mod_id) {
        return 0;
    }
    slash = strchr(levelset, '/');
    if (!slash || strcmp(slash, "/extracted") != 0) {
        return 0;
    }
    len = (size_t)(slash - levelset);
    if (len == 0 || len >= 32) {
        return 0;
    }
    memcpy(out_mod_id, levelset, len);
    out_mod_id[len] = '\0';
    return 1;
}

static void sdlpopmod_load_persisted_active_mod_id(char out_mod_id[32])
{
    char *active_mod_id = NULL;

    if (!out_mod_id) {
        return;
    }
    out_mod_id[0] = '\0';

    active_mod_id = db_get_setting("active_mod_id");
    if (active_mod_id && *active_mod_id) {
        snprintf(out_mod_id, 32, "%s", active_mod_id);
        free(active_mod_id);
        return;
    }
    free(active_mod_id);

    if (g_state.ini_path) {
        IniDoc *doc = spm_ini_load(g_state.ini_path);
        if (doc) {
            const char *levelset = spm_ini_get(doc, "General", "levelset");
            if ((!levelset || !*levelset)) {
                levelset = spm_ini_get(doc, "general", "levelset");
            }
            if (sdlpopmod_parse_mod_id_from_levelset(levelset, out_mod_id)) {
                db_set_setting("active_mod_id", out_mod_id);
            }
            spm_ini_free(doc);
        }
    }
}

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

static int set_levelset(const char *ini_path, const char *mods_dir,
                        const char *levelset_name)
{
    IniDoc *doc = spm_ini_load(ini_path);
    int rc;

    if (!doc) {
        return -1;
    }
    spm_ini_set(doc, "General", "mods_folder", mods_dir ? mods_dir : "levels");
    spm_ini_set(doc, "General", "levelset",
                (levelset_name && levelset_name[0] != '\0') ? levelset_name : "original");
    rc = spm_ini_save(doc, ini_path);
    spm_ini_free(doc);
    return rc;
}

static void request_levelset_switch(void)
{
#if !defined(SDLPOPMOD_HOOK_PREVIEW)
    g_state.pending_levelset_switch = 1;
    last_key_scancode = (int)SDL_SCANCODE_R | WITH_CTRL;
#endif
}

static void reload_levelset_runtime_state(void)
{
#if !defined(SDLPOPMOD_HOOK_PREVIEW)
    load_global_options();
    load_mod_options();
#endif
}

/* ---------------------------------------------------------------------------
 * Background catalog sync + auto-download
 *
 * The thread:
 *   1. If the catalog is stale (or absent), fetches mods.xml from the server
 *      and upserts into levels/levels.xml.
 *   2. Queries all mods that are not yet fully downloaded (is_downloaded != 2),
 *      ordered oldest-first, and downloads each one in turn.
 *   Already-downloaded mods are skipped automatically because they are absent
 *   from the db_query_pending_download_ids result set.
 * ---------------------------------------------------------------------------*/

static int download_mod(const char *mod_id, const char *data_dir);

/* Return 1 if the last XML fetch recorded in the DB is still within the
 * configured max-age window; 0 otherwise (includes first run). */
static int catalog_is_fresh(void) {
    char *last = db_get_setting("last_xml_fetch");
    int fresh = 0;
    if (last) {
        int Y, M, D, h, m, s;
        if (sscanf(last, "%d-%d-%dT%d:%d:%d", &Y, &M, &D, &h, &m, &s) == 6) {
            struct tm t;
            time_t ts, now;
            memset(&t, 0, sizeof(t));
            t.tm_year = Y - 1900; t.tm_mon = M - 1; t.tm_mday = D;
            t.tm_hour = h; t.tm_min = m; t.tm_sec = s; t.tm_isdst = -1;
            ts = util_timegm_utc(&t);
            now = time(NULL);
            fresh = (ts != (time_t)-1 && now != (time_t)-1 &&
                     difftime(now, ts) < (double)SDLPOPMOD_DEFAULT_CACHE_MAX_AGE_SECONDS);
        }
        free(last);
    }
    return fresh;
}

static int sync_and_download_thread_fn(void *data)
{
    const char   *data_dir    = (const char *)data;
    char         *xml         = NULL;
    ModMetadata  *mods        = NULL;
    int           count       = 0;
    char         *fetched_at  = NULL;
    char        **pending_ids = NULL;
    int           pending_count = 0;
    int           i;

    /* Step 1: sync catalog (skip if recently fetched) */
    if (!catalog_is_fresh()) {
        xml = scraper_download_mods_xml();
        if (xml && scraper_parse_mods_xml(xml, &mods, &count) == 0) {
            fetched_at = util_iso8601_now();
            if (fetched_at) {
                db_upsert_mods(mods, count, fetched_at);
                db_set_setting("last_xml_fetch", fetched_at);
            }
        }
    }

    /* Step 2: download all pending mods, oldest-first */
    if (db_query_pending_download_ids(&pending_ids, &pending_count) == 0) {
        for (i = 0; i < pending_count; ++i) {
            ui_notify_auto_download(pending_ids[i]);
            download_mod(pending_ids[i], data_dir);
            ui_notify_auto_download(NULL);  /* triggers list refresh */
            free(pending_ids[i]);
        }
        free(pending_ids);
    }

    mod_metadata_array_free(mods, count);
    free(fetched_at);
    free(xml);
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
    char *mods_dir     = util_path_join(data_dir, "levels");
    char *mod_dir      = util_path_join(mods_dir, mod_id);
    char *archive_path = util_path_join(mod_dir, "archive.zip");
    char *extract_dir  = util_path_join(mod_dir, "extracted");
    char *downloaded_at = NULL;
    int   is_downloaded = 0;
    int   have_archive = 0;
    int   rc = -1;

    if (!mods_dir || !mod_dir || !archive_path || !extract_dir ||
        util_mkdir_p(mod_dir) != 0) {
        goto cleanup;
    }

    if (db_get_download_state(mod_id, &is_downloaded) == 0 && is_downloaded == 2) {
        rc = 0;
        goto cleanup;
    }

    have_archive = util_file_exists(archive_path);

    /* If the archive and extracted directory are both present from a prior run,
     * skip re-downloading and re-extracting — just re-mark the mod as
     * downloaded. This recovery path only runs for mods whose persisted state
     * still says they are not downloaded. */
    if (have_archive && util_file_exists(extract_dir)) {
        downloaded_at = util_iso8601_now();
        if (downloaded_at && db_mark_downloaded(mod_id, 2, downloaded_at, extract_dir) == 0) {
            rc = 0;
        }
        goto cleanup;
    }

    /* Reuse an existing archive when present. Only hit the network if the
     * archive itself is missing. */
    if (!have_archive && scraper_download_mod(mod_id, archive_path, download_progress_cb, NULL) != 0) {
        goto cleanup;
    }

    if (downloader_extract(archive_path, extract_dir) != 0) {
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
    return sync_and_download_thread_fn(userdata);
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
    char *exe_dir;

    memset(&g_state, 0, sizeof(g_state));

    curl_global_init(CURL_GLOBAL_DEFAULT);

    g_state.data_dir = util_resolve_data_dir(NULL);
    if (!g_state.data_dir) {
        return;
    }

    if (db_open(g_state.data_dir) != 0 || db_migrate() != 0) {
        return;
    }

    exe_dir = util_exe_dir();
    if (exe_dir) {
        g_state.ini_path = util_path_join(exe_dir, "SDLPoP.ini");
        free(exe_dir);
    }
    if (!g_state.ini_path) {
        g_state.ini_path = util_strdup("SDLPoP.ini");
    }

    sdlpopmod_load_persisted_active_mod_id(g_state.active_mod_id);
    if (g_state.active_mod_id[0] != '\0') {
        char *mods_dir;
        char  levelset_buf[64];

        /* Re-apply the saved levelset so the game starts on the correct mod
         * without requiring the user to re-select it every restart. */
        mods_dir = util_path_join(g_state.data_dir, "levels");
        if (mods_dir) {
            snprintf(levelset_buf, sizeof(levelset_buf),
                     "%s/extracted", g_state.active_mod_id);
            set_levelset(g_state.ini_path, mods_dir, levelset_buf);
            if (saves_init(g_state.data_dir, g_state.ini_path) == 0 &&
                saves_swap_in(g_state.active_mod_id) == 0) {
                g_state.saves_swapped_in = 1;
            }
            free(mods_dir);
        }
        db_set_setting("selected_mod_id", g_state.active_mod_id);
    }

    g_state.initialized = 1;

    /* Spawn background thread to sync catalog and auto-download pending mods. */
    SDL_CreateThread(sync_and_download_thread_fn, "sdlpopmod_sync", g_state.data_dir);
}

void sdlpopmod_open_mod_list(void)
{
    UICallbacks  callbacks;
    char        *selected;
    char        *mods_dir    = NULL;
    char        *mod_dir     = NULL;
    char        *played_at   = NULL;
    char         levelset_name_buf[64];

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

    selected = (char *)ui_run_native_menu();
    ui_shutdown();

    if (!selected) {
        return; /* Escape — no change */
    }

    mods_dir = util_path_join(g_state.data_dir, "levels");
    if (!mods_dir) {
        free(selected);
        return;
    }

    /*
     * SDLPOPMOD_ORIGINAL_ID is the sentinel returned by the UI when the player
     * selects the fixed "Original Game" first entry (Phase 2). Activating it
     * clears the levelset and restores the vanilla saves.
     */
    if (strcmp(selected, SDLPOPMOD_ORIGINAL_ID) == 0) {
        if (g_state.saves_swapped_in &&
            saves_init(g_state.data_dir, g_state.ini_path) == 0) {
            saves_swap_out(g_state.active_mod_id);
            g_state.saves_swapped_in = 0;
        }
        if (set_levelset(g_state.ini_path, mods_dir, NULL) == 0) {
            reload_levelset_runtime_state();
            db_set_setting("active_mod_id", NULL);
            db_set_setting("selected_mod_id", SDLPOPMOD_ORIGINAL_ID);
            g_state.active_mod_id[0] = '\0';
            request_levelset_switch();
        }
        free(mods_dir);
        free(selected);
        return;
    }

    mod_dir     = util_path_join(mods_dir, selected);
    if (!mod_dir) {
        goto cleanup;
    }

    snprintf(levelset_name_buf, sizeof(levelset_name_buf), "%s/extracted", selected);

    if (saves_init(g_state.data_dir, g_state.ini_path) == 0) {
        if (g_state.saves_swapped_in &&
            strcmp(g_state.active_mod_id, selected) != 0) {
            saves_swap_out(g_state.active_mod_id);
            g_state.saves_swapped_in = 0;
        }
        if (!g_state.saves_swapped_in) {
            saves_swap_in(selected);
            g_state.saves_swapped_in = 1;
        }
    }
    if (set_levelset(g_state.ini_path, mods_dir, levelset_name_buf) != 0) {
        goto cleanup;
    }

    reload_levelset_runtime_state();

    snprintf(g_state.active_mod_id, sizeof(g_state.active_mod_id),
             "%s", selected);
    played_at = util_iso8601_now();
    db_record_mod_played(selected, played_at);
    db_set_setting("active_mod_id", selected);
    db_set_setting("selected_mod_id", selected);
    request_levelset_switch();

cleanup:
    free(played_at);
    free(mods_dir);
    free(mod_dir);
    free(selected);
}

void sdlpopmod_on_return_to_menu(void)
{
    if (!g_state.initialized) {
        return;
    }

#if !defined(SDLPOPMOD_HOOK_PREVIEW)
    if (g_state.pending_levelset_switch) {
        g_state.pending_levelset_switch = 0;
        return;
    }
#endif

    /* Only swap saves out when they were actually swapped in for a mod.
     * The levelset is intentionally NOT reset here so the selected mod
     * persists across deaths and restarts.  The user must explicitly pick
     * "Original Game" in the mod list to switch back. */
    if (!g_state.saves_swapped_in) {
        return;
    }

    if (saves_init(g_state.data_dir, g_state.ini_path) == 0) {
        saves_swap_out(g_state.active_mod_id);
    }
    g_state.saves_swapped_in = 0;
    g_state.active_mod_id[0] = '\0';
}

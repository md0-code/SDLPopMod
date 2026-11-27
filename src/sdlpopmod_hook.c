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
#else
typedef int rw_process_func_type(SDL_RWops* rw, void* data, size_t data_size);

void save_ingame_settings(void);
void process_ingame_settings_user_managed(SDL_RWops *rw,
                                          rw_process_func_type process_func);
#endif

typedef struct {
    char *data_dir;
    char *ini_path;
    char  active_mod_id[32];
    int   pending_levelset_switch;
    int   saves_swapped_in;   /* 1 when per-mod saves are in the active save dir */
    int   initialized;
    int   curl_ready;
} SDLPopModState;

static SDLPopModState g_state;
/* Manual downloads and the background worker share the same archive and extraction paths. */
#ifdef _WIN32
#include <windows.h>
static SRWLOCK download_lock = SRWLOCK_INIT;
static void lock_download(void) { AcquireSRWLockExclusive(&download_lock); }
static void unlock_download(void) { ReleaseSRWLockExclusive(&download_lock); }
#else
#include <pthread.h>
static pthread_mutex_t download_lock = PTHREAD_MUTEX_INITIALIZER;
static void lock_download(void) { pthread_mutex_lock(&download_lock); }
static void unlock_download(void) { pthread_mutex_unlock(&download_lock); }
#endif
enum { NEEDS_DOWNLOAD = 1, RETRY_SECONDS = 15 * 60 };
#ifndef SDLPOPMOD_CANCELLED
#define SDLPOPMOD_CANCELLED() scraper_cancelled()
#define NATIVE_WORKER 1
static SDL_Thread *sync_worker;
#endif

static time_t retry_after(void) {
    char *value = db_get_setting("download_retry_after");
    time_t until = value ? (time_t)strtoll(value, NULL, 10) : 0;
    free(value);
    return until;
}

int sdlpopmod_download_paused(void) {
    return retry_after() > time(NULL);
}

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
    start_level = -1;
    if (is_menu_shown) {
        menu_was_closed();
    }
    start_game();
#endif
}

#if !defined(SDLPOPMOD_HOOK_PREVIEW)
static int sdlpopmod_process_rw_write(SDL_RWops *rw, void *data, size_t data_size)
{
    return (int)SDL_RWwrite(rw, data, data_size, 1);
}

static int sdlpopmod_process_rw_read(SDL_RWops *rw, void *data, size_t data_size)
{
    return (int)SDL_RWread(rw, data, data_size, 1);
}

static int sdlpopmod_capture_user_settings(byte *buffer, size_t capacity,
                                           size_t *captured_size)
{
    SDL_RWops *rw;
    Sint64 size;

    rw = SDL_RWFromMem(buffer, (int)capacity);
    if (!rw) {
        return -1;
    }
    process_ingame_settings_user_managed(rw, sdlpopmod_process_rw_write);
    size = SDL_RWtell(rw);
    SDL_RWclose(rw);
    if (size < 0 || (size_t)size > capacity) {
        return -1;
    }
    *captured_size = (size_t)size;
    return 0;
}

static int sdlpopmod_restore_user_settings(const byte *buffer, size_t size)
{
    SDL_RWops *rw;

    rw = SDL_RWFromConstMem(buffer, (int)size);
    if (!rw) {
        return -1;
    }
    process_ingame_settings_user_managed(rw, sdlpopmod_process_rw_read);
    SDL_RWclose(rw);
    return 0;
}

static void apply_levelset_runtime_state_before_restart(void)
{
    byte user_settings[POP_MAX_OPTIONS_SIZE] = {0};
    size_t user_settings_size = 0;

    if (sdlpopmod_capture_user_settings(user_settings, sizeof(user_settings),
                                        &user_settings_size) != 0) {
        return;
    }

    /* Ctrl+R only restarts gameplay inside the same process. To make a newly
     * selected levelset take effect, refresh the runtime option state to the
     * same sequence used on startup: global options, then user overrides, then
     * levelset-specific options for the newly written INI levelset. */
    load_global_options();
    if (sdlpopmod_restore_user_settings(user_settings, user_settings_size) != 0) {
        return;
    }
    load_mod_options();
    save_ingame_settings();
}
#else
static void apply_levelset_runtime_state_before_restart(void)
{
}
#endif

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

static int download_mod(const char *mod_id, const char *data_dir, int allow_network);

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

static int refresh_catalog(void) {
    if (catalog_is_fresh()) return 0;
    if (sdlpopmod_download_paused()) return -1;
    char *xml = scraper_download_mods_xml();
    ModMetadata *mods = NULL;
    int count = 0, result = -1;
    if (xml && scraper_parse_mods_xml(xml, &mods, &count) == 0 && count > 0) {
        char *now = util_iso8601_now();
        if (now && db_upsert_mods(mods, count, now) == 0)
            result = db_set_setting("last_xml_fetch", now);
        free(now);
    }
    mod_metadata_array_free(mods, count);
    free(xml);
    return result;
}

static int sync_pending(const char *dir) {
    int retry = refresh_catalog() != 0;
    char **ids = NULL;
    int count = 0;
    if (db_query_pending_download_ids(&ids, &count) != 0) return -1;

    /* Recover local archives first, including sets supplied while the site was offline. */
    for (int i = 0; i < count && !SDLPOPMOD_CANCELLED(); ++i) {
        int local = download_mod(ids[i], dir, 0);
        if (local != NEEDS_DOWNLOAD) {
            if (local == 0) ui_notify_auto_download(NULL);
            free(ids[i]);
            ids[i] = NULL;
        }
    }
    for (int i = 0; i < count && !SDLPOPMOD_CANCELLED(); ++i) {
        if (!ids[i]) continue;
        if (sdlpopmod_download_paused()) { retry = 1; break; }
        ui_notify_auto_download(ids[i]);
        int result = download_mod(ids[i], dir, 1);
        ui_notify_auto_download(NULL);
        if (result == SCRAPER_RETRY_LATER) { retry = 1; break; }
    }
    for (int i = 0; i < count; ++i) free(ids[i]);
    free(ids);
    return retry ? SCRAPER_RETRY_LATER : 0;
}

static int sync_and_download_thread_fn(void *data) {
    while (!SDLPOPMOD_CANCELLED() && sync_pending(data) == SCRAPER_RETRY_LATER) {
        time_t now = time(NULL), until = retry_after();
        if (until <= now) until = now + RETRY_SECONDS;
        while (!SDLPOPMOD_CANCELLED() && time(NULL) < until) SDL_Delay(250);
    }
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

static int install_level(const char *mod_id, const char *data_dir, int allow_network)
{
    char *mods_dir     = util_path_join(data_dir, "levels");
    char *mod_dir      = util_path_join(mods_dir, mod_id);
    char *archive_path = util_path_join(mod_dir, "archive.zip");
    char *extract_dir  = util_path_join(mod_dir, "extracted");
    char *downloaded_at = NULL;
    int   is_downloaded = 0;
    int   have_archive = 0;
    int   rc = -1;

    if (!mods_dir || !mod_dir || !archive_path || !extract_dir) {
        goto cleanup;
    }

    if (db_get_download_state(mod_id, &is_downloaded) == 0 && is_downloaded == 2) {
        rc = 0;
        goto cleanup;
    }

    have_archive = util_file_exists(archive_path);

    if (have_archive && downloader_check_archive(archive_path) != 0) {
        if (remove(archive_path) != 0) goto cleanup;
        have_archive = 0;
    }
    if (!have_archive) {
        if (!allow_network) {
            rc = NEEDS_DOWNLOAD;
            goto cleanup;
        }
        if (sdlpopmod_download_paused()) {
            rc = SCRAPER_RETRY_LATER;
            goto cleanup;
        }
        int transfer = scraper_download_mod(mod_id, archive_path, download_progress_cb, NULL);
        if (transfer != 0) {
            if (transfer == SCRAPER_RETRY_LATER && !SDLPOPMOD_CANCELLED()) {
                char until[32];
                snprintf(until, sizeof until, "%lld", (long long)time(NULL) + RETRY_SECONDS);
                db_set_setting("download_retry_after", until);
                fprintf(stderr, "SDLPopMod: popot.org did not deliver the archive for %s; retrying in 15 minutes.\n", mod_id);
            }
            rc = transfer;
            goto cleanup;
        }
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

static int download_mod(const char *mod_id, const char *data_dir, int allow_network) {
    if (!mod_id) return -1;
    lock_download();
    int result = install_level(mod_id, data_dir, allow_network);
    unlock_download();
    return result;
}

/* ---------------------------------------------------------------------------
 * UICallbacks adapters
 * ---------------------------------------------------------------------------*/

static int cb_refresh_catalog(void *userdata)
{
    (void)userdata;
    return refresh_catalog();
}

static int cb_download_mod(const char *mod_id, void *userdata)
{
    return download_mod(mod_id, (const char *)userdata, 1);
}

/* ---------------------------------------------------------------------------
 * Public API
 * ---------------------------------------------------------------------------*/

void sdlpopmod_init(void)
{
    char *exe_dir;

    if (g_state.curl_ready) return;
    if (curl_global_init(CURL_GLOBAL_DEFAULT) != 0) return;
    g_state.curl_ready = 1;
#ifdef NATIVE_WORKER
    if (atexit(sdlpopmod_shutdown) != 0) { sdlpopmod_shutdown(); return; }
#endif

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
    SDL_Thread *worker = SDL_CreateThread(sync_and_download_thread_fn, "sdlpopmod_sync", g_state.data_dir);
#ifdef NATIVE_WORKER
    sync_worker = worker;
#else
    if (worker) SDL_DetachThread(worker);
#endif
}

/* In a host the shim has already joined its workers before releasing the catalog. */
void sdlpopmod_shutdown(void) {
    if (!g_state.curl_ready) return;
    scraper_cancel();
#ifdef NATIVE_WORKER
    if (sync_worker) SDL_WaitThread(sync_worker, NULL);
    sync_worker = NULL;
#endif
    db_close();
    saves_close();
    free(g_state.ini_path);
    free(g_state.data_dir);
    memset(&g_state, 0, sizeof g_state);
    curl_global_cleanup();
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
            db_set_setting("active_mod_id", NULL);
            db_set_setting("selected_mod_id", SDLPOPMOD_ORIGINAL_ID);
            g_state.active_mod_id[0] = '\0';
            apply_levelset_runtime_state_before_restart();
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

    snprintf(g_state.active_mod_id, sizeof(g_state.active_mod_id),
             "%s", selected);
    played_at = util_iso8601_now();
    db_record_mod_played(selected, played_at);
    db_set_setting("active_mod_id", selected);
    db_set_setting("selected_mod_id", selected);
    apply_levelset_runtime_state_before_restart();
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

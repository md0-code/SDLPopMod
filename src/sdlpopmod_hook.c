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

typedef struct {
    char *data_dir;
    char *ini_path;
    SDL_Renderer *renderer;
    SDL_Window *window;
    int initialized;
    int browser_active;
    int was_on_title_screen;
    char active_mod_id[32];
} HookState;

static HookState g_hook;

#if defined(__GNUC__) || defined(__clang__)
#define SDLPOPMOD_WEAK __attribute__((weak))
#else
#define SDLPOPMOD_WEAK
#endif

extern short start_level SDLPOPMOD_WEAK;
extern signed char is_menu_shown SDLPOPMOD_WEAK;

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

static void hook_draw_char(SDL_Renderer *renderer, int x, int y, char ch, int scale, SDL_Color color) {
    int row;
    int col;
    unsigned char bits;

    if ((unsigned char)ch >= 128) {
        ch = '?';
    }

    SDL_SetRenderDrawColor(renderer, color.r, color.g, color.b, color.a);
    for (row = 0; row < 8; ++row) {
        bits = font8x8_basic[(unsigned char)ch][row];
        for (col = 0; col < 8; ++col) {
            if (bits & (1u << (7 - col))) {
                SDL_Rect px = {x + col * scale, y + row * scale, scale, scale};
                SDL_RenderFillRect(renderer, &px);
            }
        }
    }
}

static void hook_draw_text(SDL_Renderer *renderer, int x, int y, const char *text, int scale, SDL_Color color) {
    int cursor_x = x;
    size_t i;

    if (!text) {
        return;
    }

    for (i = 0; text[i] != '\0'; ++i) {
        hook_draw_char(renderer, cursor_x, y, text[i], scale, color);
        cursor_x += 8 * scale;
    }
}

static char *hook_guess_ini_path(void) {
    if (util_file_exists("SDLPoP.ini")) {
        return util_strdup("SDLPoP.ini");
    }
    return util_strdup("SDLPoP.ini");
}

static int hook_set_levelset_path(const char *ini_path, const char *levelset_path) {
    IniDoc *doc;
    int rc;

    if (!ini_path) {
        return -1;
    }

    doc = spm_ini_load(ini_path);
    if (!doc) {
        return -1;
    }

    spm_ini_set(doc, "levelset", "levelset_name", levelset_path ? levelset_path : "");
    rc = spm_ini_save(doc, ini_path);
    spm_ini_free(doc);
    return rc;
}

static int hook_sync_catalog(const char *data_dir) {
    char *cache_dir = NULL;
    char *cache_path = NULL;
    char *xml = NULL;
    ModMetadata *mods = NULL;
    int count = 0;
    int rc = -1;
    char *fetched_at = NULL;

    if (db_open(data_dir) != 0 || db_migrate() != 0) {
        return -1;
    }

    cache_dir = util_path_join(data_dir, "cache");
    cache_path = util_path_join(cache_dir, "mods.xml");
    if (!cache_dir || !cache_path || util_mkdir_p(cache_dir) != 0) {
        goto cleanup;
    }

    xml = scraper_fetch_mods_xml(cache_path);
    if (!xml || scraper_parse_mods_xml(xml, &mods, &count) != 0) {
        goto cleanup;
    }

    fetched_at = util_iso8601_now();
    if (!fetched_at) {
        goto cleanup;
    }

    if (db_upsert_mods(mods, count, fetched_at) != 0 || db_set_setting("last_xml_fetch", fetched_at) != 0) {
        goto cleanup;
    }

    rc = 0;

cleanup:
    mod_metadata_array_free(mods, count);
    free(fetched_at);
    free(xml);
    free(cache_dir);
    free(cache_path);
    return rc;
}

static void hook_download_progress(const char *label, long long current, long long total, void *userdata) {
    (void)label;
    (void)current;
    (void)total;
    (void)userdata;
}

static int hook_download_mod(const char *mod_id, const char *data_dir) {
    char *mods_dir = NULL;
    char *mod_dir = NULL;
    char *archive_path = NULL;
    char *extract_dir = NULL;
    char *screens_dir = NULL;
    ModMetadata mod;
    int i;
    int rc = -1;
    char *downloaded_at = NULL;

    memset(&mod, 0, sizeof(mod));

    if (db_open(data_dir) != 0 || db_migrate() != 0) {
        return -1;
    }
    if (db_get_mod(mod_id, &mod) != 0) {
        return -1;
    }

    mods_dir = util_path_join(data_dir, "mods");
    mod_dir = util_path_join(mods_dir, mod_id);
    archive_path = util_path_join(mod_dir, "archive.zip");
    extract_dir = util_path_join(mod_dir, "extracted");
    screens_dir = util_path_join(mod_dir, "screenshots");
    if (!mods_dir || !mod_dir || !archive_path || !extract_dir || !screens_dir || util_mkdir_p(mod_dir) != 0) {
        goto cleanup;
    }

    if (scraper_download_mod(mod_id, archive_path, hook_download_progress, NULL) != 0 ||
        downloader_extract(archive_path, extract_dir) != 0 ||
        scraper_download_screenshots(mod_id, mod.n_screenshots, screens_dir) != 0) {
        goto cleanup;
    }

    downloaded_at = util_iso8601_now();
    if (!downloaded_at || db_mark_downloaded(mod_id, 2, downloaded_at, extract_dir) != 0) {
        goto cleanup;
    }

    for (i = 1; i <= mod.n_screenshots; ++i) {
        char filename[32];
        char *local_path;

        snprintf(filename, sizeof(filename), "%d.png", i);
        local_path = util_path_join(screens_dir, filename);
        if (!local_path) {
            goto cleanup;
        }
        if (util_file_exists(local_path) && db_set_screenshot_path(mod_id, i, local_path) != 0) {
            free(local_path);
            goto cleanup;
        }
        free(local_path);
    }

    rc = 0;

cleanup:
    free(downloaded_at);
    mod_metadata_free(&mod);
    free(mods_dir);
    free(mod_dir);
    free(archive_path);
    free(extract_dir);
    free(screens_dir);
    return rc;
}

static int hook_refresh_catalog_cb(void *userdata) {
    return hook_sync_catalog((const char *)userdata);
}

static int hook_download_mod_cb(const char *mod_id, void *userdata) {
    return hook_download_mod(mod_id, (const char *)userdata);
}

static void hook_push_start_key(void) {
    SDL_Event event;

    SDL_zero(event);
    event.type = SDL_KEYDOWN;
    event.key.state = SDL_PRESSED;
    event.key.keysym.sym = SDLK_RETURN;
    SDL_PushEvent(&event);

    SDL_zero(event);
    event.type = SDL_KEYUP;
    event.key.state = SDL_RELEASED;
    event.key.keysym.sym = SDLK_RETURN;
    SDL_PushEvent(&event);
}

static void hook_open_browser(void) {
    UICallbacks callbacks;
    char *selected_mod;
    char *mods_dir = NULL;
    char *mod_dir = NULL;
    char *extract_dir = NULL;
    char *played_at = NULL;

    if (g_hook.browser_active || !g_hook.renderer) {
        return;
    }

    if (!g_hook.window) {
        g_hook.window = SDL_GetKeyboardFocus();
        if (!g_hook.window) {
            g_hook.window = SDL_GetMouseFocus();
        }
    }

    if (!g_hook.window || !g_hook.data_dir || !g_hook.ini_path) {
        return;
    }

    callbacks.refresh_catalog = hook_refresh_catalog_cb;
    callbacks.download_mod = hook_download_mod_cb;
    callbacks.data_dir = g_hook.data_dir;
    callbacks.userdata = g_hook.data_dir;

    g_hook.browser_active = 1;
    if (ui_init(g_hook.window, g_hook.renderer, &callbacks) != 0) {
        g_hook.browser_active = 0;
        return;
    }

    selected_mod = (char *)ui_run_browser(g_hook.window, g_hook.renderer);
    ui_shutdown();
    g_hook.browser_active = 0;

    if (!selected_mod) {
        return;
    }

    mods_dir = util_path_join(g_hook.data_dir, "mods");
    mod_dir = util_path_join(mods_dir, selected_mod);
    extract_dir = util_path_join(mod_dir, "extracted");
    if (!mods_dir || !mod_dir || !extract_dir) {
        goto cleanup;
    }

    if (saves_init(g_hook.data_dir, g_hook.ini_path) == 0) {
        saves_swap_in(selected_mod);
    }
    if (hook_set_levelset_path(g_hook.ini_path, extract_dir) != 0) {
        goto cleanup;
    }

    snprintf(g_hook.active_mod_id, sizeof(g_hook.active_mod_id), "%s", selected_mod);
    played_at = util_iso8601_now();
    db_record_mod_played(selected_mod, played_at);
    db_set_setting("active_mod_id", selected_mod);
    hook_push_start_key();

cleanup:
    free(played_at);
    free(mods_dir);
    free(mod_dir);
    free(extract_dir);
    free(selected_mod);
}

int sdlpopmod_is_title_screen_active(void) {
#if defined(__GNUC__) || defined(__clang__)
    if (&start_level == NULL || &is_menu_shown == NULL) {
        return 0;
    }
#endif

    /* SDLPoP can show either the splash screen or the title sequence before a level starts. */
    return start_level < 0 && !is_menu_shown;
}

void sdlpopmod_draw_mods_option(SDL_Renderer *renderer) {
    int width = 0;
    int height = 0;
    int scale;
    int panel_w;
    int panel_h;
    SDL_Rect panel;
    SDL_Color gold = {244, 211, 147, 255};

    if (!renderer) {
        return;
    }

    SDL_GetRendererOutputSize(renderer, &width, &height);
    scale = (width >= 1600 || height >= 900) ? 2 : 1;
    panel_w = 13 * 8 * scale + 24 * scale;
    panel_h = 14 * scale + 16 * scale;
    panel.x = width - panel_w - 24 * scale;
    panel.y = height - panel_h - 20 * scale;
    panel.w = panel_w;
    panel.h = panel_h;

    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer, 39, 24, 11, 180);
    SDL_RenderFillRect(renderer, &panel);
    SDL_SetRenderDrawColor(renderer, 207, 170, 102, 255);
    SDL_RenderDrawRect(renderer, &panel);

    hook_draw_text(renderer, panel.x + 12 * scale, panel.y + 8 * scale, "MODS [M]", scale, gold);
}

void sdlpopmod_hook_init(SDL_Window *window, SDL_Renderer *renderer) {
    if (g_hook.initialized) {
        if (window) {
            g_hook.window = window;
        }
        if (renderer) {
            g_hook.renderer = renderer;
        }
        return;
    }

    memset(&g_hook, 0, sizeof(g_hook));
    g_hook.window = window;
    g_hook.renderer = renderer;
    g_hook.data_dir = util_resolve_data_dir(NULL);
    g_hook.ini_path = hook_guess_ini_path();
    if (g_hook.data_dir && db_open(g_hook.data_dir) == 0) {
        db_migrate();
    }

    g_hook.initialized = 1;
}

int sdlpopmod_handle_event(SDL_Window *window, SDL_Renderer *renderer, const SDL_Event *event) {
    if (!event) {
        return 1;
    }

    sdlpopmod_hook_init(window, renderer);
    if (window) {
        g_hook.window = window;
    }
    if (renderer) {
        g_hook.renderer = renderer;
    }

    if (g_hook.browser_active) {
        return 1;
    }

    if (event->type == SDL_KEYDOWN && sdlpopmod_is_title_screen_active()) {
        if ((event->key.keysym.mod & (KMOD_CTRL | KMOD_ALT | KMOD_GUI)) == 0 &&
            event->key.keysym.scancode == SDL_SCANCODE_M) {
            hook_open_browser();
            return 0;
        }
    }

    return 1;
}

void sdlpopmod_before_present(SDL_Window *window, SDL_Renderer *renderer) {
    sdlpopmod_hook_init(window, renderer);
    if (window) {
        g_hook.window = window;
    }
    if (renderer) {
        g_hook.renderer = renderer;
    }

    if (sdlpopmod_is_title_screen_active()) {
        sdlpopmod_draw_mods_option(renderer);
        if (!g_hook.was_on_title_screen && g_hook.active_mod_id[0] != '\0' &&
            g_hook.data_dir && g_hook.ini_path && saves_init(g_hook.data_dir, g_hook.ini_path) == 0) {
            saves_swap_out(g_hook.active_mod_id);
            hook_set_levelset_path(g_hook.ini_path, "");
            g_hook.active_mod_id[0] = '\0';
        }
        g_hook.was_on_title_screen = 1;
    } else {
        g_hook.was_on_title_screen = 0;
    }
}

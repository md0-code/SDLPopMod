#include "ui.h"

#include "database.h"
#include "scraper.h"
#include "sdlpopmod_hook.h"
#include "util.h"

#include <SDL.h>

#if defined(SDLPOPMOD_ENABLED) && !defined(SDLPOPMOD_HOOK_PREVIEW)
#include "common.h"
#include "generated_sets.h"
#include <SDL_image.h>
#endif
#include <SDL_image.h>

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *label;
    SDL_Rect rect;
    int enabled;
} UIButton;

typedef struct {
    char mod_id[32];
} UIDownloadTask;

typedef struct {
    SDL_Window *window;
    SDL_Renderer *renderer;
    UICallbacks callbacks;
    DbModBrowseEntry *mods;
    int mod_count;
    int selected;
    int hovered_button;
    int scroll_row;
    int running;
    int play_requested;
    int searching;
    int preview_index;
    int preview_result;
    int preview_wanted;
    int preview_ready;
    time_t next_import_check;
    char preview_id[32];
    int preview_generation;
    SDL_Surface *preview;
    SDL_Texture *preview_texture;
    int active;
    int notice;
    int downloaded_only;
    DbModSort sort;
    char search[128];
    char status[256];
    SDL_GameController *controller;
    SDL_mutex *download_mutex;
    SDL_cond *download_cond;
    SDL_Thread *download_thread;
    int download_stop;
    int download_refresh_needed;
    UIDownloadTask queued_tasks[64];
    int queued_task_count;
    char active_download_mod_id[32];
    char active_mod_id[32];
    char selected_mod_id[32];
    int download_result_set;  /* set under download_mutex; 1 after a MOD task completes */
    int download_result;      /* result of the last explicit level download */
} UIState;

static UIState g_ui;

static int ui_mod_download_is_pending(const char *mod_id);
static void ui_queue_task(const char *mod_id);

static const char *ui_display_text(const char *text, const char *fallback, char *buffer, size_t buffer_size) {
    size_t read_index;
    size_t write_index = 0;

    if (!buffer || buffer_size == 0) {
        return fallback ? fallback : "";
    }

    if (!text || !*text) {
        buffer[0] = '\0';
        return fallback ? fallback : "";
    }

    for (read_index = 0; text[read_index] != '\0' && write_index + 1 < buffer_size; ++read_index) {
        unsigned char ch = (unsigned char)text[read_index];

        if (ch == '?') {
            continue;
        }

        if (ch == ',') {
            while (write_index > 0 && buffer[write_index - 1] == ' ') {
                --write_index;
            }
            if (write_index == 0 || buffer[write_index - 1] == ',') {
                continue;
            }
            buffer[write_index++] = ',';
            if (write_index + 1 < buffer_size) {
                buffer[write_index++] = ' ';
            }
            continue;
        }

        if (isspace(ch)) {
            if (write_index == 0 || buffer[write_index - 1] == ' ') {
                continue;
            }
            buffer[write_index++] = ' ';
            continue;
        }

        buffer[write_index++] = (char)ch;
    }

    while (write_index > 0 && (isspace((unsigned char)buffer[write_index - 1]) || buffer[write_index - 1] == ',')) {
        --write_index;
    }
    buffer[write_index] = '\0';

    return write_index > 0 ? buffer : (fallback ? fallback : "");
}

/* Public domain 8x8 bitmap font, truncated to basic ASCII. */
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

static SDL_Color ui_color(unsigned char r, unsigned char g, unsigned char b) {
    SDL_Color c = {r, g, b, 255};
    return c;
}

static SDL_Rect ui_rect(int x, int y, int w, int h) {
    SDL_Rect rect = {x, y, w, h};
    return rect;
}

static int ui_max_int(int a, int b) {
    return a > b ? a : b;
}

static int ui_min_int(int a, int b) {
    return a < b ? a : b;
}

static int ui_scale_unit(void) {
    int drawable_w = 0;
    int drawable_h = 0;
    int window_w = 0;
    int window_h = 0;
    int dpi_scale = 1;
    int size_scale = 1;

    SDL_GetRendererOutputSize(g_ui.renderer, &drawable_w, &drawable_h);
    SDL_GetWindowSize(g_ui.window, &window_w, &window_h);

    if (window_w > 0 && window_h > 0) {
        dpi_scale = ui_max_int((drawable_w + window_w - 1) / window_w,
                               (drawable_h + window_h - 1) / window_h);
    }

    if (drawable_w >= 1800 || drawable_h >= 1080) {
        size_scale = 2;
    }
    if (drawable_w >= 3000 || drawable_h >= 1800) {
        size_scale = 3;
    }

    return ui_max_int(1, ui_max_int(dpi_scale, size_scale));
}

static int ui_px(int value, int scale) {
    return value * scale;
}

static void ui_fill_rect(SDL_Renderer *renderer, const SDL_Rect *rect, SDL_Color color) {
    SDL_SetRenderDrawColor(renderer, color.r, color.g, color.b, color.a);
    SDL_RenderFillRect(renderer, rect);
}

static void ui_draw_rect(SDL_Renderer *renderer, const SDL_Rect *rect, SDL_Color color) {
    SDL_SetRenderDrawColor(renderer, color.r, color.g, color.b, color.a);
    SDL_RenderDrawRect(renderer, rect);
}

static void ui_draw_char(SDL_Renderer *renderer, int x, int y, char ch, int scale, SDL_Color color) {
    int row;
    int col;
    unsigned char bits;
    if ((unsigned char)ch >= 128) {
        ch = '?';
    }
    SDL_SetRenderDrawColor(renderer, color.r, color.g, color.b, 255);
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

static void ui_draw_text(SDL_Renderer *renderer, int x, int y, const char *text, int scale, SDL_Color color) {
    int cursor_x = x;
    size_t i;
    if (!text) {
        return;
    }
    for (i = 0; text[i] != '\0'; ++i) {
        if (text[i] == '\n') {
            y += 8 * scale + scale;
            cursor_x = x;
            continue;
        }
        ui_draw_char(renderer, cursor_x, y, text[i], scale, color);
        cursor_x += 8 * scale;
    }
}

static void ui_draw_text_clipped(SDL_Renderer *renderer, int x, int y, int max_width, const char *text, int scale, SDL_Color color) {
    int max_chars = max_width / (8 * scale);
    int i;
    if (!text || max_chars <= 0) {
        return;
    }
    for (i = 0; i < max_chars && text[i] != '\0'; ++i) {
        ui_draw_char(renderer, x + i * 8 * scale, y, text[i], scale, color);
    }
    if (text[i] != '\0' && max_chars >= 3) {
        ui_draw_char(renderer, x + (max_chars - 3) * 8 * scale, y, '.', scale, color);
        ui_draw_char(renderer, x + (max_chars - 2) * 8 * scale, y, '.', scale, color);
        ui_draw_char(renderer, x + (max_chars - 1) * 8 * scale, y, '.', scale, color);
    }
}

static int ui_wrap_text(const char *text, int chars_per_line, char lines[][160], int max_lines) {
    char buffer[2048];
    char *word;
    char *saveptr = NULL;
    int line = 0;
    int col = 0;

    if (!text || chars_per_line <= 0 || max_lines <= 0) {
        return 0;
    }

    snprintf(buffer, sizeof(buffer), "%s", text);
    lines[0][0] = '\0';
    for (word = util_strtok_next(buffer, " \t\r\n", &saveptr); word; word = util_strtok_next(NULL, " \t\r\n", &saveptr)) {
        int len = (int)strlen(word);
        if (col != 0 && col + 1 + len > chars_per_line) {
            ++line;
            col = 0;
            if (line >= max_lines) {
                return max_lines;
            }
            lines[line][0] = '\0';
        }
        if (col != 0) {
            strcat(lines[line], " ");
            ++col;
        }
        strncat(lines[line], word, sizeof(lines[line]) - strlen(lines[line]) - 1);
        col += len;
    }
    return line + 1;
}

static const char *sort_label(DbModSort sort) {
    switch (sort) {
        case DB_MOD_SORT_YEAR: return "Sort: YEAR";
        case DB_MOD_SORT_ENJOYMENT: return "Sort: RATING";
        case DB_MOD_SORT_PLAY_COUNT: return "Sort: COUNT";
        case DB_MOD_SORT_LAST_PLAYED: return "Sort: PLAYED";
        case DB_MOD_SORT_NAME:
        default: return "Sort: NAME";
    }
}

static void ui_set_status(const char *text) {
    snprintf(g_ui.status, sizeof(g_ui.status), "%s", text ? text : "");
    g_ui.notice = 1;
}

/*
 * Called from any thread (including the background catalog and import thread).
 * mod_id_or_null: non-NULL while a download is in progress, NULL when done.
 * When NULL is passed the mod list is scheduled for refresh so newly
 * downloaded mods appear automatically.
 */
/* This worker outlives the menu, so its notifications must outlive g_ui and its mutex. */
static SDL_SpinLock auto_lock;
static char auto_id[64];
static int auto_refresh;

void ui_notify_auto_download(const char *mod_id_or_null) {
    SDL_AtomicLock(&auto_lock);
    snprintf(auto_id, sizeof(auto_id), "%s", mod_id_or_null ? mod_id_or_null : "");
    if (!mod_id_or_null) auto_refresh = 1;
    SDL_AtomicUnlock(&auto_lock);
}

static int poll_auto_download(char *id, size_t capacity) {
    SDL_AtomicLock(&auto_lock);
    int refresh = auto_refresh;
    auto_refresh = 0;
    if (id) snprintf(id, capacity, "%s", auto_id);
    SDL_AtomicUnlock(&auto_lock);
    return refresh;
}

static int ui_is_original_entry(const DbModBrowseEntry *entry) {
    return entry && entry->id && strcmp(entry->id, SDLPOPMOD_ORIGINAL_ID) == 0;
}

static void ui_load_selection_ids(void) {
    char *active_mod_id = db_get_setting("active_mod_id");
    char *selected_mod_id = db_get_setting("selected_mod_id");

    g_ui.active_mod_id[0] = '\0';
    g_ui.selected_mod_id[0] = '\0';

    if (active_mod_id) {
        snprintf(g_ui.active_mod_id, sizeof(g_ui.active_mod_id), "%s", active_mod_id);
        free(active_mod_id);
    }
    if (selected_mod_id) {
        snprintf(g_ui.selected_mod_id, sizeof(g_ui.selected_mod_id), "%s", selected_mod_id);
        free(selected_mod_id);
    }
    if (g_ui.selected_mod_id[0] == '\0' && g_ui.active_mod_id[0] != '\0') {
        snprintf(g_ui.selected_mod_id, sizeof(g_ui.selected_mod_id), "%s", g_ui.active_mod_id);
    }
}

static int ui_find_mod_index_by_id(const char *mod_id) {
    int i;

    if (!mod_id || !*mod_id) {
        return -1;
    }
    for (i = 0; i < g_ui.mod_count; ++i) {
        if (g_ui.mods[i].id && strcmp(g_ui.mods[i].id, mod_id) == 0) {
            return i;
        }
    }
    return -1;
}

static void ui_persist_selected_mod_id(void) {
    if (g_ui.selected < 0 || g_ui.selected >= g_ui.mod_count || !g_ui.mods[g_ui.selected].id) {
        return;
    }
    db_set_setting("selected_mod_id", g_ui.mods[g_ui.selected].id);
    snprintf(g_ui.selected_mod_id, sizeof(g_ui.selected_mod_id), "%s", g_ui.mods[g_ui.selected].id);
}

static int ui_is_active_entry(const DbModBrowseEntry *entry) {
    if (!entry || !entry->id) {
        return 0;
    }
    if (g_ui.active_mod_id[0] == '\0') {
        return ui_is_original_entry(entry);
    }
    return strcmp(entry->id, g_ui.active_mod_id) == 0;
}

#if !defined(SDLPOPMOD_ENABLED) || defined(SDLPOPMOD_HOOK_PREVIEW)
static int ui_prepend_original_entry(DbModBrowseEntry **mods, int *count) {
    DbModBrowseEntry *extended;

    if (!mods || !count) {
        return -1;
    }

    extended = (DbModBrowseEntry *)calloc((size_t)(*count + 1), sizeof(*extended));
    if (!extended) {
        return -1;
    }

    extended[0].id = util_strdup(SDLPOPMOD_ORIGINAL_ID);
    extended[0].name = util_strdup("Original Game");
    extended[0].description = util_strdup("The original Prince of Persia levels, no modifications.");
    extended[0].authors = util_strdup("Built-in");
    extended[0].tags = util_strdup("original-game");
    extended[0].is_downloaded = 2;
    if (!extended[0].id || !extended[0].name || !extended[0].description || !extended[0].authors || !extended[0].tags) {
        db_free_browse_entries(extended, 1);
        return -1;
    }

    if (*count > 0) {
        memcpy(extended + 1, *mods, (size_t)(*count) * sizeof(**mods));
    }
    free(*mods);
    *mods = extended;
    *count += 1;
    return 0;
}

#endif

static int ui_reload_mods_ex(int preserve_selection) {
    DbModQuery query;
    DbModBrowseEntry *mods = NULL;
    int count = 0;
    char selected_id[32];
    int preferred_index = -1;

    selected_id[0] = '\0';
    if (preserve_selection &&
        g_ui.selected >= 0 && g_ui.selected < g_ui.mod_count &&
        g_ui.mods && g_ui.mods[g_ui.selected].id) {
        snprintf(selected_id, sizeof(selected_id), "%s", g_ui.mods[g_ui.selected].id);
    }

    query.search = g_ui.search;
    query.downloaded_only = g_ui.downloaded_only;
    query.sort = g_ui.sort;

    if (db_query_mods(&query, &mods, &count) != 0) {
        ui_set_status("Failed to query local catalog.");
        return -1;
    }
#if !defined(SDLPOPMOD_ENABLED) || defined(SDLPOPMOD_HOOK_PREVIEW)
    if (!g_ui.search[0] && ui_prepend_original_entry(&mods, &count) != 0) {
        db_free_browse_entries(mods, count);
        ui_set_status("Failed to build the menu list.");
        return -1;
    }

#endif
    db_free_browse_entries(g_ui.mods, g_ui.mod_count);
    g_ui.mods = mods;
    g_ui.mod_count = count;
    ui_load_selection_ids();
    if (selected_id[0] != '\0') {
        preferred_index = ui_find_mod_index_by_id(selected_id);
    }
    if (preferred_index < 0 && g_ui.selected_mod_id[0] != '\0') {
        preferred_index = ui_find_mod_index_by_id(g_ui.selected_mod_id);
    }
    if (preferred_index < 0 && g_ui.active_mod_id[0] != '\0') {
        preferred_index = ui_find_mod_index_by_id(g_ui.active_mod_id);
    }
    if (preferred_index >= 0) {
        g_ui.selected = preferred_index;
    }
    if (g_ui.selected >= g_ui.mod_count) {
        g_ui.selected = g_ui.mod_count > 0 ? g_ui.mod_count - 1 : 0;
    }
    if (g_ui.selected < 0) {
        g_ui.selected = 0;
    }
    if (g_ui.scroll_row < 0) {
        g_ui.scroll_row = 0;
    }
    snprintf(g_ui.status, sizeof(g_ui.status), "%d matching entries", g_ui.mod_count);
    g_ui.notice = 0;
    return 0;
}

static int ui_reload_mods(void) {
    return ui_reload_mods_ex(1);
}

static int point_in_rect(int x, int y, const SDL_Rect *rect) {
    return rect && x >= rect->x && x < rect->x + rect->w && y >= rect->y && y < rect->y + rect->h;
}

static void ui_refresh_catalog(void) {
    int rc = 0;

    if (g_ui.callbacks.refresh_catalog) {
        rc = g_ui.callbacks.refresh_catalog(g_ui.callbacks.userdata);
    }

    if (rc == 0) {
        ui_reload_mods();
        ui_set_status("Catalog refreshed.");
    } else {
        ui_set_status("Catalog refresh failed.");
    }
}

static void ui_cycle_sort(void) {
    g_ui.sort = (DbModSort)(((int)g_ui.sort + 1) % (DB_MOD_SORT_LAST_PLAYED + 1));
    g_ui.selected = 0;
    g_ui.scroll_row = 0;
    ui_reload_mods_ex(0);
    ui_persist_selected_mod_id();
}

static void ui_cycle_sort_prev(void) {
    int n = DB_MOD_SORT_LAST_PLAYED + 1;
    g_ui.sort = (DbModSort)(((int)g_ui.sort + n - 1) % n);
    g_ui.selected = 0;
    g_ui.scroll_row = 0;
    ui_reload_mods_ex(0);
    ui_persist_selected_mod_id();
}

static void ui_download_selected(void) {
    DbModBrowseEntry *entry;

    if (g_ui.mod_count <= 0 || g_ui.selected < 0 || g_ui.selected >= g_ui.mod_count) {
        return;
    }

    entry = &g_ui.mods[g_ui.selected];
    if (ui_is_original_entry(entry)) {
        return;
    }
    if (entry->is_downloaded == 2) {
        ui_set_status("Selected mod is already available locally.");
        return;
    }
    if (ui_mod_download_is_pending(entry->id)) {
        ui_set_status("Selected mod is already queued for download.");
        return;
    }

    ui_queue_task(entry->id);
    ui_set_status("Queued mod download in background.");
}

static int ui_queue_contains(const char *mod_id) {
    int i;
    if (!mod_id) {
        return 0;
    }
    if (g_ui.active_download_mod_id[0] != '\0' &&
        strcmp(g_ui.active_download_mod_id, mod_id) == 0) {
        return 1;
    }
    for (i = 0; i < g_ui.queued_task_count; ++i) {
        if (strcmp(g_ui.queued_tasks[i].mod_id, mod_id) == 0) {
            return 1;
        }
    }
    return 0;
}

static int ui_mod_download_is_pending(const char *mod_id) {
    if (!g_ui.download_mutex) return 0;
    SDL_LockMutex(g_ui.download_mutex);
    int pending = ui_queue_contains(mod_id);
    SDL_UnlockMutex(g_ui.download_mutex);
    return pending;
}

static void ui_queue_task(const char *mod_id) {
    if (!mod_id || !g_ui.download_mutex || !g_ui.download_cond) {
        return;
    }

    SDL_LockMutex(g_ui.download_mutex);
    if (!ui_queue_contains(mod_id) &&
        g_ui.queued_task_count < (int)(sizeof(g_ui.queued_tasks) / sizeof(g_ui.queued_tasks[0]))) {
        snprintf(g_ui.queued_tasks[g_ui.queued_task_count].mod_id,
                 sizeof(g_ui.queued_tasks[g_ui.queued_task_count].mod_id),
                 "%s",
                 mod_id);
        ++g_ui.queued_task_count;
        SDL_CondSignal(g_ui.download_cond);
    }
    SDL_UnlockMutex(g_ui.download_mutex);
}

static char *preview_path(const char *id, int index, const char *folder) {
    char relative[128];
    if (!id || !*id || strspn(id, "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_-") != strlen(id)) return NULL;
    snprintf(relative, sizeof(relative), "%s/%s/screenshots/%d.png", folder, id, index);
    return util_path_join(g_ui.callbacks.data_dir, relative);
}

static int preview_cancelled(void *userdata) {
    const int generation = *(const int *)userdata;
    SDL_LockMutex(g_ui.download_mutex);
    int cancelled = g_ui.download_stop || generation != g_ui.preview_generation;
    SDL_UnlockMutex(g_ui.download_mutex);
    return cancelled;
}

static int ui_download_worker(void *userdata) {
    (void)userdata;
    for (;;) {
        UIDownloadTask task;
        int cb_result = 0;

        memset(&task, 0, sizeof(task));

        SDL_LockMutex(g_ui.download_mutex);
        while (!g_ui.download_stop && g_ui.queued_task_count == 0 && !g_ui.preview_wanted) {
            SDL_CondWait(g_ui.download_cond, g_ui.download_mutex);
        }
        if (g_ui.download_stop) {
            SDL_UnlockMutex(g_ui.download_mutex);
            break;
        }

        if (!g_ui.queued_task_count && g_ui.preview_wanted) {
            char id[32];
            int index = g_ui.preview_wanted;
            int generation = g_ui.preview_generation;
            snprintf(id, sizeof(id), "%s", g_ui.preview_id);
            g_ui.preview_wanted = 0;
            SDL_UnlockMutex(g_ui.download_mutex);
            char *path = preview_path(id, index, "levels");
            int ok = path && scraper_download_screenshot(id, index, path, preview_cancelled, &generation) == 0;
            free(path);
            SDL_LockMutex(g_ui.download_mutex);
            if (g_ui.preview_generation == generation) {
                g_ui.preview_ready = 1;
                g_ui.preview_result = ok;
            }
            SDL_UnlockMutex(g_ui.download_mutex);
            continue;
        }
        task = g_ui.queued_tasks[0];
        memmove(g_ui.queued_tasks, g_ui.queued_tasks + 1,
                (size_t)(g_ui.queued_task_count - 1) * sizeof(g_ui.queued_tasks[0]));
        --g_ui.queued_task_count;
        snprintf(g_ui.active_download_mod_id, sizeof(g_ui.active_download_mod_id), "%s", task.mod_id);
        SDL_UnlockMutex(g_ui.download_mutex);

        if (g_ui.callbacks.download_mod) {
            cb_result = g_ui.callbacks.download_mod(task.mod_id, g_ui.callbacks.userdata);
        }

        SDL_LockMutex(g_ui.download_mutex);
        g_ui.active_download_mod_id[0] = '\0';
        g_ui.download_result_set = 1;
        g_ui.download_result = cb_result;
        g_ui.download_refresh_needed = 1;
        SDL_UnlockMutex(g_ui.download_mutex);
    }

    return 0;
}
static void ui_show_download_result(int result) {
    if (result == SDLPOPMOD_WAITING_FOR_BROWSER) ui_set_status("Waiting for the browser download.");
    else if (result == 0) ui_set_status("Download complete.");
    else ui_set_status("Download unavailable. Try again later.");
}

static void ui_ensure_selection_visible(int columns, int rows_per_page) {
    int row;
    if (g_ui.mod_count <= 0) {
        g_ui.scroll_row = 0;
        return;
    }
    if (g_ui.selected < 0) {
        g_ui.selected = 0;
    }
    if (g_ui.selected >= g_ui.mod_count) {
        g_ui.selected = g_ui.mod_count - 1;
    }
    row = g_ui.selected / columns;
    if (row < g_ui.scroll_row) {
        g_ui.scroll_row = row;
    }
    if (row >= g_ui.scroll_row + rows_per_page) {
        g_ui.scroll_row = row - rows_per_page + 1;
    }
    if (g_ui.scroll_row < 0) {
        g_ui.scroll_row = 0;
    }
}

static void ui_render_button(const UIButton *button, int highlighted) {
    int scale = ui_scale_unit();
    int text_scale = scale;
    SDL_Color fill = highlighted ? ui_color(113, 78, 44) : ui_color(54, 56, 62);
    SDL_Color border = button->enabled ? ui_color(221, 190, 124) : ui_color(110, 110, 110);
    SDL_Color text = button->enabled ? ui_color(246, 228, 188) : ui_color(180, 180, 180);

    ui_fill_rect(g_ui.renderer, &button->rect, fill);
    ui_draw_rect(g_ui.renderer, &button->rect, border);
    ui_draw_text_clipped(g_ui.renderer, button->rect.x + ui_px(8, scale), button->rect.y + ui_px(8, scale),
                         button->rect.w - ui_px(16, scale), button->label, text_scale, text);
}

static void ui_render_card(const DbModBrowseEntry *entry, const SDL_Rect *rect, int selected) {
    int scale = ui_scale_unit();
    int text_scale = scale;
    SDL_Color bg = selected ? ui_color(92, 66, 36) : ui_color(42, 46, 52);
    SDL_Color border = selected ? ui_color(239, 206, 135) : ui_color(97, 108, 120);
    SDL_Color text = ui_color(240, 231, 214);
    SDL_Rect thumb = ui_rect(rect->x + ui_px(8, scale), rect->y + ui_px(8, scale),
                             rect->w - ui_px(16, scale), rect->h / 2);
    char meta[64];
    char title[160];
    const char *availability = entry->is_downloaded == 2 ? "READY" : "REMOTE";

    if (ui_mod_download_is_pending(entry->id)) {
        availability = "QUEUED";
    }

    ui_fill_rect(g_ui.renderer, rect, bg);
    ui_draw_rect(g_ui.renderer, rect, border);

    if (ui_is_original_entry(entry)) {
        ui_fill_rect(g_ui.renderer, &thumb, ui_color(48, 54, 62));
        ui_draw_text(g_ui.renderer, thumb.x + ui_px(8, scale), thumb.y + ui_px(8, scale), "ORIGINAL", text_scale,
                     ui_color(245, 229, 189));
        ui_draw_text_clipped(g_ui.renderer, rect->x + ui_px(8, scale), rect->y + rect->h / 2 + ui_px(12, scale),
                             rect->w - ui_px(16, scale), ui_display_text(entry->name, "(untitled)", title, sizeof(title)), text_scale, text);
        ui_draw_text_clipped(g_ui.renderer, rect->x + ui_px(8, scale), rect->y + rect->h / 2 + ui_px(28, scale),
                             rect->w - ui_px(16, scale), "Vanilla level set", text_scale, ui_color(209, 183, 124));
        ui_draw_text_clipped(g_ui.renderer, rect->x + ui_px(8, scale), rect->y + rect->h / 2 + ui_px(44, scale),
                             rect->w - ui_px(16, scale), "Restores original saves", text_scale, ui_color(183, 198, 213));
        return;
    }

    ui_fill_rect(g_ui.renderer, &thumb, ui_color(60, 64, 71));
    {
        int x;
        for (x = 0; x < thumb.w; x += ui_px(16, scale)) {
            SDL_SetRenderDrawColor(g_ui.renderer, 78, 84, 92, 255);
            SDL_RenderDrawLine(g_ui.renderer, thumb.x + x, thumb.y, thumb.x, thumb.y + x);
        }
        ui_draw_text(g_ui.renderer, thumb.x + ui_px(8, scale), thumb.y + ui_px(8, scale), "NO SHOT", text_scale,
                     ui_color(197, 197, 197));
    }

    ui_draw_text_clipped(g_ui.renderer, rect->x + ui_px(8, scale), rect->y + rect->h / 2 + ui_px(12, scale),
                         rect->w - ui_px(16, scale), ui_display_text(entry->name, "(untitled)", title, sizeof(title)), text_scale, text);
    snprintf(meta, sizeof(meta), "%d  %dlv  %s", entry->creation_year, entry->levels_changed, availability);
    ui_draw_text_clipped(g_ui.renderer, rect->x + ui_px(8, scale), rect->y + rect->h / 2 + ui_px(28, scale),
                         rect->w - ui_px(16, scale), meta, text_scale, ui_color(209, 183, 124));
    ui_draw_text_clipped(g_ui.renderer, rect->x + ui_px(8, scale), rect->y + rect->h / 2 + ui_px(44, scale),
                         rect->w - ui_px(16, scale), ui_display_text(entry->authors, "Unknown", meta, sizeof(meta)), text_scale,
                         ui_color(183, 198, 213));
}

static SDL_Surface *load_preview(const DbModBrowseEntry *entry, int index) {
    const char *folders[] = {"levels", "mods"}; /* Old installations cached under mods/. */
    for (int i = 0; i < 2; ++i) {
        char *path = preview_path(entry->id, index, folders[i]);
        SDL_Surface *image = path && util_file_exists(path) ? IMG_Load(path) : NULL;
        free(path);
        if (image) return image;
    }
    char name[64];
    snprintf(name, sizeof(name), "%s_%d.png", entry->id, index);
    char *download = sdlpopmod_find_import(name);
    SDL_Surface *image = download ? IMG_Load(download) : NULL;
    if (image) {
        char *path = preview_path(entry->id, index, "levels");
        if (path && util_copy_file(download, path) != 0) remove(path);
        free(path);
    }
    free(download);
    return image;
}

static void select_preview(const DbModBrowseEntry *entry, int index) {
    SDL_DestroyTexture(g_ui.preview_texture);
    g_ui.preview_texture = NULL;
    SDL_FreeSurface(g_ui.preview);
    g_ui.preview = index ? load_preview(entry, index) : NULL;
    g_ui.preview_index = index;
    g_ui.next_import_check = 0;
    SDL_LockMutex(g_ui.download_mutex);
    ++g_ui.preview_generation;
    g_ui.preview_ready = 0;
    g_ui.preview_wanted = 0;
    g_ui.preview_result = 0;
    snprintf(g_ui.preview_id, sizeof(g_ui.preview_id), "%s", entry->id);
    if (index && !g_ui.preview && entry->n_screenshots != 0 && !ui_is_original_entry(entry)) {
        g_ui.preview_wanted = index;
        g_ui.preview_result = -1;
        SDL_CondSignal(g_ui.download_cond);
    }
    SDL_UnlockMutex(g_ui.download_mutex);
}

static int update_preview(const DbModBrowseEntry *entry) {
    SDL_LockMutex(g_ui.download_mutex);
    int result = g_ui.preview_result;
    int ready = g_ui.preview_ready;
    g_ui.preview_ready = 0;
    SDL_UnlockMutex(g_ui.download_mutex);
    int check_import = g_ui.next_import_check && time(NULL) >= g_ui.next_import_check;
    if (!g_ui.preview && ((ready && result == 1) || check_import))
        g_ui.preview = load_preview(entry, g_ui.preview_index);
    if (check_import) g_ui.next_import_check = g_ui.preview ? 0 : time(NULL) + 2;
    return result;
}

static void open_selected_download(void) {
    const DbModBrowseEntry *entry = g_ui.mod_count ? &g_ui.mods[g_ui.selected] : NULL;
    const char *id = entry && !ui_is_original_entry(entry) ? entry->id : NULL;
    if (sdlpopmod_open_download_page(id, g_ui.preview_index) != 0) {
        ui_set_status("Browser could not be opened.");
    } else if (id && g_ui.preview_index) {
        g_ui.next_import_check = time(NULL) + 1;
        ui_set_status("Save the PNG to Downloads.");
    } else {
        ui_set_status(id ? "Save the ZIP to Downloads." : "Save mods.xml to Downloads.");
    }
}

static void ui_render_detail(const DbModBrowseEntry *entry, const SDL_Rect *pane) {
    int scale = ui_scale_unit();
    int small_text_scale = scale;
    int title_scale = scale * 2;
    char lines[8][160];
    char meta[160];
    char title[160];
    int line_count;
    SDL_Rect hero = ui_rect(pane->x + ui_px(12, scale), pane->y + ui_px(12, scale),
                            pane->w - ui_px(24, scale), ui_px(180, scale));

    ui_fill_rect(g_ui.renderer, pane, ui_color(29, 31, 35));
    ui_draw_rect(g_ui.renderer, pane, ui_color(142, 120, 80));

    if (ui_is_original_entry(entry)) {
        ui_fill_rect(g_ui.renderer, &hero, ui_color(61, 67, 76));
        ui_draw_text(g_ui.renderer, hero.x + ui_px(16, scale), hero.y + ui_px(16, scale), "ORIGINAL GAME",
                     small_text_scale, ui_color(246, 231, 200));
        ui_draw_text_clipped(g_ui.renderer, pane->x + ui_px(12, scale), pane->y + ui_px(208, scale),
                             pane->w - ui_px(24, scale), ui_display_text(entry->name, "(untitled)", title, sizeof(title)), title_scale,
                             ui_color(246, 231, 200));
        ui_draw_text_clipped(g_ui.renderer, pane->x + ui_px(12, scale), pane->y + ui_px(230, scale),
                             pane->w - ui_px(24, scale), "The original Prince of Persia levels.", small_text_scale,
                             ui_color(188, 210, 233));
        ui_draw_text_clipped(g_ui.renderer, pane->x + ui_px(12, scale), pane->y + ui_px(246, scale),
                             pane->w - ui_px(24, scale), "Selecting this entry clears levelset_name and restores vanilla saves.",
                             small_text_scale, ui_color(210, 189, 135));
        return;
    }

    ui_fill_rect(g_ui.renderer, &hero, ui_color(61, 67, 76));
    if (g_ui.preview_index && strcmp(g_ui.preview_id, entry->id) != 0) select_preview(entry, 0);
    int result = g_ui.preview_index ? update_preview(entry) : 0;
    if (g_ui.preview) {
        if (!g_ui.preview_texture) g_ui.preview_texture = SDL_CreateTextureFromSurface(g_ui.renderer, g_ui.preview);
        SDL_Rect dst = hero;
        int w = g_ui.preview->w, h = g_ui.preview->h;
        if (w * dst.h > h * dst.w) dst.h = h * dst.w / w; else dst.w = w * dst.h / h;
        dst.x += (hero.w - dst.w) / 2;
        dst.y += (hero.h - dst.h) / 2;
        if (g_ui.preview_texture) SDL_RenderCopy(g_ui.renderer, g_ui.preview_texture, NULL, &dst);
    } else ui_draw_text(g_ui.renderer, hero.x + ui_px(16, scale), hero.y + ui_px(16, scale),
                        !g_ui.preview_index ? "F2: SCREENSHOT" : result < 0 ? "LOADING..." : "O: OPEN IN BROWSER",
                        small_text_scale, ui_color(202, 202, 202));
    ui_draw_text_clipped(g_ui.renderer, pane->x + ui_px(12, scale), pane->y + ui_px(208, scale),
                         pane->w - ui_px(24, scale), ui_display_text(entry->name, "(untitled)", title, sizeof(title)), title_scale,
                         ui_color(246, 231, 200));
    snprintf(meta, sizeof(meta), "Author: %s", ui_display_text(entry->authors, "Unknown", lines[0], sizeof(lines[0])));
    ui_draw_text_clipped(g_ui.renderer, pane->x + ui_px(12, scale), pane->y + ui_px(230, scale),
                         pane->w - ui_px(24, scale), meta, small_text_scale, ui_color(188, 210, 233));
    snprintf(meta, sizeof(meta), "Tags: %s", entry->tags && *entry->tags ? entry->tags : "none");
    ui_draw_text_clipped(g_ui.renderer, pane->x + ui_px(12, scale), pane->y + ui_px(246, scale),
                         pane->w - ui_px(24, scale), meta, small_text_scale, ui_color(210, 189, 135));
    snprintf(meta, sizeof(meta), "Year %d  Levels %d  Rating %.2f  Played %d",
             entry->creation_year, entry->levels_changed, entry->enjoyment_score, entry->play_count);
    ui_draw_text_clipped(g_ui.renderer, pane->x + ui_px(12, scale), pane->y + ui_px(262, scale),
                         pane->w - ui_px(24, scale), meta, small_text_scale, ui_color(215, 215, 215));

    memset(lines, 0, sizeof(lines));
    line_count = ui_wrap_text(ui_display_text(entry->description, "No description available.", meta, sizeof(meta)),
                              (pane->w - ui_px(24, scale)) / (8 * small_text_scale), lines, 8);
    for (int i = 0; i < line_count; ++i) {
        ui_draw_text_clipped(g_ui.renderer, pane->x + ui_px(12, scale), pane->y + ui_px(294, scale) + i * ui_px(16, scale),
                             pane->w - ui_px(24, scale), lines[i], small_text_scale, ui_color(236, 236, 236));
    }
}

static void ui_render(void) {
    int width;
    int height;
    int scale;
    int columns = 2;
    int card_h;
    int grid_y;
    int grid_h;
    int rows_per_page;
    int left_w;
    int top_bar_h;
    int filter_bar_h;
    int footer_h;
    int gap;
    int small_text_scale;
    int title_text_scale;
    int button_h;
    int button_y;
    int search_label_x;
    int search_box_x;
    int search_box_w;
    SDL_Rect top_bar;
    SDL_Rect filter_bar;
    SDL_Rect list_pane;
    SDL_Rect detail_pane;
    SDL_Rect search_box;
    UIButton buttons[4];
    int button_count = 0;
    int i;
    int start_index;
    int end_index;

    SDL_GetRendererOutputSize(g_ui.renderer, &width, &height);
    scale = ui_scale_unit();
    gap = ui_px(12, scale);
    top_bar_h = ui_px(44, scale);
    filter_bar_h = ui_px(44, scale);
    grid_y = ui_px(92, scale);
    footer_h = ui_px(52, scale);
    card_h = ui_px(180, scale);
    button_h = ui_px(26, scale);
    button_y = ui_px(52, scale);
    small_text_scale = scale;
    title_text_scale = scale * 2;
    left_w = width * 58 / 100;
    grid_h = height - grid_y - ui_px(64, scale);
    rows_per_page = grid_h / (card_h + gap);
    if (rows_per_page < 1) {
        rows_per_page = 1;
    }
    ui_ensure_selection_visible(columns, rows_per_page);

    SDL_SetRenderDrawColor(g_ui.renderer, 16, 19, 24, 255);
    SDL_RenderClear(g_ui.renderer);

    top_bar = ui_rect(0, 0, width, top_bar_h);
    filter_bar = ui_rect(0, top_bar_h, width, filter_bar_h);
    list_pane = ui_rect(gap, grid_y, left_w - ui_px(18, scale), height - grid_y - footer_h);
    detail_pane = ui_rect(left_w + ui_px(6, scale), grid_y, width - left_w - ui_px(18, scale), height - grid_y - footer_h);
    search_label_x = ui_px(408, scale);
    search_box_x = ui_px(468, scale);
    search_box_w = width - ui_px(600, scale);
    if (search_box_w < ui_px(160, scale)) {
        search_box_w = ui_px(160, scale);
    }
    search_box = ui_rect(search_box_x, button_y, search_box_w, button_h);

    ui_fill_rect(g_ui.renderer, &top_bar, ui_color(56, 39, 22));
    ui_fill_rect(g_ui.renderer, &filter_bar, ui_color(78, 60, 33));
    ui_draw_text(g_ui.renderer, ui_px(16, scale), ui_px(12, scale), "MOD BROWSER", title_text_scale, ui_color(247, 227, 180));
    ui_draw_text_clipped(g_ui.renderer, width - ui_px(340, scale), ui_px(14, scale), ui_px(324, scale), g_ui.status,
                         small_text_scale, ui_color(220, 220, 220));

    buttons[button_count++] = (UIButton){"Refresh", ui_rect(ui_px(16, scale), button_y, ui_px(88, scale), button_h), 1};
    buttons[button_count++] = (UIButton){g_ui.downloaded_only ? "Local: ON" : "Local: OFF", ui_rect(ui_px(112, scale), button_y, ui_px(96, scale), button_h), 1};
    buttons[button_count++] = (UIButton){sort_label(g_ui.sort), ui_rect(ui_px(216, scale), button_y, ui_px(96, scale), button_h), 1};
    buttons[button_count++] = (UIButton){g_ui.mod_count > 0 && g_ui.mods[g_ui.selected].is_downloaded == 2 ? "Play" : "Download",
                                         ui_rect(width - ui_px(120, scale), button_y, ui_px(96, scale), button_h), g_ui.mod_count > 0};
    for (i = 0; i < button_count; ++i) {
        ui_render_button(&buttons[i], g_ui.hovered_button == i);
    }

    ui_draw_text(g_ui.renderer, search_label_x, ui_px(59, scale), "Search:", small_text_scale, ui_color(244, 232, 198));
    ui_draw_rect(g_ui.renderer, &search_box, ui_color(203, 177, 118));
    ui_draw_text_clipped(g_ui.renderer, search_box.x + ui_px(8, scale), search_box.y + ui_px(7, scale),
                         search_box.w - ui_px(16, scale),
                         g_ui.search[0] ? g_ui.search : g_ui.searching ? "Type a name, author or tag" : "F3: search     O: browser",
                         small_text_scale, g_ui.search[0] ? ui_color(250, 250, 250) : ui_color(170, 170, 170));

    ui_fill_rect(g_ui.renderer, &list_pane, ui_color(24, 27, 31));
    ui_draw_rect(g_ui.renderer, &list_pane, ui_color(109, 115, 122));

    start_index = g_ui.scroll_row * columns;
    end_index = start_index + rows_per_page * columns;
    if (end_index > g_ui.mod_count) {
        end_index = g_ui.mod_count;
    }

    for (i = start_index; i < end_index; ++i) {
        int visible_index = i - start_index;
        int col = visible_index % columns;
        int row = visible_index / columns;
        int card_w = (list_pane.w - gap * (columns + 1)) / columns;
        SDL_Rect card = ui_rect(list_pane.x + gap + col * (card_w + gap),
                                list_pane.y + gap + row * (card_h + gap),
                                card_w, card_h);
        ui_render_card(&g_ui.mods[i], &card, i == g_ui.selected);
    }

    if (g_ui.mod_count > 0) {
        ui_render_detail(&g_ui.mods[g_ui.selected], &detail_pane);
    } else {
        ui_fill_rect(g_ui.renderer, &detail_pane, ui_color(29, 31, 35));
        ui_draw_rect(g_ui.renderer, &detail_pane, ui_color(142, 120, 80));
        ui_draw_text(g_ui.renderer, detail_pane.x + ui_px(16, scale), detail_pane.y + ui_px(16, scale),
                     "NO MODS MATCH THE CURRENT FILTERS.", small_text_scale, ui_color(220, 220, 220));
    }

    SDL_RenderPresent(g_ui.renderer);
}

static int ui_handle_mouse_down(int x, int y) {
    int width;
    int scale;
    int grid_y;
    int left_w;
    int gap;
    int button_h;
    int button_y;
    UIButton buttons[4];

    SDL_GetRendererOutputSize(g_ui.renderer, &width, NULL);
    scale = ui_scale_unit();
    gap = ui_px(12, scale);
    grid_y = ui_px(92, scale);
    button_h = ui_px(26, scale);
    button_y = ui_px(52, scale);
    left_w = width * 58 / 100;
    buttons[0] = (UIButton){"Refresh", ui_rect(ui_px(16, scale), button_y, ui_px(88, scale), button_h), 1};
    buttons[1] = (UIButton){g_ui.downloaded_only ? "Local: ON" : "Local: OFF", ui_rect(ui_px(112, scale), button_y, ui_px(96, scale), button_h), 1};
    buttons[2] = (UIButton){sort_label(g_ui.sort), ui_rect(ui_px(216, scale), button_y, ui_px(96, scale), button_h), 1};
    buttons[3] = (UIButton){g_ui.mod_count > 0 && g_ui.mods[g_ui.selected].is_downloaded == 2 ? "Play" : "Download",
                            ui_rect(width - ui_px(120, scale), button_y, ui_px(96, scale), button_h), g_ui.mod_count > 0};

    for (int i = 0; i < 4; ++i) {
                if (buttons[i].enabled && point_in_rect(x, y, &buttons[i].rect)) {
            if (i == 0) {
                ui_refresh_catalog();
            } else if (i == 1) {
                g_ui.downloaded_only = !g_ui.downloaded_only;
                ui_reload_mods();
            } else if (i == 2) {
                ui_cycle_sort();
            } else if (i == 3) {
                if (g_ui.mod_count > 0 && g_ui.mods[g_ui.selected].is_downloaded == 2) {
                    g_ui.play_requested = 1;
                    g_ui.running = 0;
                } else {
                    ui_download_selected();
                }
            }
            return 1;
        }
    }

    if (y >= grid_y && x < left_w && g_ui.mod_count > 0) {
        int columns = 2;
        int card_h = ui_px(180, scale);
        int card_w = (left_w - ui_px(18, scale) - gap * (columns + 1)) / columns;
        int rel_x = x - gap;
        int rel_y = y - grid_y;
        int col = rel_x / (card_w + gap);
        int row = rel_y / (card_h + gap);
        if (col >= 0 && col < columns && row >= 0) {
            int idx = g_ui.scroll_row * columns + row * columns + col;
            if (idx < g_ui.mod_count) {
                g_ui.selected = idx;
                return 1;
            }
        }
    }
    return 0;
}

static void ui_handle_keydown(const SDL_KeyboardEvent *key) {
    int columns = 2;
    DbModBrowseEntry *entry = g_ui.mod_count ? &g_ui.mods[g_ui.selected] : NULL;
    if (entry && key->keysym.scancode == SDL_SCANCODE_F2) {
        select_preview(entry, g_ui.preview_index ? 0 : 1);
    } else if (g_ui.preview_index && entry && key->keysym.sym == SDLK_RIGHT) {
        if ((g_ui.preview_index < entry->n_screenshots || (entry->n_screenshots < 0 && g_ui.preview))) select_preview(entry, g_ui.preview_index + 1);
    } else if (g_ui.preview_index && entry && key->keysym.sym == SDLK_LEFT) {
        if (g_ui.preview_index > 1) select_preview(entry, g_ui.preview_index - 1);
    } else if (key->keysym.scancode == SDL_SCANCODE_F3) {
        g_ui.searching = !g_ui.searching;
        if (g_ui.searching) SDL_StartTextInput(); else SDL_StopTextInput();
    } else if (key->keysym.scancode == SDL_SCANCODE_O && !g_ui.searching) {
        open_selected_download();
    } else if (key->keysym.sym == SDLK_ESCAPE) {
        if (g_ui.preview_index && entry) select_preview(entry, 0);
        else if (g_ui.searching) { g_ui.searching = 0; SDL_StopTextInput(); }
        else g_ui.running = 0;
    } else if (key->keysym.sym == SDLK_F5) {
        ui_refresh_catalog();
    } else if (key->keysym.sym == SDLK_TAB) {
        g_ui.downloaded_only = !g_ui.downloaded_only;
        ui_reload_mods();
    } else if (key->keysym.sym == SDLK_BACKSPACE) {
        size_t len = strlen(g_ui.search);
        if (len > 0) {
            g_ui.search[len - 1] = '\0';
            ui_reload_mods();
        }
    } else if (key->keysym.sym == SDLK_RETURN || key->keysym.sym == SDLK_KP_ENTER) {
        if (g_ui.mod_count > 0) {
            if (g_ui.mods[g_ui.selected].is_downloaded == 2) {
                g_ui.play_requested = 1;
                g_ui.running = 0;
            } else {
                ui_download_selected();
            }
        }
    } else if (key->keysym.sym == SDLK_d && !g_ui.searching) {
        ui_download_selected();
    } else if (key->keysym.sym == SDLK_RIGHT) {
        ui_cycle_sort();
    } else if (key->keysym.sym == SDLK_LEFT) {
        ui_cycle_sort_prev();
    } else if (key->keysym.sym == SDLK_DOWN) {
        if (g_ui.selected + columns < g_ui.mod_count) {
            g_ui.selected += columns;
        }
    } else if (key->keysym.sym == SDLK_UP) {
        if (g_ui.selected - columns >= 0) {
            g_ui.selected -= columns;
        }
    }
}

int ui_init(SDL_Window *window, SDL_Renderer *renderer, const UICallbacks *callbacks) {
    memset(&g_ui, 0, sizeof(g_ui));
    g_ui.active = 1;
    g_ui.window = window;
    g_ui.renderer = renderer;
    g_ui.sort = DB_MOD_SORT_YEAR;
    g_ui.downloaded_only = 0;
    if (callbacks) {
        g_ui.callbacks = *callbacks;
    }
    g_ui.download_mutex = SDL_CreateMutex();
    g_ui.download_cond = SDL_CreateCond();
    if (!g_ui.download_mutex || !g_ui.download_cond) {
        ui_shutdown();
        return -1;
    }
    g_ui.download_thread = SDL_CreateThread(ui_download_worker, "sdlpopmod-shot-dl", NULL);
    if (!g_ui.download_thread) {
        ui_shutdown();
        return -1;
    }
    SDL_StopTextInput();
    if (ui_reload_mods() != 0) {
        ui_shutdown();
        return -1;
    }
    ui_persist_selected_mod_id();
    if (SDL_NumJoysticks() > 0 && SDL_IsGameController(0)) {
        g_ui.controller = SDL_GameControllerOpen(0);
    }
    return 0;
}

const char *ui_run_browser(SDL_Window *window, SDL_Renderer *renderer) {
    SDL_Event event;
    char *selected_mod = NULL;
    (void)window;
    (void)renderer;

    g_ui.running = 1;
    g_ui.play_requested = 0;
    while (g_ui.running) {
        if (g_ui.download_mutex) {
            int refresh = poll_auto_download(NULL, 0);
            int result_set = 0;
            int result = 0;
            SDL_LockMutex(g_ui.download_mutex);
            if (g_ui.download_refresh_needed) {
                g_ui.download_refresh_needed = 0;
                result_set = g_ui.download_result_set;
                result = g_ui.download_result;
                g_ui.download_result_set = 0;
                refresh = 1;
            }
            SDL_UnlockMutex(g_ui.download_mutex);
            if (refresh) {
                ui_reload_mods();
                if (result_set) ui_show_download_result(result);
            }
        }
        while (SDL_PollEvent(&event)) {
            switch (event.type) {
                case SDL_QUIT:
                    g_ui.running = 0;
                    break;
                case SDL_MOUSEMOTION:
                    {
                    int scale = ui_scale_unit();
                    g_ui.hovered_button = -1;
                    for (int i = 0; i < 4; ++i) {
                        UIButton buttons[4] = {
                            {"Refresh", ui_rect(ui_px(16, scale), ui_px(52, scale), ui_px(88, scale), ui_px(26, scale)), 1},
                            {g_ui.downloaded_only ? "Local: ON" : "Local: OFF", ui_rect(ui_px(112, scale), ui_px(52, scale), ui_px(96, scale), ui_px(26, scale)), 1},
                            {sort_label(g_ui.sort), ui_rect(ui_px(216, scale), ui_px(52, scale), ui_px(96, scale), ui_px(26, scale)), 1},
                            {g_ui.mod_count > 0 && g_ui.mods[g_ui.selected].is_downloaded == 2 ? "Play" : "Download",
                             ui_rect(0, 0, 0, 0), g_ui.mod_count > 0}
                        };
                        int width;
                        SDL_GetRendererOutputSize(g_ui.renderer, &width, NULL);
                        buttons[3].rect = ui_rect(width - ui_px(120, scale), ui_px(52, scale), ui_px(96, scale), ui_px(26, scale));
                        if (point_in_rect(event.motion.x, event.motion.y, &buttons[i].rect)) {
                            g_ui.hovered_button = i;
                            break;
                        }
                    }
                    }
                    break;
                case SDL_MOUSEBUTTONDOWN:
                    ui_handle_mouse_down(event.button.x, event.button.y);
                    break;
                case SDL_MOUSEWHEEL:
                    if (event.wheel.y > 0 && g_ui.selected - 2 >= 0) {
                        g_ui.selected -= 2;
                    } else if (event.wheel.y < 0 && g_ui.selected + 2 < g_ui.mod_count) {
                        g_ui.selected += 2;
                    }
                    break;
                case SDL_TEXTINPUT:
                    if (g_ui.searching && strlen(g_ui.search) + strlen(event.text.text) < sizeof(g_ui.search)) {
                        strcat(g_ui.search, event.text.text);
                        ui_reload_mods();
                    }
                    break;
                case SDL_KEYDOWN:
                    ui_handle_keydown(&event.key);
                    break;
                case SDL_CONTROLLERDEVICEADDED:
                    if (!g_ui.controller && SDL_IsGameController(event.cdevice.which)) {
                        g_ui.controller = SDL_GameControllerOpen(event.cdevice.which);
                    }
                    break;
                case SDL_CONTROLLERBUTTONDOWN:
                    if (event.cbutton.button == SDL_CONTROLLER_BUTTON_DPAD_RIGHT) {
                        SDL_KeyboardEvent key;
                        memset(&key, 0, sizeof(key));
                        key.keysym.sym = SDLK_RIGHT;
                        ui_handle_keydown(&key);
                    } else if (event.cbutton.button == SDL_CONTROLLER_BUTTON_DPAD_LEFT) {
                        SDL_KeyboardEvent key;
                        memset(&key, 0, sizeof(key));
                        key.keysym.sym = SDLK_LEFT;
                        ui_handle_keydown(&key);
                    } else if (event.cbutton.button == SDL_CONTROLLER_BUTTON_DPAD_DOWN) {
                        SDL_KeyboardEvent key;
                        memset(&key, 0, sizeof(key));
                        key.keysym.sym = SDLK_DOWN;
                        ui_handle_keydown(&key);
                    } else if (event.cbutton.button == SDL_CONTROLLER_BUTTON_DPAD_UP) {
                        SDL_KeyboardEvent key;
                        memset(&key, 0, sizeof(key));
                        key.keysym.sym = SDLK_UP;
                        ui_handle_keydown(&key);
                    } else if (event.cbutton.button == SDL_CONTROLLER_BUTTON_A) {
                        SDL_KeyboardEvent key;
                        memset(&key, 0, sizeof(key));
                        key.keysym.sym = SDLK_RETURN;
                        ui_handle_keydown(&key);
                    } else if (event.cbutton.button == SDL_CONTROLLER_BUTTON_X) {
                        ui_download_selected();
                    } else if (event.cbutton.button == SDL_CONTROLLER_BUTTON_Y) {
                        ui_refresh_catalog();
                    } else if (event.cbutton.button == SDL_CONTROLLER_BUTTON_RIGHTSHOULDER) {
                        ui_cycle_sort();
                    } else if (event.cbutton.button == SDL_CONTROLLER_BUTTON_LEFTSHOULDER) {
                        ui_cycle_sort_prev();
                    } else if (event.cbutton.button == SDL_CONTROLLER_BUTTON_B) {
                        g_ui.running = 0;
                    }
                    break;
                default:
                    break;
            }
        }

        ui_render();
        SDL_Delay(16);
    }

    if (g_ui.play_requested &&
        g_ui.mod_count > 0 && g_ui.selected >= 0 && g_ui.selected < g_ui.mod_count &&
        g_ui.mods[g_ui.selected].is_downloaded == 2) {
        selected_mod = util_strdup(g_ui.mods[g_ui.selected].id);
    }
    return selected_mod;
}

#if defined(SDLPOPMOD_ENABLED) && !defined(SDLPOPMOD_HOOK_PREVIEW)
extern int menu_control_x;
extern int menu_control_y;
extern int menu_control_back;
void process_additional_menu_input(void);
void play_menu_sound(int sound_id);

enum native_page { SETS_HOME, SETS_CATALOG, SET_DETAILS };
enum home_action { ORIGINAL, CATALOG, LAST_LEVEL, LAST_CAMPAIGN, DIFFICULTY, NEW_LEVEL, NEW_CAMPAIGN };
static const char *const difficulties[] = {"easy", "normal", "hard", "expert"};

typedef struct {
    enum native_page page;
    enum home_action actions[7];
    int count, row, difficulty, detail_scroll, detail_limit;
    char error[128];
} SetMenu;

static void home_rows(SetMenu *menu) {
    menu->actions[menu->count++] = ORIGINAL;
    menu->actions[menu->count++] = CATALOG;
    if (generated_set_exists(g_ui.callbacks.data_dir, GENERATED_LEVEL)) menu->actions[menu->count++] = LAST_LEVEL;
    if (generated_set_exists(g_ui.callbacks.data_dir, GENERATED_CAMPAIGN)) menu->actions[menu->count++] = LAST_CAMPAIGN;
    menu->actions[menu->count++] = DIFFICULTY;
    menu->actions[menu->count++] = NEW_LEVEL;
    menu->actions[menu->count++] = NEW_CAMPAIGN;
    char *value = db_get_setting("generate.difficulty");
    menu->difficulty = 1;
    for (int i = 0; value && i < 4; ++i)
        if (!strcmp(value, difficulties[i])) menu->difficulty = i;
    free(value);
}

static const char *home_input(SetMenu *menu, SDL_Scancode key, int *regenerated) {
    enum home_action action = menu->actions[menu->row];
    if (key == SDL_SCANCODE_ESCAPE) g_ui.running = 0;
    else if (key == SDL_SCANCODE_UP && menu->row > 0) --menu->row;
    else if (key == SDL_SCANCODE_DOWN && menu->row + 1 < menu->count) ++menu->row;
    else if (action == DIFFICULTY && (key == SDL_SCANCODE_LEFT || key == SDL_SCANCODE_RIGHT || key == SDL_SCANCODE_RETURN)) {
        menu->difficulty = (menu->difficulty + (key == SDL_SCANCODE_LEFT ? 3 : 1)) % 4;
        db_set_setting("generate.difficulty", difficulties[menu->difficulty]);
    } else if (key == SDL_SCANCODE_RETURN) {
        if (action == CATALOG) menu->page = SETS_CATALOG;
        else if (action == ORIGINAL) return SDLPOPMOD_ORIGINAL_ID;
        else {
            const char *id = action == LAST_LEVEL || action == NEW_LEVEL ? GENERATED_LEVEL : GENERATED_CAMPAIGN;
            if (action == NEW_LEVEL || action == NEW_CAMPAIGN) {
                if (!generate_set(g_ui.callbacks.data_dir, id, difficulties[menu->difficulty], menu->error, sizeof menu->error))
                    return NULL;
                *regenerated = 1;
            }
            return id;
        }
    }
    return NULL;
}

static void menu_line(int y, const char *label, int color) {
    rect_type r = {y, 14, y + 9, 306};
    show_text_with_color(&r, halign_left, valign_top, label, color);
}

static void draw_home(const SetMenu *menu) {
    static const char *const names[] = {"Original game", "Browse catalog", "Play last generated level",
        "Play last generated campaign", "Difficulty", "Generate a level", "Generate a campaign"};
    menu_line(10, "CUSTOM LEVELS", color_15_brightwhite);
    const char *active = "Original game";
    if (!strcmp(g_ui.active_mod_id, GENERATED_LEVEL)) active = "Generated level";
    else if (!strcmp(g_ui.active_mod_id, GENERATED_CAMPAIGN)) active = "Generated campaign";
    else if (g_ui.active_mod_id[0]) {
        int i = ui_find_mod_index_by_id(g_ui.active_mod_id);
        active = i >= 0 ? g_ui.mods[i].name : g_ui.active_mod_id;
    }
    char line[160];
    snprintf(line, sizeof line, "Playing: %.50s", active);
    menu_line(24, line, color_7_lightgray);
    for (int i = 0; i < menu->count; ++i) {
        enum home_action a = menu->actions[i];
        snprintf(line, sizeof line, "%s %s%s%s", i == menu->row ? ">" : " ", names[a],
                 a == DIFFICULTY ? ": " : "", a == DIFFICULTY ? difficulties[menu->difficulty] : "");
        menu_line(43 + 15*i, line, i == menu->row ? color_14_brightyellow : color_7_lightgray);
    }
    menu_line(155, menu->error, color_14_brightyellow);
    menu_line(180, "Enter: select    Arrows: change    Esc: back", color_7_lightgray);
}

/* Draw complete metadata in scrollable lines on the game's 320-pixel screen. */
static void detail_text(SetMenu *menu, int *row, const char *text) {
    while (text && *text) {
        while (*text && isspace((unsigned char)*text)) ++text;
        if (!*text) break;
        size_t len = strcspn(text, "\r\n");
        if (len > 44) {
            len = 44;
            while (len && !isspace((unsigned char)text[len])) --len;
            if (!len) len = 44;
        }
        char line[45];
        memcpy(line, text, len);
        line[len] = 0;
        int visible = (*row)++ - menu->detail_scroll;
        if (visible >= 0 && visible < 12) menu_line(24 + visible * 11, line, color_7_lightgray);
        text += len;
    }
}

static void draw_details(SetMenu *menu, const DbModBrowseEntry *entry) {
    int row = 0;
    char stats[100];
    menu_line(9, "LEVEL SET DETAILS", color_15_brightwhite);
    detail_text(menu, &row, entry->name);
    detail_text(menu, &row, entry->authors);
    detail_text(menu, &row, entry->tags);
    if (entry->creation_year) {
        snprintf(stats, sizeof stats, "Year: %d", entry->creation_year);
        detail_text(menu, &row, stats);
    }
    if (entry->enjoyment_score) {
        snprintf(stats, sizeof stats, "Rating: %.2f", entry->enjoyment_score);
        detail_text(menu, &row, stats);
    }
    if (entry->levels_changed) {
        snprintf(stats, sizeof stats, "Changed levels: %d", entry->levels_changed);
        detail_text(menu, &row, stats);
    }
    detail_text(menu, &row, entry->description);
    menu->detail_limit = row > 12 ? row - 12 : 0;
    menu_line(157, entry->is_downloaded == 2 ? "Installed" : g_ui.notice ? g_ui.status : "Available to download", color_15_brightwhite);
    menu_line(173, "Enter: play/get    F2: screenshot    O: browser", color_14_brightyellow);
    menu_line(184, "Up/Down: scroll    Esc: catalog", color_14_brightyellow);
}

static void ui_native_format_date(const char *iso8601, char out[16]) {
    if (!iso8601 || strlen(iso8601) < 10) {
        out[0] = '\0';
        return;
    }

    memcpy(out, iso8601, 10);
    out[10] = '\0';
}

static void ui_native_ensure_selection_visible(int rows_per_page) {
    if (g_ui.mod_count <= 0) {
        g_ui.scroll_row = 0;
        g_ui.selected = 0;
        return;
    }

    if (g_ui.selected < 0) {
        g_ui.selected = 0;
    }
    if (g_ui.selected >= g_ui.mod_count) {
        g_ui.selected = g_ui.mod_count - 1;
    }
    if (g_ui.selected < g_ui.scroll_row) {
        g_ui.scroll_row = g_ui.selected;
    }
    if (g_ui.selected >= g_ui.scroll_row + rows_per_page) {
        g_ui.scroll_row = g_ui.selected - rows_per_page + 1;
    }
    if (g_ui.scroll_row < 0) {
        g_ui.scroll_row = 0;
    }
}

static void ui_native_draw_entry(const DbModBrowseEntry *entry, int row_index, int selected, const rect_type *list_rect) {
    rect_type row_rect;
    rect_type cursor_rect;
    rect_type marker_rect;
    rect_type date_rect;
    rect_type title_rect;
    rect_type year_rect;
    rect_type highlight_rect;
    char date_text[16];
    char year_text[16];
    char title_text[160];
    int text_color = selected ? color_15_brightwhite : color_7_lightgray;
    int row_top = list_rect->top + row_index * 11;

    row_rect.top = row_top;
    row_rect.left = list_rect->left + 8;
    row_rect.bottom = row_top + 8;
    row_rect.right = list_rect->right - 8;

    highlight_rect = row_rect;
    highlight_rect.left -= 4;
    highlight_rect.right += 2;
    highlight_rect.top -= 2;
    highlight_rect.bottom += 2;
    if (selected) {
        draw_rect_contours(&highlight_rect, color_7_lightgray);
    }

    cursor_rect = row_rect;
    cursor_rect.right = cursor_rect.left + 10;
    show_text_with_color(&cursor_rect, halign_left, valign_top, selected ? ">" : " ", text_color);

    marker_rect = row_rect;
    marker_rect.left += 12;
    marker_rect.right = marker_rect.left + 10;
    {
        const char *marker = " ";
        int mc = color_8_darkgray;
        if (ui_is_active_entry(entry)) {
            marker = "*"; mc = color_14_brightyellow;
        } else if (ui_mod_download_is_pending(entry->id)) {
            marker = "v"; mc = color_14_brightyellow;
        } else if (!ui_is_original_entry(entry) && entry->is_downloaded != 2) {
            marker = "-"; mc = color_8_darkgray;
        }
        show_text_with_color(&marker_rect, halign_left, valign_top, marker, mc);
    }

    date_rect = row_rect;
    date_rect.left += 24;
    date_rect.right = date_rect.left + 58;
    ui_native_format_date(entry->last_played_at, date_text);
    show_text_with_color(&date_rect, halign_left, valign_top, date_text[0] ? date_text : "          ", text_color);

    year_rect = row_rect;
    year_rect.right -= 2;
    year_rect.left = year_rect.right - 22;
    if (!ui_is_original_entry(entry) && entry->creation_year > 0) {
        snprintf(year_text, sizeof(year_text), "%d", entry->creation_year);
    } else {
        year_text[0] = '\0';
    }
    show_text_with_color(&year_rect, halign_right, valign_top, year_text, text_color);

    title_rect = row_rect;
    title_rect.left = date_rect.right + 4;
    title_rect.right = year_rect.left - 4;
    show_text_with_color(&title_rect, halign_left, valign_top,
                         ui_display_text(entry->name, "(untitled)", title_text, sizeof(title_text)), text_color);
}

static void ui_native_draw_details(const DbModBrowseEntry *entry, const rect_type *detail_rect) {
    rect_type line_rect;
    char heading[160];
    char title_text[160];
    char wrapped[4][160];
    int wrap_count;
    int i;

    line_rect = *detail_rect;
    line_rect.bottom = line_rect.top + 8;

    if (ui_is_original_entry(entry)) {
        snprintf(heading, sizeof(heading), "Original Game");
    } else if (entry->creation_year > 0) {
        snprintf(heading, sizeof(heading), "%s (%d) by %s",
                 ui_display_text(entry->name, "(untitled)", title_text, sizeof(title_text)),
                 entry->creation_year,
                 ui_display_text(entry->authors, "Unknown", wrapped[0], sizeof(wrapped[0])));
    } else {
        snprintf(heading, sizeof(heading), "%s by %s",
                 ui_display_text(entry->name, "(untitled)", title_text, sizeof(title_text)),
                 ui_display_text(entry->authors, "Unknown", wrapped[0], sizeof(wrapped[0])));
    }
    show_text_with_color(&line_rect, halign_left, valign_top, heading, color_15_brightwhite);

    memset(wrapped, 0, sizeof(wrapped));
    wrap_count = ui_wrap_text(
        ui_is_original_entry(entry)
            ? "The original Prince of Persia levels, no modifications."
            : ui_display_text(entry->description, "No description available.", heading, sizeof(heading)),
        44,
        wrapped,
        4);

    for (i = 0; i < wrap_count; ++i) {
        line_rect.top = detail_rect->top + 9 + i * 9;
        line_rect.bottom = line_rect.top + 8;
        show_text_with_color(&line_rect, halign_left, valign_top, wrapped[i], color_7_lightgray);
    }
}

static void draw_preview(const DbModBrowseEntry *entry) {
    char label[100];
    rect_type heading = {16, 20, 24, 300};
    rect_type message = {90, 20, 99, 300};
    rect_type footer = {182, 20, 193, 300};
    if (strcmp(g_ui.preview_id, entry->id) != 0) select_preview(entry, 1);
    int result = update_preview(entry);
    snprintf(label, sizeof(label), "%s - screenshot %d", entry->name, g_ui.preview_index);
    show_text_with_color(&heading, halign_center, valign_top, label, color_15_brightwhite);
    if (g_ui.preview) {
        int w = g_ui.preview->w;
        int h = g_ui.preview->h;
        SDL_Rect dst = {0, 0, 270, 150};
        if (w * dst.h > h * dst.w) dst.h = h * dst.w / w;
        else dst.w = w * dst.h / h;
        dst.x = (320 - dst.w) / 2;
        dst.y = 27 + (150 - dst.h) / 2;
        SDL_BlitScaled(g_ui.preview, NULL, overlay_surface, &dst);
    } else {
        show_text_with_color(&message, halign_center, valign_top,
            result < 0 ? "Loading screenshot..." : "O: open PNG and save to Downloads", color_7_lightgray);
    }
    show_text_with_color(&footer, halign_center, valign_top, "Left/Right: screenshot    Esc: catalog", color_14_brightyellow);
}

static void ui_native_render(SetMenu *menu, const char *dl_status) {
    rect_type outer_rect    = {4,    5, 197, 315};
    rect_type title_rect    = {9,   12,  18, 308};
    rect_type status_rect   = {21,  12,  30, 308};
    rect_type list_rect     = {35,   9, 111, 311};
    rect_type detail_rect   = {115, 14, 162, 307};
    rect_type notice_rect   = {161, 12, 169, 308};
    rect_type controls_rect = {173, 10, 181, 310};
    rect_type more_rect     = {184, 10, 192, 310};
    font_type *saved_font = textstate.ptr_font;
    int rows_per_page = 7;
    int i;
    char status[160];

    textstate.ptr_font = &hc_small_font;
    draw_rect_with_alpha(&screen_rect, color_0_black, 120);
    draw_rect(&outer_rect, color_0_black);
    draw_rect_contours(&outer_rect, color_8_darkgray);
    if (menu->page == SETS_HOME) {
        draw_home(menu);
        textstate.ptr_font = saved_font;
        return;
    }
    if (g_ui.preview_index && g_ui.mod_count) {
        draw_preview(&g_ui.mods[g_ui.selected]);
        textstate.ptr_font = saved_font;
        return;
    }
    if (menu->page == SET_DETAILS && g_ui.mod_count) {
        draw_details(menu, &g_ui.mods[g_ui.selected]);
        textstate.ptr_font = saved_font;
        return;
    }
    show_text_with_color(&title_rect, halign_left, valign_top, "BROWSE CATALOG", color_15_brightwhite);
    show_text_with_color(&title_rect, halign_right, valign_top, sort_label(g_ui.sort), color_7_lightgray);
    snprintf(status, sizeof(status), "%d %s | Search: %s%s", g_ui.mod_count, g_ui.downloaded_only ? "installed" : "matching sets",
             g_ui.search, g_ui.searching ? "_" : "");
    show_text_with_color(&status_rect, halign_left, valign_top, status, color_7_lightgray);
    if (!g_ui.mod_count) show_text_with_color(&list_rect, halign_center, valign_top,
        db_get_mod_count() ? "No matching sets" : "Enter: get catalog in browser", color_7_lightgray);

    for (i = 0; i < rows_per_page; ++i) {
        int mod_index = g_ui.scroll_row + i;
        if (mod_index >= g_ui.mod_count) {
            break;
        }
        ui_native_draw_entry(&g_ui.mods[mod_index], i, mod_index == g_ui.selected, &list_rect);
    }

    if (g_ui.mod_count > 0 && g_ui.selected >= 0 && g_ui.selected < g_ui.mod_count) {
        ui_native_draw_details(&g_ui.mods[g_ui.selected], &detail_rect);
    }

    if (dl_status && *dl_status) snprintf(status, sizeof(status), "Downloading %s", dl_status);
    else if (g_ui.notice) snprintf(status, sizeof(status), "%s", g_ui.status);
    else if (sdlpopmod_download_paused()) snprintf(status, sizeof(status), "Downloads open in the browser.");
    else snprintf(status, sizeof(status), "%s", g_ui.status);
    show_text_with_color(&notice_rect, halign_left, valign_top, status, color_7_lightgray);
    show_text_with_color(&controls_rect, halign_left, valign_top,
                         "Enter: details   Left/Right: sort   Tab: filter", color_14_brightyellow);
    show_text_with_color(&more_rect, halign_left, valign_top,
                         "F3: search   F2: screenshot   O: browser   Esc: back", color_14_brightyellow);
    textstate.ptr_font = saved_font;
}

const char *ui_run_native_menu(int *regenerated) {
    char *selected_mod = NULL;
    surface_type *saved_target_surface = current_target_surface;
    int saved_paused = is_paused;
    int saved_menu = is_menu_shown;
    const int rows_per_page = 7;
    char dl_status[64];
    SetMenu menu = {0};
    home_rows(&menu);

    dl_status[0] = '\0';
    current_target_surface = overlay_surface;
    g_ui.running = 1;
    g_ui.play_requested = 0;

    is_paused = is_menu_shown = 1;
    int quit_requested = 0;
    int stick[2] = {0, 0};
    while (g_ui.running) {
        int previous_selection = g_ui.selected;

        /* Poll background download completion and capture current status. */
        if (g_ui.download_mutex) {
            int result_set = 0, result = 0;
            int refresh = poll_auto_download(dl_status, sizeof(dl_status));
            SDL_LockMutex(g_ui.download_mutex);
            if (g_ui.download_refresh_needed) {
                g_ui.download_refresh_needed = 0;
                result_set = g_ui.download_result_set;
                result = g_ui.download_result;
                g_ui.download_result_set = 0;
                refresh = 1;
            }
            /* Capture the current downloading mod id (background or UI worker). */
            if (!dl_status[0])
                snprintf(dl_status, sizeof(dl_status), "%s", g_ui.active_download_mod_id);
            SDL_UnlockMutex(g_ui.download_mutex);
            if (refresh) {
                ui_reload_mods();
                if (result_set) ui_show_download_result(result);
            }
        }

        SDL_Event event;
        while (g_ui.running && SDL_PollEvent(&event)) {
            SDL_Scancode key = SDL_SCANCODE_UNKNOWN;
            if (event.type == SDL_QUIT || (event.type == SDL_WINDOWEVENT && event.window.event == SDL_WINDOWEVENT_CLOSE)) {
                quit_requested = 1;
                g_ui.running = 0;
                break;
            }
            if (event.type == SDL_TEXTINPUT && g_ui.searching) {
                size_t n = strlen(g_ui.search);
                if (n + strlen(event.text.text) < sizeof(g_ui.search)) {
                    strcpy(g_ui.search + n, event.text.text);
                    g_ui.selected = g_ui.scroll_row = 0;
                    ui_reload_mods_ex(0);
                }
                continue;
            }
            if (event.type == SDL_KEYDOWN) key = event.key.keysym.scancode;
            if (event.type == SDL_CONTROLLERAXISMOTION && event.caxis.axis <= SDL_CONTROLLER_AXIS_LEFTY) {
                int axis = event.caxis.axis;
                int direction = event.caxis.value < -16000 ? -1 : event.caxis.value > 16000 ? 1 : 0;
                if (direction && direction != stick[axis]) {
                    if (axis == SDL_CONTROLLER_AXIS_LEFTX) key = direction < 0 ? SDL_SCANCODE_LEFT : SDL_SCANCODE_RIGHT;
                    else key = direction < 0 ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN;
                }
                stick[axis] = direction;
            }
            if (event.type == SDL_CONTROLLERBUTTONDOWN) {
                switch (event.cbutton.button) {
                    case SDL_CONTROLLER_BUTTON_A: key = SDL_SCANCODE_RETURN; break;
                    case SDL_CONTROLLER_BUTTON_B: key = SDL_SCANCODE_ESCAPE; break;
                    case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: key = SDL_SCANCODE_F3; break;
                    case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: key = SDL_SCANCODE_O; break;
                    case SDL_CONTROLLER_BUTTON_X: key = SDL_SCANCODE_F2; break;
                    case SDL_CONTROLLER_BUTTON_Y: key = SDL_SCANCODE_TAB; break;
                    case SDL_CONTROLLER_BUTTON_DPAD_UP: key = SDL_SCANCODE_UP; break;
                    case SDL_CONTROLLER_BUTTON_DPAD_DOWN: key = SDL_SCANCODE_DOWN; break;
                    case SDL_CONTROLLER_BUTTON_DPAD_LEFT: key = SDL_SCANCODE_LEFT; break;
                    case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: key = SDL_SCANCODE_RIGHT; break;
                }
            }
            DbModBrowseEntry *entry = g_ui.mod_count ? &g_ui.mods[g_ui.selected] : NULL;
            if (menu.page == SETS_HOME) {
                const char *id = home_input(&menu, key, regenerated);
                if (id) { selected_mod = util_strdup(id); g_ui.running = 0; }
                continue;
            }
            if (g_ui.preview_index && entry) {
                int index = g_ui.preview_index;
                if (key == SDL_SCANCODE_O) open_selected_download();
                if (key == SDL_SCANCODE_F2 || key == SDL_SCANCODE_ESCAPE || key == SDL_SCANCODE_RETURN) index = 0;
                if (key == SDL_SCANCODE_LEFT && index > 1) --index;
                if (key == SDL_SCANCODE_RIGHT && (index < entry->n_screenshots || (entry->n_screenshots < 0 && g_ui.preview))) ++index;
                if (index != g_ui.preview_index) select_preview(entry, index);
            } else if (menu.page == SET_DETAILS && entry) {
                if (key == SDL_SCANCODE_ESCAPE) menu.page = SETS_CATALOG;
                else if (key == SDL_SCANCODE_UP && menu.detail_scroll) --menu.detail_scroll;
                else if (key == SDL_SCANCODE_DOWN && menu.detail_scroll < menu.detail_limit) ++menu.detail_scroll;
                else if (key == SDL_SCANCODE_F2 && entry->n_screenshots) select_preview(entry, 1);
                else if (key == SDL_SCANCODE_O) open_selected_download();
                else if (key == SDL_SCANCODE_RETURN) {
                    if (entry->is_downloaded == 2) {
                        g_ui.play_requested = 1;
                        g_ui.running = 0;
                    } else ui_download_selected();
                }
            } else if (key == SDL_SCANCODE_F3 || (g_ui.searching && (key == SDL_SCANCODE_ESCAPE || key == SDL_SCANCODE_RETURN))) {
                g_ui.searching = !g_ui.searching;
                if (g_ui.searching) SDL_StartTextInput(); else SDL_StopTextInput();
            } else if (key == SDL_SCANCODE_BACKSPACE && g_ui.searching && g_ui.search[0]) {
                size_t n = strlen(g_ui.search) - 1;
                while (n && ((unsigned char)g_ui.search[n] & 0xc0) == 0x80) --n;
                g_ui.search[n] = 0;
                ui_reload_mods();
            } else if (key == SDL_SCANCODE_ESCAPE) menu.page = SETS_HOME;
            else if (key == SDL_SCANCODE_TAB) {
                g_ui.downloaded_only = !g_ui.downloaded_only;
                ui_reload_mods();
            } else if (key == SDL_SCANCODE_LEFT) ui_cycle_sort_prev();
            else if (key == SDL_SCANCODE_RIGHT) ui_cycle_sort();
            else if (key == SDL_SCANCODE_UP || key == SDL_SCANCODE_DOWN ||
                     key == SDL_SCANCODE_PAGEUP || key == SDL_SCANCODE_PAGEDOWN) {
                g_ui.selected += key == SDL_SCANCODE_UP ? -1 : key == SDL_SCANCODE_DOWN ? 1 :
                                 key == SDL_SCANCODE_PAGEUP ? -rows_per_page : rows_per_page;
                ui_native_ensure_selection_visible(rows_per_page);
            } else if (entry && key == SDL_SCANCODE_F2) select_preview(entry, 1);
            else if (key == SDL_SCANCODE_O && !g_ui.searching) {
                open_selected_download();
            } else if (!entry && key == SDL_SCANCODE_RETURN && !db_get_mod_count()) {
                open_selected_download();
            } else if (entry && key == SDL_SCANCODE_RETURN) {
                menu.page = SET_DETAILS;
                menu.detail_scroll = 0;
            }
        }
        ui_native_ensure_selection_visible(rows_per_page);
        if (g_ui.selected != previous_selection) ui_persist_selected_mod_id();
        ui_native_render(&menu, dl_status);
        update_screen();
        SDL_Delay(16);
    }

    current_target_surface = saved_target_surface;
    is_paused = saved_paused;
    is_menu_shown = saved_menu;
    /* Releases consumed in the browser must not leave pre-menu game inputs held. */
    memset(key_states, 0, sizeof(key_states));
    memset(joy_button_states, 0, sizeof(joy_button_states));
    if (quit_requested) { SDL_Event quit_event = {0}; quit_event.type = SDL_QUIT; SDL_PushEvent(&quit_event); }
    if (g_ui.play_requested &&
        g_ui.mod_count > 0 && g_ui.selected >= 0 && g_ui.selected < g_ui.mod_count) {
        selected_mod = util_strdup(g_ui.mods[g_ui.selected].id);
    }
    return selected_mod;
}
#else
const char *ui_run_native_menu(int *regenerated) {
    return ui_run_browser(g_ui.window, g_ui.renderer);
}
#endif

void ui_close_catalog(void) { g_ui.running = 0; }

size_t ui_catalog_text(char *out, size_t capacity) {
    if (!g_ui.active) return 0;
    if (!out || !capacity) return 1;
    DbModBrowseEntry *entry = g_ui.mod_count ? &g_ui.mods[g_ui.selected] : NULL;
    int n = snprintf(out, capacity, "SDLPOP catalog %s %s search=%s count=%d selected=%s %s screenshot=%d%s\n",
        g_ui.downloaded_only ? "installed" : "all", sort_label(g_ui.sort), g_ui.search, g_ui.mod_count,
        entry ? entry->id : "", entry ? entry->name : "", g_ui.preview_index, g_ui.preview ? " visible" : "");
    return n > 0 && (size_t)n < capacity ? (size_t)n : capacity - 1;
}

void ui_shutdown(void) {
    SDL_DestroyTexture(g_ui.preview_texture);
    g_ui.preview_texture = NULL;
    SDL_FreeSurface(g_ui.preview);
    g_ui.preview = NULL;
    if (g_ui.download_mutex && g_ui.download_cond) {
        SDL_LockMutex(g_ui.download_mutex);
        g_ui.download_stop = 1;
        SDL_CondSignal(g_ui.download_cond);
        SDL_UnlockMutex(g_ui.download_mutex);
    }
    if (g_ui.download_thread) {
        SDL_WaitThread(g_ui.download_thread, NULL);
        g_ui.download_thread = NULL;
    }
    if (g_ui.download_cond) {
        SDL_DestroyCond(g_ui.download_cond);
        g_ui.download_cond = NULL;
    }
    if (g_ui.download_mutex) {
        SDL_DestroyMutex(g_ui.download_mutex);
        g_ui.download_mutex = NULL;
    }
    db_free_browse_entries(g_ui.mods, g_ui.mod_count);
    g_ui.mods = NULL;
    g_ui.mod_count = 0;
    if (g_ui.controller) {
        SDL_GameControllerClose(g_ui.controller);
        g_ui.controller = NULL;
    }
    g_ui.active = 0;
    SDL_StopTextInput();
}

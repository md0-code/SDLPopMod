#include "ui.h"

#include "database.h"
#include "scraper.h"
#include "sdlpopmod_hook.h"
#include "util.h"

#include <SDL.h>

#if defined(SDLPOPMOD_ENABLED) && !defined(SDLPOPMOD_HOOK_PREVIEW)
#include "common.h"
#endif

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
    int download_failed;      /* set under download_mutex; 1 if last MOD task returned error */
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
}

/*
 * Called from any thread (including background auto-download threads).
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
    if (ui_prepend_original_entry(&mods, &count) != 0) {
        db_free_browse_entries(mods, count);
        ui_set_status("Failed to build the menu list.");
        return -1;
    }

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
    snprintf(g_ui.status, sizeof(g_ui.status), "%d local entries ready. Enter to play, D to download, F5 to refresh.", g_ui.mod_count > 0 ? g_ui.mod_count - 1 : 0);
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
    return ui_queue_contains(mod_id);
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

static int ui_download_worker(void *userdata) {
    (void)userdata;
    for (;;) {
        UIDownloadTask task;
        int cb_result = 0;

        memset(&task, 0, sizeof(task));

        SDL_LockMutex(g_ui.download_mutex);
        while (!g_ui.download_stop && g_ui.queued_task_count == 0) {
            SDL_CondWait(g_ui.download_cond, g_ui.download_mutex);
        }
        if (g_ui.download_stop) {
            SDL_UnlockMutex(g_ui.download_mutex);
            break;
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
        g_ui.download_failed = (cb_result != 0);
        g_ui.download_refresh_needed = 1;
        SDL_UnlockMutex(g_ui.download_mutex);
    }

    return 0;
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
        availability = strcmp(g_ui.active_download_mod_id, entry->id) == 0
                       ? "DOWNLOADING"
                       : "QUEUED";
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
    ui_draw_text(g_ui.renderer, hero.x + ui_px(16, scale), hero.y + ui_px(16, scale), "SCREENSHOT PENDING",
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
                         g_ui.search[0] ? g_ui.search : "type to filter by name, author, tags",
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
    if (key->keysym.sym == SDLK_ESCAPE) {
        g_ui.running = 0;
    } else if (key->keysym.sym == SDLK_F5) {
        ui_refresh_catalog();
    } else if (key->keysym.sym == SDLK_TAB) {
        g_ui.downloaded_only = !g_ui.downloaded_only;
        ui_reload_mods();
    } else if (key->keysym.sym == SDLK_s || key->keysym.sym == SDLK_r) {
        ui_cycle_sort();
    } else if (key->keysym.sym == SDLK_l) {
        ui_cycle_sort_prev();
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
    } else if (key->keysym.sym == SDLK_d) {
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
    g_ui.window = window;
    g_ui.renderer = renderer;
    g_ui.sort = DB_MOD_SORT_YEAR;
    g_ui.downloaded_only = 1;
    if (callbacks) {
        g_ui.callbacks = *callbacks;
    }
    g_ui.download_mutex = SDL_CreateMutex();
    g_ui.download_cond = SDL_CreateCond();
    if (!g_ui.download_mutex || !g_ui.download_cond) {
        return -1;
    }
    g_ui.download_thread = SDL_CreateThread(ui_download_worker, "sdlpopmod-shot-dl", NULL);
    if (!g_ui.download_thread) {
        return -1;
    }
    SDL_StartTextInput();
    if (ui_reload_mods() != 0) {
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
            int last_failed = 0;
            SDL_LockMutex(g_ui.download_mutex);
            if (g_ui.download_refresh_needed) {
                g_ui.download_refresh_needed = 0;
                result_set = g_ui.download_result_set;
                last_failed = g_ui.download_failed;
                g_ui.download_result_set = 0;
                refresh = 1;
            }
            SDL_UnlockMutex(g_ui.download_mutex);
            if (refresh) {
                ui_reload_mods();
                if (result_set) {
                    if (last_failed) {
                        ui_set_status("Download failed. Check your connection or try again.");
                    } else {
                        ui_set_status("Download complete.");
                    }
                }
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
                    /* l/r are reserved for sort cycling; don't append to search */
                    if (event.text.text[0] != 'l' && event.text.text[0] != 'r' &&
                        strlen(g_ui.search) + strlen(event.text.text) < sizeof(g_ui.search) - 1) {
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

static void ui_native_render(const char *dl_status) {
    rect_type outer_rect    = {8,   10, 196, 310};
    rect_type title_rect    = {16,  26,  24, 294};
    rect_type status_rect   = {27,  20,  35, 300};
    rect_type list_rect     = {38,  20, 125, 300};
    rect_type detail_rect   = {129, 20, 182, 300};
    rect_type controls_rect = {185, 20, 193, 300};
    font_type *saved_font = textstate.ptr_font;
    int rows_per_page = 8;
    int i;

    textstate.ptr_font = &hc_small_font;
    draw_rect_with_alpha(&screen_rect, color_0_black, 120);
    draw_rect(&outer_rect, color_0_black);
    draw_rect_contours(&outer_rect, color_8_darkgray);
    show_text_with_color(&title_rect, halign_center, valign_top, "CUSTOM LEVELS", color_15_brightwhite);

    /* Download status line */
    {
        char status_text[80];
        if (dl_status && dl_status[0]) {
            snprintf(status_text, sizeof(status_text), "DOWNLOADING: %s", dl_status);
            show_text_with_color(&status_rect, halign_left, valign_top, status_text, color_14_brightyellow);
        } else {
            const char *status = sdlpopmod_download_paused() ? "downloads paused" : "nothing to download";
            show_text_with_color(&status_rect, halign_left, valign_top, status, color_8_darkgray);
            show_text_with_color(&status_rect, halign_right, valign_top, sort_label(g_ui.sort),   color_8_darkgray);
        }
    }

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

    show_text_with_color(&controls_rect, halign_left, valign_top,
                         "[ENTER] PLAY      [L/R] SORT      [ESC] BACK", color_14_brightyellow);
    textstate.ptr_font = saved_font;
}

const char *ui_run_native_menu(void) {
    char *selected_mod = NULL;
    surface_type *saved_target_surface = current_target_surface;
    int running = 1;
    int play_requested = 0;
    const int rows_per_page = 8;
    char dl_status[64];

    dl_status[0] = '\0';
    current_target_surface = overlay_surface;
    g_ui.running = 1;
    g_ui.play_requested = 0;

    while (running) {
        int previous_selection = g_ui.selected;

        /* Poll background download completion and capture current status. */
        if (g_ui.download_mutex) {
            int refresh = poll_auto_download(dl_status, sizeof(dl_status));
            SDL_LockMutex(g_ui.download_mutex);
            if (g_ui.download_refresh_needed) {
                g_ui.download_refresh_needed = 0;
                g_ui.download_result_set = 0;
                refresh = 1;
            }
            /* Capture the current downloading mod id (background or UI worker). */
            if (!dl_status[0])
                snprintf(dl_status, sizeof(dl_status), "%s", g_ui.active_download_mod_id);
            SDL_UnlockMutex(g_ui.download_mutex);
            if (refresh) {
                ui_reload_mods();
            }
        }

        clear_menu_controls();
        process_events();
        if (process_key() != 0) {
            break;
        }
        process_additional_menu_input();

        if (menu_control_back == 1) {
            play_menu_sound(sound_22_loose_shake_3);
            running = 0;
        }

        /* Left/right cycles sort order. */
        if (menu_control_x > 0) {
            ui_cycle_sort();
        } else if (menu_control_x < 0) {
            ui_cycle_sort_prev();
        }

        if (menu_control_y != 0) {
            if (menu_control_y > 0) {
                g_ui.selected += menu_control_y;
            } else {
                g_ui.selected += menu_control_y;
            }
        }

        if (g_ui.selected != previous_selection) {
            play_menu_sound(sound_21_loose_shake_2);
            ui_persist_selected_mod_id();
        }

        if (pressed_enter && g_ui.mod_count > 0) {
            DbModBrowseEntry *entry = &g_ui.mods[g_ui.selected];
            if (entry->is_downloaded == 2 || ui_is_original_entry(entry)) {
                play_menu_sound(sound_10_sword_vs_sword);
                play_requested = 1;
                running = 0;
            } else if (!ui_is_original_entry(entry)) {
                /* Queue a background download for the selected remote mod. */
                ui_download_selected();
                play_menu_sound(sound_21_loose_shake_2);
            }
        }

        ui_native_ensure_selection_visible(rows_per_page);
        ui_native_render(dl_status);
        update_screen();
        SDL_Delay(16);
    }

    current_target_surface = saved_target_surface;
    if (play_requested &&
        g_ui.mod_count > 0 && g_ui.selected >= 0 && g_ui.selected < g_ui.mod_count) {
        selected_mod = util_strdup(g_ui.mods[g_ui.selected].id);
    }
    return selected_mod;
}
#else
const char *ui_run_native_menu(void) {
    return ui_run_browser(g_ui.window, g_ui.renderer);
}
#endif

void ui_shutdown(void) {
    if (g_ui.download_mutex) {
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
    SDL_StopTextInput();
}

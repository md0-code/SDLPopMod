#include "ui.h"

#include "database.h"
#include "util.h"

#include <SDL.h>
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
    char *path;
    SDL_Texture *texture;
    unsigned int stamp;
} TextureCacheEntry;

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
    int needs_reload;
    int downloaded_only;
    int pop_version;
    DbModSort sort;
    char search[128];
    char status[256];
    TextureCacheEntry textures[32];
    unsigned int texture_stamp;
    SDL_GameController *controller;
} UIState;

static UIState g_ui;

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
            if (bits & (1u << col)) {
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
    for (word = strtok_r(buffer, " \t\r\n", &saveptr); word; word = strtok_r(NULL, " \t\r\n", &saveptr)) {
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
        case DB_MOD_SORT_PLAY_COUNT: return "Sort: PLAYED";
        case DB_MOD_SORT_LAST_PLAYED: return "Sort: RECENT";
        case DB_MOD_SORT_NAME:
        default: return "Sort: NAME";
    }
}

static const char *pop_label(int pop_version) {
    if (pop_version == 1) {
        return "PoP1";
    }
    if (pop_version == 2) {
        return "PoP2";
    }
    return "All";
}

static void ui_set_status(const char *text) {
    snprintf(g_ui.status, sizeof(g_ui.status), "%s", text ? text : "");
}

static void ui_clear_textures(void) {
    int i;
    for (i = 0; i < (int)(sizeof(g_ui.textures) / sizeof(g_ui.textures[0])); ++i) {
        free(g_ui.textures[i].path);
        g_ui.textures[i].path = NULL;
        if (g_ui.textures[i].texture) {
            SDL_DestroyTexture(g_ui.textures[i].texture);
            g_ui.textures[i].texture = NULL;
        }
        g_ui.textures[i].stamp = 0;
    }
}

static SDL_Texture *ui_get_texture(const char *path) {
    int i;
    int oldest = 0;
    SDL_Surface *surface;
    SDL_Texture *texture;

    if (!path || !*path || !util_file_exists(path)) {
        return NULL;
    }

    for (i = 0; i < (int)(sizeof(g_ui.textures) / sizeof(g_ui.textures[0])); ++i) {
        if (g_ui.textures[i].path && strcmp(g_ui.textures[i].path, path) == 0) {
            g_ui.textures[i].stamp = ++g_ui.texture_stamp;
            return g_ui.textures[i].texture;
        }
        if (g_ui.textures[i].stamp < g_ui.textures[oldest].stamp) {
            oldest = i;
        }
    }

    surface = IMG_Load(path);
    if (!surface) {
        return NULL;
    }
    texture = SDL_CreateTextureFromSurface(g_ui.renderer, surface);
    SDL_FreeSurface(surface);
    if (!texture) {
        return NULL;
    }

    if (g_ui.textures[oldest].texture) {
        SDL_DestroyTexture(g_ui.textures[oldest].texture);
    }
    free(g_ui.textures[oldest].path);
    g_ui.textures[oldest].path = util_strdup(path);
    g_ui.textures[oldest].texture = texture;
    g_ui.textures[oldest].stamp = ++g_ui.texture_stamp;
    return texture;
}

static int ui_reload_mods(void) {
    DbModQuery query;
    DbModBrowseEntry *mods = NULL;
    int count = 0;

    query.search = g_ui.search;
    query.downloaded_only = g_ui.downloaded_only;
    query.pop_version = g_ui.pop_version;
    query.sort = g_ui.sort;

    if (db_query_mods(&query, &mods, &count) != 0) {
        ui_set_status("Failed to query local catalog.");
        return -1;
    }

    db_free_browse_entries(g_ui.mods, g_ui.mod_count);
    g_ui.mods = mods;
    g_ui.mod_count = count;
    if (g_ui.selected >= g_ui.mod_count) {
        g_ui.selected = g_ui.mod_count > 0 ? g_ui.mod_count - 1 : 0;
    }
    if (g_ui.selected < 0) {
        g_ui.selected = 0;
    }
    if (g_ui.scroll_row < 0) {
        g_ui.scroll_row = 0;
    }
    ui_clear_textures();
    snprintf(g_ui.status, sizeof(g_ui.status), "%d mods loaded. Enter to play, D to download, F5 to refresh.", g_ui.mod_count);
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

static void ui_cycle_sort(void) {
    g_ui.sort = (DbModSort)(((int)g_ui.sort + 1) % 5);
    ui_reload_mods();
}

static void ui_cycle_pop_version(void) {
    if (g_ui.pop_version == 0) {
        g_ui.pop_version = 1;
    } else if (g_ui.pop_version == 1) {
        g_ui.pop_version = 2;
    } else {
        g_ui.pop_version = 0;
    }
    ui_reload_mods();
}

static int ui_refresh_catalog(void) {
    if (!g_ui.callbacks.refresh_catalog) {
        ui_set_status("Catalog refresh callback unavailable.");
        return -1;
    }
    ui_set_status("Refreshing catalog...");
    if (g_ui.callbacks.refresh_catalog(g_ui.callbacks.userdata) != 0) {
        ui_set_status("Catalog refresh failed.");
        return -1;
    }
    ui_reload_mods();
    return 0;
}

static int ui_download_selected(void) {
    DbModBrowseEntry *entry;
    if (g_ui.mod_count == 0 || !g_ui.callbacks.download_mod) {
        return -1;
    }
    entry = &g_ui.mods[g_ui.selected];
    ui_set_status("Downloading selected mod...");
    if (g_ui.callbacks.download_mod(entry->id, g_ui.callbacks.userdata) != 0) {
        ui_set_status("Download failed.");
        return -1;
    }
    ui_reload_mods();
    return 0;
}

static SDL_Rect ui_rect(int x, int y, int w, int h) {
    SDL_Rect r = {x, y, w, h};
    return r;
}

static int point_in_rect(int x, int y, const SDL_Rect *rect) {
    return x >= rect->x && y >= rect->y && x < rect->x + rect->w && y < rect->y + rect->h;
}

static void ui_render_button(const UIButton *button, int hot) {
    SDL_Color fill = button->enabled ? (hot ? ui_color(169, 124, 66) : ui_color(108, 74, 38)) : ui_color(75, 75, 75);
    SDL_Color border = button->enabled ? ui_color(221, 190, 124) : ui_color(110, 110, 110);
    SDL_Color text = button->enabled ? ui_color(246, 228, 188) : ui_color(180, 180, 180);
    ui_fill_rect(g_ui.renderer, &button->rect, fill);
    ui_draw_rect(g_ui.renderer, &button->rect, border);
    ui_draw_text_clipped(g_ui.renderer, button->rect.x + 8, button->rect.y + 8, button->rect.w - 16, button->label, 1, text);
}

static void ui_render_card(const DbModBrowseEntry *entry, const SDL_Rect *rect, int selected) {
    SDL_Color bg = selected ? ui_color(92, 66, 36) : ui_color(42, 46, 52);
    SDL_Color border = selected ? ui_color(239, 206, 135) : ui_color(97, 108, 120);
    SDL_Color text = ui_color(240, 231, 214);
    SDL_Rect thumb = ui_rect(rect->x + 8, rect->y + 8, rect->w - 16, rect->h / 2);
    SDL_Texture *tex = ui_get_texture(entry->screenshot_path);
    char meta[64];

    ui_fill_rect(g_ui.renderer, rect, bg);
    ui_draw_rect(g_ui.renderer, rect, border);

    ui_fill_rect(g_ui.renderer, &thumb, ui_color(60, 64, 71));
    if (tex) {
        SDL_RenderCopy(g_ui.renderer, tex, NULL, &thumb);
    } else {
        int x;
        for (x = 0; x < thumb.w; x += 16) {
            SDL_SetRenderDrawColor(g_ui.renderer, 78, 84, 92, 255);
            SDL_RenderDrawLine(g_ui.renderer, thumb.x + x, thumb.y, thumb.x, thumb.y + x);
        }
        ui_draw_text(g_ui.renderer, thumb.x + 8, thumb.y + 8, "NO SHOT", 1, ui_color(197, 197, 197));
    }

    ui_draw_text_clipped(g_ui.renderer, rect->x + 8, rect->y + rect->h / 2 + 12, rect->w - 16, entry->name, 1, text);
    snprintf(meta, sizeof(meta), "%d  %dlv  %s", entry->creation_year, entry->levels_changed, entry->is_downloaded == 2 ? "READY" : "REMOTE");
    ui_draw_text_clipped(g_ui.renderer, rect->x + 8, rect->y + rect->h / 2 + 28, rect->w - 16, meta, 1, ui_color(209, 183, 124));
    ui_draw_text_clipped(g_ui.renderer, rect->x + 8, rect->y + rect->h / 2 + 44, rect->w - 16, entry->authors, 1, ui_color(183, 198, 213));
}

static void ui_render_detail(const DbModBrowseEntry *entry, const SDL_Rect *pane) {
    char lines[8][160];
    char meta[160];
    int line_count;
    SDL_Rect hero = ui_rect(pane->x + 12, pane->y + 12, pane->w - 24, 180);
    SDL_Texture *tex = ui_get_texture(entry->screenshot_path);

    ui_fill_rect(g_ui.renderer, pane, ui_color(29, 31, 35));
    ui_draw_rect(g_ui.renderer, pane, ui_color(142, 120, 80));
    ui_fill_rect(g_ui.renderer, &hero, ui_color(61, 67, 76));
    if (tex) {
        SDL_RenderCopy(g_ui.renderer, tex, NULL, &hero);
    } else {
        ui_draw_text(g_ui.renderer, hero.x + 16, hero.y + 16, "SCREENSHOT PENDING", 1, ui_color(202, 202, 202));
    }

    ui_draw_text_clipped(g_ui.renderer, pane->x + 12, pane->y + 208, pane->w - 24, entry->name, 2, ui_color(246, 231, 200));
    snprintf(meta, sizeof(meta), "Author: %s", entry->authors && *entry->authors ? entry->authors : "Unknown");
    ui_draw_text_clipped(g_ui.renderer, pane->x + 12, pane->y + 230, pane->w - 24, meta, 1, ui_color(188, 210, 233));
    snprintf(meta, sizeof(meta), "Tags: %s", entry->tags && *entry->tags ? entry->tags : "none");
    ui_draw_text_clipped(g_ui.renderer, pane->x + 12, pane->y + 246, pane->w - 24, meta, 1, ui_color(210, 189, 135));
    snprintf(meta, sizeof(meta), "Year %d  PoP%d  Levels %d  Rating %.2f  Played %d",
             entry->creation_year, entry->pop_version, entry->levels_changed, entry->enjoyment_score, entry->play_count);
    ui_draw_text_clipped(g_ui.renderer, pane->x + 12, pane->y + 262, pane->w - 24, meta, 1, ui_color(215, 215, 215));

    memset(lines, 0, sizeof(lines));
    line_count = ui_wrap_text(entry->description && *entry->description ? entry->description : "No description available.",
                              (pane->w - 24) / 8, lines, 8);
    for (int i = 0; i < line_count; ++i) {
        ui_draw_text_clipped(g_ui.renderer, pane->x + 12, pane->y + 294 + i * 16, pane->w - 24, lines[i], 1, ui_color(236, 236, 236));
    }
}

static void ui_render(void) {
    int width;
    int height;
    int columns = 2;
    int card_h = 180;
    int grid_y = 92;
    int grid_h;
    int rows_per_page;
    int left_w;
    SDL_Rect top_bar;
    SDL_Rect filter_bar;
    SDL_Rect list_pane;
    SDL_Rect detail_pane;
    UIButton buttons[5];
    int button_count = 0;
    int i;
    int start_index;
    int end_index;

    SDL_GetRendererOutputSize(g_ui.renderer, &width, &height);
    left_w = width * 58 / 100;
    grid_h = height - grid_y - 64;
    rows_per_page = grid_h / (card_h + 12);
    if (rows_per_page < 1) {
        rows_per_page = 1;
    }
    ui_ensure_selection_visible(columns, rows_per_page);

    SDL_SetRenderDrawColor(g_ui.renderer, 16, 19, 24, 255);
    SDL_RenderClear(g_ui.renderer);

    top_bar = ui_rect(0, 0, width, 44);
    filter_bar = ui_rect(0, 44, width, 44);
    list_pane = ui_rect(12, grid_y, left_w - 18, height - grid_y - 52);
    detail_pane = ui_rect(left_w + 6, grid_y, width - left_w - 18, height - grid_y - 52);

    ui_fill_rect(g_ui.renderer, &top_bar, ui_color(56, 39, 22));
    ui_fill_rect(g_ui.renderer, &filter_bar, ui_color(78, 60, 33));
    ui_draw_text(g_ui.renderer, 16, 12, "MOD BROWSER", 2, ui_color(247, 227, 180));
    ui_draw_text_clipped(g_ui.renderer, width - 340, 14, 324, g_ui.status, 1, ui_color(220, 220, 220));

    buttons[button_count++] = (UIButton){"Refresh", ui_rect(16, 52, 88, 26), 1};
    buttons[button_count++] = (UIButton){g_ui.downloaded_only ? "Local: ON" : "Local: OFF", ui_rect(112, 52, 96, 26), 1};
    buttons[button_count++] = (UIButton){sort_label(g_ui.sort), ui_rect(216, 52, 96, 26), 1};
    buttons[button_count++] = (UIButton){pop_label(g_ui.pop_version), ui_rect(320, 52, 72, 26), 1};
    buttons[button_count++] = (UIButton){g_ui.mod_count > 0 && g_ui.mods[g_ui.selected].is_downloaded == 2 ? "Play" : "Download",
                                         ui_rect(width - 120, 52, 96, 26), g_ui.mod_count > 0};
    for (i = 0; i < button_count; ++i) {
        ui_render_button(&buttons[i], g_ui.hovered_button == i);
    }

    ui_draw_text(g_ui.renderer, 408, 59, "Search:", 1, ui_color(244, 232, 198));
    ui_draw_rect(g_ui.renderer, &(SDL_Rect){468, 52, width - 600, 26}, ui_color(203, 177, 118));
    ui_draw_text_clipped(g_ui.renderer, 476, 59, width - 616, g_ui.search[0] ? g_ui.search : "type to filter by name, author, tags", 1,
                         g_ui.search[0] ? ui_color(250, 250, 250) : ui_color(170, 170, 170));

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
        int gap = 12;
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
        ui_draw_text(g_ui.renderer, detail_pane.x + 16, detail_pane.y + 16, "NO MODS MATCH THE CURRENT FILTERS.", 1, ui_color(220, 220, 220));
    }

    SDL_RenderPresent(g_ui.renderer);
}

static int ui_handle_mouse_down(int x, int y) {
    int width;
    int height;
    int left_w;
    UIButton buttons[5];

    SDL_GetRendererOutputSize(g_ui.renderer, &width, &height);
    left_w = width * 58 / 100;
    buttons[0] = (UIButton){"Refresh", ui_rect(16, 52, 88, 26), 1};
    buttons[1] = (UIButton){g_ui.downloaded_only ? "Local: ON" : "Local: OFF", ui_rect(112, 52, 96, 26), 1};
    buttons[2] = (UIButton){sort_label(g_ui.sort), ui_rect(216, 52, 96, 26), 1};
    buttons[3] = (UIButton){pop_label(g_ui.pop_version), ui_rect(320, 52, 72, 26), 1};
    buttons[4] = (UIButton){g_ui.mod_count > 0 && g_ui.mods[g_ui.selected].is_downloaded == 2 ? "Play" : "Download",
                            ui_rect(width - 120, 52, 96, 26), g_ui.mod_count > 0};

    for (int i = 0; i < 5; ++i) {
                if (buttons[i].enabled && point_in_rect(x, y, &buttons[i].rect)) {
            if (i == 0) {
                ui_refresh_catalog();
            } else if (i == 1) {
                g_ui.downloaded_only = !g_ui.downloaded_only;
                ui_reload_mods();
            } else if (i == 2) {
                ui_cycle_sort();
            } else if (i == 3) {
                ui_cycle_pop_version();
            } else if (i == 4) {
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

    if (y >= 92 && x < left_w && g_ui.mod_count > 0) {
        int columns = 2;
        int card_h = 180;
        int gap = 12;
        int card_w = (left_w - 18 - gap * (columns + 1)) / columns;
        int rel_x = x - 12;
        int rel_y = y - 92;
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
    } else if (key->keysym.sym == SDLK_s) {
        ui_cycle_sort();
    } else if (key->keysym.sym == SDLK_p) {
        ui_cycle_pop_version();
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
        if (g_ui.selected + 1 < g_ui.mod_count) {
            ++g_ui.selected;
        }
    } else if (key->keysym.sym == SDLK_LEFT) {
        if (g_ui.selected > 0) {
            --g_ui.selected;
        }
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
    g_ui.sort = DB_MOD_SORT_NAME;
    if (callbacks) {
        g_ui.callbacks = *callbacks;
    }
    if (!(IMG_Init(IMG_INIT_PNG) & IMG_INIT_PNG)) {
        return -1;
    }
    SDL_StartTextInput();
    if (ui_reload_mods() != 0) {
        return -1;
    }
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
        while (SDL_PollEvent(&event)) {
            switch (event.type) {
                case SDL_QUIT:
                    g_ui.running = 0;
                    break;
                case SDL_MOUSEMOTION:
                    g_ui.hovered_button = -1;
                    for (int i = 0; i < 5; ++i) {
                        UIButton buttons[5] = {
                            {"Refresh", ui_rect(16, 52, 88, 26), 1},
                            {g_ui.downloaded_only ? "Local: ON" : "Local: OFF", ui_rect(112, 52, 96, 26), 1},
                            {sort_label(g_ui.sort), ui_rect(216, 52, 96, 26), 1},
                            {pop_label(g_ui.pop_version), ui_rect(320, 52, 72, 26), 1},
                            {g_ui.mod_count > 0 && g_ui.mods[g_ui.selected].is_downloaded == 2 ? "Play" : "Download",
                             ui_rect(0, 0, 0, 0), g_ui.mod_count > 0}
                        };
                        int width;
                        SDL_GetRendererOutputSize(g_ui.renderer, &width, NULL);
                        buttons[4].rect = ui_rect(width - 120, 52, 96, 26);
                        if (point_in_rect(event.motion.x, event.motion.y, &buttons[i].rect)) {
                            g_ui.hovered_button = i;
                            break;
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
                    if (strlen(g_ui.search) + strlen(event.text.text) < sizeof(g_ui.search) - 1) {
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

void ui_shutdown(void) {
    db_free_browse_entries(g_ui.mods, g_ui.mod_count);
    g_ui.mods = NULL;
    g_ui.mod_count = 0;
    ui_clear_textures();
    if (g_ui.controller) {
        SDL_GameControllerClose(g_ui.controller);
        g_ui.controller = NULL;
    }
    SDL_StopTextInput();
    IMG_Quit();
}

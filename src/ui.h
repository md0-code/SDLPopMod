#ifndef SDLPOPMOD_UI_H
#define SDLPOPMOD_UI_H

#include <SDL.h>

typedef struct {
    int (*refresh_catalog)(void *userdata);
    int (*download_mod)(const char *mod_id, void *userdata);
    const char *data_dir;
    void *userdata;
} UICallbacks;

int ui_init(SDL_Window *window, SDL_Renderer *renderer, const UICallbacks *callbacks);
const char *ui_run_browser(SDL_Window *window, SDL_Renderer *renderer);
const char *ui_run_native_menu(void);
void ui_notify_auto_download(const char *mod_id_or_null);
size_t ui_catalog_text(char *out, size_t capacity);
void ui_close_catalog(void);
size_t ui_catalog_text(char *out, size_t capacity);
void ui_close_catalog(void);
void ui_shutdown(void);

#endif

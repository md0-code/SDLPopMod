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
void ui_shutdown(void);

#endif

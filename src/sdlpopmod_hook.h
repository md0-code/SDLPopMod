#ifndef SDLPOPMOD_HOOK_H
#define SDLPOPMOD_HOOK_H

#include <SDL.h>

int sdlpopmod_is_title_screen_active(void);
void sdlpopmod_hook_init(SDL_Window *window, SDL_Renderer *renderer);
int sdlpopmod_handle_event(SDL_Window *window, SDL_Renderer *renderer, const SDL_Event *event);
void sdlpopmod_before_present(SDL_Window *window, SDL_Renderer *renderer);
void sdlpopmod_draw_mods_option(SDL_Renderer *renderer);

#endif

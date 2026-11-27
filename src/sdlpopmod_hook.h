#ifndef SDLPOPMOD_HOOK_H
#define SDLPOPMOD_HOOK_H

/*
 * Called from patched SDLPoP main() after SDL_Init().
 * Opens the database, resolves the data directory, and starts a background
 * thread to sync the mod catalog from mods.xml.
 */
void sdlpopmod_init(void);
void sdlpopmod_shutdown(void);
int sdlpopmod_download_paused(void);
enum { SDLPOPMOD_WAITING_FOR_BROWSER = 2 };
/* Explicit player action. The background sync never opens the desktop browser. */
int sdlpopmod_install_catalog_set(const char *id);
int sdlpopmod_open_download_page(const char *id, int screenshot);
char *sdlpopmod_find_import(const char *basename);

/*
 * Called from the patched pause-menu handler when the player selects
 * "Custom Levels" (between "Restart Level" and "Settings").
 * Blocks until the player activates an entry or presses Escape.
 */
void sdlpopmod_select_mod(const char *id);
void sdlpopmod_open_mod_list(void);

/*
 * Called from the patched return-to-menu code path.
 * Swaps saves back and clears the active levelset if a mod was active.
 */
void sdlpopmod_on_return_to_menu(void);

/* Sentinel returned by the UI for the fixed "Original Game" first entry. */
#define SDLPOPMOD_ORIGINAL_ID "_original"

#endif

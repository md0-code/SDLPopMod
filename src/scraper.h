#ifndef SDLPOPMOD_SCRAPER_H
#define SDLPOPMOD_SCRAPER_H

#include "sdlpopmod.h"

void scraper_cancel(void);
void scraper_reset_cancel(void);
int scraper_cancelled(void);
char *scraper_download_mods_xml(void);
int scraper_is_browser_page(const char *text);
int scraper_parse_mods_xml(const char *xml, ModMetadata **out_mods, int *out_count);
enum { SCRAPER_RETRY_LATER = -2, SCRAPER_BROWSER_PAGE = -3 };
int scraper_download_screenshot(const char *id, int index, const char *path, int (*cancel)(void *), void *user);
int scraper_download_mod(const char *mod_id, const char *dest_path, scraper_progress_cb progress_cb, void *userdata);

#endif

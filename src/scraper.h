#ifndef SDLPOPMOD_SCRAPER_H
#define SDLPOPMOD_SCRAPER_H

#include "sdlpopmod.h"

char *scraper_fetch_mods_xml(const char *cache_path);
int scraper_parse_mods_xml(const char *xml, ModMetadata **out_mods, int *out_count);
int scraper_download_mod(const char *mod_id, const char *dest_path, scraper_progress_cb progress_cb, void *userdata);
int scraper_download_screenshots(const char *mod_id, int n_screenshots, const char *dest_dir);

#endif

#ifndef SDLPOPMOD_H
#define SDLPOPMOD_H

#include <stddef.h>

#define SDLPOPMOD_DEFAULT_CACHE_MAX_AGE_SECONDS (24 * 60 * 60)
#define SDLPOPMOD_MAX_ARCHIVE_FILES 10000
#define SDLPOPMOD_MAX_ARCHIVE_TOTAL_UNCOMPRESSED (500LL * 1024LL * 1024LL)

typedef struct {
    int author_id;
    char *author_name;
    int author_type;
} ModAuthor;

typedef struct {
    int tag_id;
    char *tag_name;
} ModTag;

typedef struct {
    char *id;
    char *name;
    int pop_version;
    int creation_year;
    char *description;
    int starting_minutes;
    char *cheat_code;
    int altered_graphics;
    int altered_audio;
    int levels_changed;
    int n_screenshots;
    double enjoyment_score;
    double difficulty_score;
    char *s_executable_sdlpop;
    ModAuthor *authors;
    int authors_count;
    ModTag *tags;
    int tags_count;
} ModMetadata;

typedef void (*scraper_progress_cb)(const char *label, long long current, long long total, void *userdata);

void mod_metadata_free(ModMetadata *mod);
void mod_metadata_array_free(ModMetadata *mods, int count);

#endif

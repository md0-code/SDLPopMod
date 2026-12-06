#ifndef SDLPOPMOD_DATABASE_H
#define SDLPOPMOD_DATABASE_H

#include "sdlpopmod.h"

typedef enum {
    DB_MOD_SORT_NAME = 0,
    DB_MOD_SORT_YEAR = 1,
    DB_MOD_SORT_ENJOYMENT = 2,
    DB_MOD_SORT_PLAY_COUNT = 3,
    DB_MOD_SORT_LAST_PLAYED = 4
} DbModSort;

typedef struct {
    const char *search;
    int downloaded_only;
    DbModSort sort;
} DbModQuery;

typedef struct {
    char *id;
    char *name;
    char *description;
    char *authors;
    char *tags;
    char *extracted_path;
    char *last_played_at;
    int pop_version;
    int creation_year;
    int levels_changed;
    int n_screenshots;
    int altered_graphics;
    int altered_audio;
    int is_downloaded;
    int play_count;
    double enjoyment_score;
    double difficulty_score;
} DbModBrowseEntry;

int db_open(const char *data_dir);
void db_close(void);
int db_migrate(void);
int db_upsert_mods(const ModMetadata *mods, int count, const char *xml_fetched_at);
int db_set_setting(const char *key, const char *value);
char *db_get_setting(const char *key);
int db_get_mod(const char *mod_id, ModMetadata *out_mod);
int db_get_mod_count(void);
int db_query_mods(const DbModQuery *query, DbModBrowseEntry **out_entries, int *out_count);
void db_free_browse_entries(DbModBrowseEntry *entries, int count);
int db_get_download_state(const char *mod_id, int *out_is_downloaded);
int db_mark_downloaded(const char *mod_id, int is_downloaded, const char *downloaded_at, const char *extracted_path);
int db_record_mod_played(const char *mod_id, const char *played_at);

/*
 * Returns a heap-allocated array of mod IDs that have not yet been fully
 * downloaded (is_downloaded != 2), ordered oldest-first (creation_year ASC,
 * then id ASC for stability).  The caller owns every string and must free
 * each element as well as the array itself.  *out_count is set to the number
 * of returned IDs.  Returns 0 on success, -1 on error.
 */
int db_query_pending_download_ids(char ***out_ids, int *out_count);
/* The number of catalog sets not yet fully downloaded. */
int db_count_pending_downloads(void);

#endif

#include "database.h"
#include "util.h"

#include <sqlite3.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static sqlite3 *g_db = NULL;

static int step_done(sqlite3_stmt *stmt) {
    if (sqlite3_step(stmt) != SQLITE_DONE) {
        fprintf(stderr, "SQLite step error: %s\n", sqlite3_errmsg(g_db));
        return -1;
    }
    return 0;
}

static int exec_sql(const char *sql) {
    char *errmsg = NULL;
    int rc = sqlite3_exec(g_db, sql, NULL, NULL, &errmsg);
    if (rc != SQLITE_OK) {
        fprintf(stderr, "SQLite error: %s\n", errmsg ? errmsg : "unknown");
        sqlite3_free(errmsg);
        return -1;
    }
    return 0;
}

int db_open(const char *data_dir) {
    char *db_path;
    int rc;

    if (g_db) {
        return 0;
    }
    if (!data_dir) {
        return -1;
    }
    if (util_mkdir_p(data_dir) != 0) {
        return -1;
    }

    db_path = util_path_join(data_dir, "sdlpopmod.db");
    if (!db_path) {
        return -1;
    }

    rc = sqlite3_open_v2(db_path, &g_db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX, NULL);
    free(db_path);
    if (rc != SQLITE_OK) {
        db_close();
        return -1;
    }

    sqlite3_busy_timeout(g_db, 5000);

    if (exec_sql("PRAGMA journal_mode=WAL;") != 0 ||
        exec_sql("PRAGMA foreign_keys=ON;") != 0) {
        db_close();
        return -1;
    }
    return 0;
}

void db_close(void) {
    if (g_db) {
        sqlite3_close(g_db);
        g_db = NULL;
    }
}

int db_migrate(void) {
    return exec_sql(
        "CREATE TABLE IF NOT EXISTS mods ("
        "id TEXT PRIMARY KEY,"
        "name TEXT NOT NULL,"
        "pop_version INTEGER NOT NULL,"
        "creation_year INTEGER,"
        "description TEXT,"
        "starting_minutes INTEGER,"
        "cheat_code TEXT,"
        "altered_graphics INTEGER DEFAULT 0,"
        "altered_audio INTEGER DEFAULT 0,"
        "levels_changed INTEGER DEFAULT 0,"
        "n_screenshots INTEGER DEFAULT 0,"
        "enjoyment_score REAL DEFAULT 0.0,"
        "difficulty_score REAL DEFAULT 0.0,"
        "s_executable_sdlpop TEXT,"
        "is_downloaded INTEGER DEFAULT 0,"
        "downloaded_at TEXT,"
        "extracted_path TEXT,"
        "play_count INTEGER DEFAULT 0,"
        "last_played_at TEXT,"
        "xml_fetched_at TEXT"
        ");"
        "CREATE TABLE IF NOT EXISTS authors ("
        "mod_id TEXT NOT NULL REFERENCES mods(id) ON DELETE CASCADE,"
        "author_id INTEGER NOT NULL,"
        "author_name TEXT NOT NULL,"
        "author_type INTEGER NOT NULL,"
        "PRIMARY KEY (mod_id, author_id)"
        ");"
        "CREATE TABLE IF NOT EXISTS tags ("
        "mod_id TEXT NOT NULL REFERENCES mods(id) ON DELETE CASCADE,"
        "tag_id INTEGER NOT NULL,"
        "tag_name TEXT NOT NULL,"
        "PRIMARY KEY (mod_id, tag_id)"
        ");"
        "CREATE TABLE IF NOT EXISTS screenshots ("
        "mod_id TEXT NOT NULL REFERENCES mods(id) ON DELETE CASCADE,"
        "idx INTEGER NOT NULL,"
        "local_path TEXT,"
        "PRIMARY KEY (mod_id, idx)"
        ");"
        "CREATE TABLE IF NOT EXISTS saves ("
        "mod_id TEXT NOT NULL REFERENCES mods(id) ON DELETE CASCADE,"
        "slot_name TEXT NOT NULL,"
        "backup_path TEXT NOT NULL,"
        "updated_at TEXT,"
        "PRIMARY KEY (mod_id, slot_name)"
        ");"
        "CREATE TABLE IF NOT EXISTS settings ("
        "key TEXT PRIMARY KEY,"
        "value TEXT"
        ");"
        "INSERT INTO settings(key, value)"
        " SELECT 'schema_version', '1'"
        " WHERE NOT EXISTS (SELECT 1 FROM settings WHERE key='schema_version');"
        "DELETE FROM mods WHERE pop_version <> 1;");
}

static int bind_text(sqlite3_stmt *stmt, int index, const char *value) {
    return sqlite3_bind_text(stmt, index, value, -1, SQLITE_TRANSIENT);
}

static char *column_strdup(sqlite3_stmt *stmt, int index) {
    if (sqlite3_column_type(stmt, index) == SQLITE_NULL) {
        return NULL;
    }
    return util_strdup((const char *)sqlite3_column_text(stmt, index));
}

int db_upsert_mods(const ModMetadata *mods, int count, const char *xml_fetched_at) {
    sqlite3_stmt *mod_stmt = NULL;
    sqlite3_stmt *delete_authors = NULL;
    sqlite3_stmt *author_stmt = NULL;
    sqlite3_stmt *delete_tags = NULL;
    sqlite3_stmt *tag_stmt = NULL;
    sqlite3_stmt *delete_screenshots = NULL;
    sqlite3_stmt *screenshot_stmt = NULL;
    int i;
    int j;
    int rc = -1;

    if (!g_db) {
        return -1;
    }

    if (exec_sql("BEGIN IMMEDIATE TRANSACTION;") != 0) {
        return -1;
    }

    if (sqlite3_prepare_v2(g_db,
                           "INSERT INTO mods("
                           "id,name,pop_version,creation_year,description,starting_minutes,cheat_code,"
                           "altered_graphics,altered_audio,levels_changed,n_screenshots,enjoyment_score,"
                           "difficulty_score,s_executable_sdlpop,xml_fetched_at)"
                           " VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)"
                           " ON CONFLICT(id) DO UPDATE SET "
                           "name=excluded.name,"
                           "pop_version=excluded.pop_version,"
                           "creation_year=excluded.creation_year,"
                           "description=excluded.description,"
                           "starting_minutes=excluded.starting_minutes,"
                           "cheat_code=excluded.cheat_code,"
                           "altered_graphics=excluded.altered_graphics,"
                           "altered_audio=excluded.altered_audio,"
                           "levels_changed=excluded.levels_changed,"
                           "n_screenshots=excluded.n_screenshots,"
                           "enjoyment_score=excluded.enjoyment_score,"
                           "difficulty_score=excluded.difficulty_score,"
                           "s_executable_sdlpop=excluded.s_executable_sdlpop,"
                           "xml_fetched_at=excluded.xml_fetched_at;",
                           -1, &mod_stmt, NULL) != SQLITE_OK ||
        sqlite3_prepare_v2(g_db, "DELETE FROM authors WHERE mod_id=?;", -1, &delete_authors, NULL) != SQLITE_OK ||
        sqlite3_prepare_v2(g_db,
                           "INSERT INTO authors(mod_id,author_id,author_name,author_type) VALUES(?,?,?,?)"
                           " ON CONFLICT(mod_id, author_id) DO UPDATE SET "
                           "author_name=excluded.author_name, author_type=excluded.author_type;",
                           -1, &author_stmt, NULL) != SQLITE_OK ||
        sqlite3_prepare_v2(g_db, "DELETE FROM tags WHERE mod_id=?;", -1, &delete_tags, NULL) != SQLITE_OK ||
        sqlite3_prepare_v2(g_db,
                           "INSERT INTO tags(mod_id,tag_id,tag_name) VALUES(?,?,?)"
                           " ON CONFLICT(mod_id, tag_id) DO UPDATE SET tag_name=excluded.tag_name;",
                           -1, &tag_stmt, NULL) != SQLITE_OK ||
        sqlite3_prepare_v2(g_db, "DELETE FROM screenshots WHERE mod_id=?;", -1, &delete_screenshots, NULL) != SQLITE_OK ||
        sqlite3_prepare_v2(g_db, "INSERT INTO screenshots(mod_id,idx,local_path) VALUES(?,?,NULL);", -1, &screenshot_stmt, NULL) != SQLITE_OK) {
        goto cleanup;
    }

    for (i = 0; i < count; ++i) {
        const ModMetadata *mod = &mods[i];
        if (mod->pop_version != 1) {
            continue;
        }
        sqlite3_reset(mod_stmt);
        sqlite3_clear_bindings(mod_stmt);
        bind_text(mod_stmt, 1, mod->id);
        bind_text(mod_stmt, 2, mod->name ? mod->name : "");
        sqlite3_bind_int(mod_stmt, 3, mod->pop_version);
        sqlite3_bind_int(mod_stmt, 4, mod->creation_year);
        bind_text(mod_stmt, 5, mod->description ? mod->description : "");
        sqlite3_bind_int(mod_stmt, 6, mod->starting_minutes);
        bind_text(mod_stmt, 7, mod->cheat_code ? mod->cheat_code : "");
        sqlite3_bind_int(mod_stmt, 8, mod->altered_graphics);
        sqlite3_bind_int(mod_stmt, 9, mod->altered_audio);
        sqlite3_bind_int(mod_stmt, 10, mod->levels_changed);
        sqlite3_bind_int(mod_stmt, 11, mod->n_screenshots);
        sqlite3_bind_double(mod_stmt, 12, mod->enjoyment_score);
        sqlite3_bind_double(mod_stmt, 13, mod->difficulty_score);
        bind_text(mod_stmt, 14, mod->s_executable_sdlpop ? mod->s_executable_sdlpop : "");
        bind_text(mod_stmt, 15, xml_fetched_at ? xml_fetched_at : "");
        if (step_done(mod_stmt) != 0) {
            goto cleanup;
        }

        sqlite3_reset(delete_authors);
        sqlite3_clear_bindings(delete_authors);
        bind_text(delete_authors, 1, mod->id);
        if (step_done(delete_authors) != 0) {
            goto cleanup;
        }

        for (j = 0; j < mod->authors_count; ++j) {
            sqlite3_reset(author_stmt);
            sqlite3_clear_bindings(author_stmt);
            bind_text(author_stmt, 1, mod->id);
            sqlite3_bind_int(author_stmt, 2, mod->authors[j].author_id);
            bind_text(author_stmt, 3, mod->authors[j].author_name ? mod->authors[j].author_name : "");
            sqlite3_bind_int(author_stmt, 4, mod->authors[j].author_type);
            if (step_done(author_stmt) != 0) {
                goto cleanup;
            }
        }

        sqlite3_reset(delete_tags);
        sqlite3_clear_bindings(delete_tags);
        bind_text(delete_tags, 1, mod->id);
        if (step_done(delete_tags) != 0) {
            goto cleanup;
        }

        for (j = 0; j < mod->tags_count; ++j) {
            sqlite3_reset(tag_stmt);
            sqlite3_clear_bindings(tag_stmt);
            bind_text(tag_stmt, 1, mod->id);
            sqlite3_bind_int(tag_stmt, 2, mod->tags[j].tag_id);
            bind_text(tag_stmt, 3, mod->tags[j].tag_name ? mod->tags[j].tag_name : "");
            if (step_done(tag_stmt) != 0) {
                goto cleanup;
            }
        }

        sqlite3_reset(delete_screenshots);
        sqlite3_clear_bindings(delete_screenshots);
        bind_text(delete_screenshots, 1, mod->id);
        if (step_done(delete_screenshots) != 0) {
            goto cleanup;
        }

        for (j = 1; j <= mod->n_screenshots; ++j) {
            sqlite3_reset(screenshot_stmt);
            sqlite3_clear_bindings(screenshot_stmt);
            bind_text(screenshot_stmt, 1, mod->id);
            sqlite3_bind_int(screenshot_stmt, 2, j);
            if (step_done(screenshot_stmt) != 0) {
                goto cleanup;
            }
        }
    }

    if (exec_sql("COMMIT;") != 0) {
        goto cleanup;
    }
    rc = 0;

cleanup:
    if (rc != 0) {
        exec_sql("ROLLBACK;");
    }
    sqlite3_finalize(mod_stmt);
    sqlite3_finalize(delete_authors);
    sqlite3_finalize(author_stmt);
    sqlite3_finalize(delete_tags);
    sqlite3_finalize(tag_stmt);
    sqlite3_finalize(delete_screenshots);
    sqlite3_finalize(screenshot_stmt);
    return rc;
}

int db_set_setting(const char *key, const char *value) {
    sqlite3_stmt *stmt;
    int rc;
    if (!g_db) {
        return -1;
    }
    rc = sqlite3_prepare_v2(g_db, "INSERT INTO settings(key,value) VALUES(?,?) ON CONFLICT(key) DO UPDATE SET value=excluded.value;", -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        return -1;
    }
    bind_text(stmt, 1, key);
    if (value) {
        bind_text(stmt, 2, value);
    } else {
        sqlite3_bind_null(stmt, 2);
    }
    rc = step_done(stmt);
    sqlite3_finalize(stmt);
    return rc;
}

char *db_get_setting(const char *key) {
    sqlite3_stmt *stmt;
    char *value = NULL;
    if (!g_db) {
        return NULL;
    }
    if (sqlite3_prepare_v2(g_db, "SELECT value FROM settings WHERE key=?;", -1, &stmt, NULL) != SQLITE_OK) {
        return NULL;
    }
    bind_text(stmt, 1, key);
    if (sqlite3_step(stmt) == SQLITE_ROW && sqlite3_column_type(stmt, 0) != SQLITE_NULL) {
        value = util_strdup((const char *)sqlite3_column_text(stmt, 0));
    }
    sqlite3_finalize(stmt);
    return value;
}

int db_get_mod(const char *mod_id, ModMetadata *out_mod) {
    sqlite3_stmt *stmt;
    if (!g_db || !mod_id || !out_mod) {
        return -1;
    }
    memset(out_mod, 0, sizeof(*out_mod));
    if (sqlite3_prepare_v2(g_db,
                           "SELECT id,name,pop_version,creation_year,description,starting_minutes,cheat_code,"
                           "altered_graphics,altered_audio,levels_changed,n_screenshots,enjoyment_score,"
                           "difficulty_score,s_executable_sdlpop FROM mods WHERE id=?;",
                           -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    bind_text(stmt, 1, mod_id);
    if (sqlite3_step(stmt) != SQLITE_ROW) {
        sqlite3_finalize(stmt);
        return -1;
    }
    out_mod->id = column_strdup(stmt, 0);
    out_mod->name = column_strdup(stmt, 1);
    out_mod->pop_version = sqlite3_column_int(stmt, 2);
    out_mod->creation_year = sqlite3_column_int(stmt, 3);
    out_mod->description = column_strdup(stmt, 4);
    out_mod->starting_minutes = sqlite3_column_int(stmt, 5);
    out_mod->cheat_code = column_strdup(stmt, 6);
    out_mod->altered_graphics = sqlite3_column_int(stmt, 7);
    out_mod->altered_audio = sqlite3_column_int(stmt, 8);
    out_mod->levels_changed = sqlite3_column_int(stmt, 9);
    out_mod->n_screenshots = sqlite3_column_int(stmt, 10);
    out_mod->enjoyment_score = sqlite3_column_double(stmt, 11);
    out_mod->difficulty_score = sqlite3_column_double(stmt, 12);
    out_mod->s_executable_sdlpop = column_strdup(stmt, 13);
    sqlite3_finalize(stmt);
    return out_mod->id ? 0 : -1;
}

int db_get_mod_count(void) {
    sqlite3_stmt *stmt;
    int count = -1;
    if (!g_db) {
        return -1;
    }
    if (sqlite3_prepare_v2(g_db, "SELECT COUNT(*) FROM mods;", -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        count = sqlite3_column_int(stmt, 0);
    }
    sqlite3_finalize(stmt);
    return count;
}

int db_query_mods(const DbModQuery *query, DbModBrowseEntry **out_entries, int *out_count) {
    const char *order_by = "m.name COLLATE NOCASE ASC";
    const char *search_value = "";
    char *search_like = NULL;
    sqlite3_stmt *stmt = NULL;
    DbModBrowseEntry *entries = NULL;
    int count = 0;
    int capacity = 0;

    if (!g_db || !query || !out_entries || !out_count) {
        return -1;
    }

    switch (query->sort) {
        case DB_MOD_SORT_YEAR:
            order_by = "m.creation_year DESC, m.name COLLATE NOCASE ASC";
            break;
        case DB_MOD_SORT_ENJOYMENT:
            order_by = "m.enjoyment_score DESC, m.name COLLATE NOCASE ASC";
            break;
        case DB_MOD_SORT_PLAY_COUNT:
            order_by = "m.play_count DESC, m.name COLLATE NOCASE ASC";
            break;
        case DB_MOD_SORT_LAST_PLAYED:
            order_by = "m.last_played_at DESC, m.name COLLATE NOCASE ASC";
            break;
        case DB_MOD_SORT_NAME:
        default:
            break;
    }

    if (query->search && *query->search) {
        size_t len = strlen(query->search);
        search_like = (char *)malloc(len + 3);
        if (!search_like) {
            return -1;
        }
        search_like[0] = '%';
        memcpy(search_like + 1, query->search, len);
        search_like[len + 1] = '%';
        search_like[len + 2] = '\0';
        search_value = search_like;
    }

    {
        char sql[2048];
        snprintf(sql, sizeof(sql),
                 "SELECT m.id, m.name, COALESCE(m.description,''), "
                 "COALESCE((SELECT GROUP_CONCAT(author_name, ', ') FROM authors a WHERE a.mod_id = m.id), ''), "
                 "COALESCE((SELECT GROUP_CONCAT(tag_name, ', ') FROM tags t WHERE t.mod_id = m.id), ''), "
                 "COALESCE((SELECT local_path FROM screenshots s WHERE s.mod_id = m.id AND s.idx = 1), ''), "
                 "COALESCE(m.extracted_path, ''), COALESCE(m.last_played_at, ''), "
                 "m.pop_version, m.creation_year, m.levels_changed, m.altered_graphics, m.altered_audio, "
                 "m.n_screenshots, m.is_downloaded, m.play_count, m.enjoyment_score, m.difficulty_score "
                 "FROM mods m "
                 "WHERE (? = '' OR m.name LIKE ? COLLATE NOCASE OR m.description LIKE ? COLLATE NOCASE "
                 "OR EXISTS (SELECT 1 FROM authors a WHERE a.mod_id = m.id AND a.author_name LIKE ? COLLATE NOCASE) "
                 "OR EXISTS (SELECT 1 FROM tags t WHERE t.mod_id = m.id AND t.tag_name LIKE ? COLLATE NOCASE)) "
                 "AND (? = 0 OR m.is_downloaded = 2) "
                 "ORDER BY %s;",
                 order_by);
        if (sqlite3_prepare_v2(g_db, sql, -1, &stmt, NULL) != SQLITE_OK) {
            free(search_like);
            return -1;
        }
    }

    bind_text(stmt, 1, search_value);
    bind_text(stmt, 2, search_value);
    bind_text(stmt, 3, search_value);
    bind_text(stmt, 4, search_value);
    bind_text(stmt, 5, search_value);
    sqlite3_bind_int(stmt, 6, query->downloaded_only ? 1 : 0);

    while (sqlite3_step(stmt) == SQLITE_ROW) {
        DbModBrowseEntry *next_entries;
        DbModBrowseEntry *entry;
        if (count == capacity) {
            capacity = capacity == 0 ? 32 : capacity * 2;
            next_entries = (DbModBrowseEntry *)realloc(entries, (size_t)capacity * sizeof(*entries));
            if (!next_entries) {
                sqlite3_finalize(stmt);
                db_free_browse_entries(entries, count);
                free(search_like);
                return -1;
            }
            entries = next_entries;
        }

        entry = &entries[count];
        memset(entry, 0, sizeof(*entry));
        entry->id = column_strdup(stmt, 0);
        entry->name = column_strdup(stmt, 1);
        entry->description = column_strdup(stmt, 2);
        entry->authors = column_strdup(stmt, 3);
        entry->tags = column_strdup(stmt, 4);
        entry->screenshot_path = column_strdup(stmt, 5);
        entry->extracted_path = column_strdup(stmt, 6);
        entry->last_played_at = column_strdup(stmt, 7);
        entry->pop_version = sqlite3_column_int(stmt, 8);
        entry->creation_year = sqlite3_column_int(stmt, 9);
        entry->levels_changed = sqlite3_column_int(stmt, 10);
        entry->altered_graphics = sqlite3_column_int(stmt, 11);
        entry->altered_audio = sqlite3_column_int(stmt, 12);
        entry->n_screenshots = sqlite3_column_int(stmt, 13);
        entry->is_downloaded = sqlite3_column_int(stmt, 14);
        entry->play_count = sqlite3_column_int(stmt, 15);
        entry->enjoyment_score = sqlite3_column_double(stmt, 16);
        entry->difficulty_score = sqlite3_column_double(stmt, 17);
        ++count;
    }

    sqlite3_finalize(stmt);
    free(search_like);
    *out_entries = entries;
    *out_count = count;
    return 0;
}

void db_free_browse_entries(DbModBrowseEntry *entries, int count) {
    int i;
    if (!entries) {
        return;
    }
    for (i = 0; i < count; ++i) {
        free(entries[i].id);
        free(entries[i].name);
        free(entries[i].description);
        free(entries[i].authors);
        free(entries[i].tags);
        free(entries[i].screenshot_path);
        free(entries[i].extracted_path);
        free(entries[i].last_played_at);
    }
    free(entries);
}

int db_mark_downloaded(const char *mod_id, int is_downloaded, const char *downloaded_at, const char *extracted_path) {
    sqlite3_stmt *stmt;
    int rc;
    if (!g_db) {
        return -1;
    }
    rc = sqlite3_prepare_v2(g_db, "UPDATE mods SET is_downloaded=?, downloaded_at=?, extracted_path=? WHERE id=?;", -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, is_downloaded);
    if (downloaded_at) {
        bind_text(stmt, 2, downloaded_at);
    } else {
        sqlite3_bind_null(stmt, 2);
    }
    if (extracted_path) {
        bind_text(stmt, 3, extracted_path);
    } else {
        sqlite3_bind_null(stmt, 3);
    }
    bind_text(stmt, 4, mod_id);
    rc = step_done(stmt);
    sqlite3_finalize(stmt);
    return rc;
}

int db_set_screenshot_path(const char *mod_id, int idx, const char *local_path) {
    sqlite3_stmt *stmt;
    int rc;
    if (!g_db) {
        return -1;
    }
    rc = sqlite3_prepare_v2(g_db, "UPDATE screenshots SET local_path=? WHERE mod_id=? AND idx=?;", -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        return -1;
    }
    bind_text(stmt, 1, local_path);
    bind_text(stmt, 2, mod_id);
    sqlite3_bind_int(stmt, 3, idx);
    rc = step_done(stmt);
    sqlite3_finalize(stmt);
    return rc;
}

int db_record_mod_played(const char *mod_id, const char *played_at) {
    sqlite3_stmt *stmt;
    int rc;
    if (!g_db || !mod_id) {
        return -1;
    }
    rc = sqlite3_prepare_v2(g_db,
                            "UPDATE mods SET play_count = play_count + 1, last_played_at = ? WHERE id = ?;",
                            -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        return -1;
    }
    if (played_at) {
        bind_text(stmt, 1, played_at);
    } else {
        sqlite3_bind_null(stmt, 1);
    }
    bind_text(stmt, 2, mod_id);
    rc = step_done(stmt);
    sqlite3_finalize(stmt);
    return rc;
}

#include "database.h"
#include "downloader.h"
#include "ini_manager.h"
#include "saves.h"
#include "scraper.h"
#include "util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int tests_failed = 0;

#define ASSERT_TRUE(expr) \
    do { \
        if (!(expr)) { \
            fprintf(stderr, "Assertion failed: %s (%s:%d)\n", #expr, __FILE__, __LINE__); \
            ++tests_failed; \
            return; \
        } \
    } while (0)

#define ASSERT_STREQ(actual, expected) ASSERT_TRUE((actual) != NULL && strcmp((actual), (expected)) == 0)
#define ASSERT_MAIN(expr) \
    do { \
        if (!(expr)) { \
            fprintf(stderr, "Assertion failed: %s (%s:%d)\n", #expr, __FILE__, __LINE__); \
            return 1; \
        } \
    } while (0)

static char *fixture_path(const char *relative) {
    return util_path_join(SDLPOPMOD_SOURCE_DIR, relative);
}

static void test_xml_parser(void) {
    char *path = fixture_path("tests/fixtures/mods_sample.xml");
    char *xml = util_read_file(path, NULL);
    ModMetadata *mods = NULL;
    int count = 0;

    free(path);
    ASSERT_TRUE(xml != NULL);
    ASSERT_TRUE(scraper_parse_mods_xml(xml, &mods, &count) == 0);
    ASSERT_TRUE(count == 2);
    ASSERT_STREQ(mods[0].id, "0000156");
    ASSERT_STREQ(mods[0].name, "Princess & Persia");
    ASSERT_STREQ(mods[0].description, "Play as a princess! It's fun.");
    ASSERT_TRUE(mods[0].authors_count == 2);
    ASSERT_STREQ(mods[0].authors[1].author_name, "Co Author");
    ASSERT_TRUE(mods[0].tags_count == 2);
    ASSERT_STREQ(mods[0].tags[0].tag_name, "custom-story");
    ASSERT_STREQ(mods[1].id, "0000047");
    ASSERT_TRUE(mods[1].altered_audio == 1);

    mod_metadata_array_free(mods, count);
    free(xml);
}

static void test_archive_path_safety(void) {
    ASSERT_TRUE(downloader_is_safe_archive_path("LEVELS.DAT"));
    ASSERT_TRUE(downloader_is_safe_archive_path("mod/data/LEVELS.DAT"));
    ASSERT_TRUE(!downloader_is_safe_archive_path("../evil.txt"));
    ASSERT_TRUE(!downloader_is_safe_archive_path("mods/../../evil.txt"));
    ASSERT_TRUE(!downloader_is_safe_archive_path("/absolute/path"));
    ASSERT_TRUE(!downloader_is_safe_archive_path("C:/windows"));
    ASSERT_TRUE(!downloader_is_safe_archive_path("dir\\evil.txt"));
}

static void test_ini_roundtrip(void) {
    const char *path = "build/test_runtime/sample.ini";
    IniDoc *doc = spm_ini_create();
    IniDoc *loaded;

    ASSERT_TRUE(doc != NULL);
    spm_ini_set(doc, "general", "mods_folder", "C:/mods-root");
    spm_ini_set(doc, "general", "levelset", "0000156/extracted");
    spm_ini_set(doc, "general", "savefile_location", "saves");
    ASSERT_TRUE(spm_ini_save(doc, path) == 0);
    spm_ini_free(doc);

    loaded = spm_ini_load(path);
    ASSERT_TRUE(loaded != NULL);
    ASSERT_STREQ(spm_ini_get(loaded, "general", "mods_folder"), "C:/mods-root");
    ASSERT_STREQ(spm_ini_get(loaded, "general", "levelset"), "0000156/extracted");
    ASSERT_STREQ(spm_ini_get(loaded, "general", "savefile_location"), "saves");
    spm_ini_set(loaded, "general", "savefile_location", NULL);
    ASSERT_TRUE(spm_ini_save(loaded, path) == 0);
    spm_ini_free(loaded);

    loaded = spm_ini_load(path);
    ASSERT_TRUE(loaded != NULL);
    ASSERT_TRUE(spm_ini_get(loaded, "general", "savefile_location") == NULL);
    spm_ini_free(loaded);
}

static void test_database_upsert(void) {
    const char *data_dir = "build/test_runtime/db";
    char *path = fixture_path("tests/fixtures/mods_sample.xml");
    char *xml = util_read_file(path, NULL);
    ModMetadata *mods = NULL;
    int count = 0;

    free(path);
    ASSERT_TRUE(xml != NULL);
    ASSERT_TRUE(db_open(data_dir) == 0);
    ASSERT_TRUE(db_migrate() == 0);
    ASSERT_TRUE(scraper_parse_mods_xml(xml, &mods, &count) == 0);
    mods[1].pop_version = 2;
    ASSERT_TRUE(db_upsert_mods(mods, count, "2026-03-15T00:00:00Z") == 0);
    ASSERT_TRUE(db_set_setting("active_mod_id", "0000156") == 0);
    {
        char *setting = db_get_setting("active_mod_id");
        ModMetadata mod;
        DbModBrowseEntry *entries = NULL;
        int browse_count = 0;
        DbModQuery query;
        ASSERT_STREQ(setting, "0000156");
        free(setting);
        ASSERT_TRUE(db_get_mod("0000156", &mod) == 0);
        ASSERT_STREQ(mod.name, "Princess & Persia");
        mod_metadata_free(&mod);
        ASSERT_TRUE(db_get_mod("0000047", &mod) != 0);

        memset(&query, 0, sizeof(query));
        query.search = "Princess";
        query.sort = DB_MOD_SORT_NAME;
        ASSERT_TRUE(db_query_mods(&query, &entries, &browse_count) == 0);
        ASSERT_TRUE(browse_count == 1);
        ASSERT_STREQ(entries[0].id, "0000156");
        ASSERT_STREQ(entries[0].authors, "Clive Dent (jeminacek), Co Author");
        db_free_browse_entries(entries, browse_count);
    }
    db_close();

    mod_metadata_array_free(mods, count);
    free(xml);
}

static void test_database_sorting_and_setting_persistence(void) {
    const char *data_dir = "build/test_runtime/sort_db";
    char *path = fixture_path("tests/fixtures/mods_sample.xml");
    char *xml = util_read_file(path, NULL);
    ModMetadata *mods = NULL;
    int count = 0;
    DbModBrowseEntry *entries = NULL;
    int browse_count = 0;
    DbModQuery query;
    char *setting;

    free(path);
    ASSERT_TRUE(xml != NULL);
    ASSERT_TRUE(db_open(data_dir) == 0);
    ASSERT_TRUE(db_migrate() == 0);
    ASSERT_TRUE(scraper_parse_mods_xml(xml, &mods, &count) == 0);
    ASSERT_TRUE(db_upsert_mods(mods, count, "2026-03-15T00:00:00Z") == 0);
    ASSERT_TRUE(db_mark_downloaded("0000156", 2, "2026-03-15T00:00:00Z", "levels/0000156/extracted") == 0);
    ASSERT_TRUE(db_mark_downloaded("0000047", 2, "2026-03-15T00:00:00Z", "levels/0000047/extracted") == 0);
    ASSERT_TRUE(db_record_mod_played("0000156", "2026-03-16T10:00:00Z") == 0);
    ASSERT_TRUE(db_record_mod_played("0000047", "2026-03-16T11:00:00Z") == 0);
    ASSERT_TRUE(db_record_mod_played("0000047", "2026-03-16T12:00:00Z") == 0);
    ASSERT_TRUE(db_set_setting("selected_mod_id", "0000047") == 0);
    db_close();

    ASSERT_TRUE(db_open(data_dir) == 0);
    memset(&query, 0, sizeof(query));
    query.sort = DB_MOD_SORT_PLAY_COUNT;
    ASSERT_TRUE(db_query_mods(&query, &entries, &browse_count) == 0);
    ASSERT_TRUE(browse_count == 2);
    ASSERT_STREQ(entries[0].id, "0000047");
    ASSERT_TRUE(entries[0].play_count == 2);
    ASSERT_TRUE(entries[1].play_count == 1);
    db_free_browse_entries(entries, browse_count);
    entries = NULL;

    memset(&query, 0, sizeof(query));
    query.sort = DB_MOD_SORT_LAST_PLAYED;
    ASSERT_TRUE(db_query_mods(&query, &entries, &browse_count) == 0);
    ASSERT_TRUE(browse_count == 2);
    ASSERT_STREQ(entries[0].id, "0000047");
    ASSERT_STREQ(entries[0].last_played_at, "2026-03-16T12:00:00Z");
    ASSERT_STREQ(entries[1].id, "0000156");
    db_free_browse_entries(entries, browse_count);
    entries = NULL;

    setting = db_get_setting("selected_mod_id");
    ASSERT_STREQ(setting, "0000047");
    free(setting);
    db_close();

    mod_metadata_array_free(mods, count);
    free(xml);
}

static void test_saves_roundtrip(void) {
    const char *data_dir = "build/test_runtime/saves_data";
    const char *game_dir = "build/test_runtime/game";
    const char *ini_path = "build/test_runtime/game/SDLPoP.ini";
    const char *save_content = "original-save";
    const char *mod_save_content = "mod-save";
    char *active_save = util_path_join(game_dir, "PRINCE.SAV");
    char *mod_dir = util_path_join(data_dir, "levels/0000156/saves");
    char *mod_save = util_path_join(mod_dir, "PRINCE.SAV");
    char *orig_dir = util_path_join(data_dir, "levels/original");
    char *orig_save = util_path_join(orig_dir, "PRINCE.SAV");
    IniDoc *doc = spm_ini_create();
    size_t size = 0;
    char *read_back;

    ASSERT_TRUE(doc != NULL);
    ASSERT_TRUE(util_mkdir_p(game_dir) == 0);
    spm_ini_set(doc, "general", "savefile_location", ".");
    ASSERT_TRUE(spm_ini_save(doc, ini_path) == 0);
    spm_ini_free(doc);

    ASSERT_TRUE(util_write_file(active_save, save_content, strlen(save_content)) == 0);
    ASSERT_TRUE(saves_init(data_dir, ini_path) == 0);
    ASSERT_TRUE(saves_backup_original() == 0);
    ASSERT_TRUE(util_file_exists(orig_save));
    ASSERT_TRUE(saves_swap_in("0000156") == 0);
    ASSERT_TRUE(!util_file_exists(mod_save));
    ASSERT_TRUE(util_write_file(active_save, mod_save_content, strlen(mod_save_content)) == 0);
    ASSERT_TRUE(saves_swap_out("0000156") == 0);
    ASSERT_TRUE(util_file_exists(mod_save));
    read_back = util_read_file(active_save, &size);
    ASSERT_TRUE(read_back != NULL);
    ASSERT_TRUE(size == strlen(save_content));
    ASSERT_TRUE(memcmp(read_back, save_content, size) == 0);
    free(read_back);

    free(active_save);
    free(mod_dir);
    free(mod_save);
    free(orig_dir);
    free(orig_save);
}

int main(void) {
    util_remove_tree("build/test_runtime");
    ASSERT_MAIN(util_mkdir_p("build/test_runtime") == 0);

    test_xml_parser();
    test_archive_path_safety();
    test_ini_roundtrip();
    test_database_upsert();
    test_database_sorting_and_setting_persistence();
    test_saves_roundtrip();

    if (tests_failed != 0) {
        return 1;
    }

    printf("All Phase 1 tests passed.\n");
    return 0;
}

#include "generated_sets.h"
#include "gen/popgen.h"
#include "popgen_ini.h"
#include "util.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static char *set_folder(const char *root, const char *id) {
    if (strcmp(id, GENERATED_LEVEL) && strcmp(id, GENERATED_CAMPAIGN)) return NULL;
    char *levels = util_path_join(root, "levels");
    char *folder = levels ? util_path_join(levels, id) : NULL;
    free(levels);
    return folder;
}

int generated_set_exists(const char *root, const char *id) {
    char *folder = set_folder(root, id);
    char *ini = folder ? util_path_join(folder, "extracted/mod.ini") : NULL;
    int exists = ini && util_file_exists(ini);
    free(ini);
    free(folder);
    return exists;
}

int generate_set(const char *root, const char *id, const char *difficulty, char *error, size_t capacity) {
    static uint64_t counter;
    uint64_t seed = ((uint64_t)time(NULL) * 2654435761u + (uint64_t)clock() + ++counter * 40503u) % 1000000000u;
    char *folder = set_folder(root, id);
    char *stage = folder ? util_path_join(folder, "generating") : NULL;
    char *last = folder ? util_path_join(folder, "extracted") : NULL;
    char *backup = folder ? util_path_join(folder, "previous") : NULL;
    char *exe = util_exe_dir();
    char *data = exe ? util_path_join(exe, "data") : NULL;
    int ok = 0;
    snprintf(error, capacity, "Cannot write the generated set.");
    if (!stage || !last || !backup || !data) goto done;

    /* Recover a previous generation interrupted between the two renames. */
    if (!util_file_exists(last) && util_file_exists(backup) && rename(backup, last)) goto done;
    if (util_remove_tree(stage) || util_remove_tree(backup)) goto done;
    int built = !strcmp(id, GENERATED_CAMPAIGN)
        ? popgen_campaign(data, default_ini, stage, seed, 60, error, capacity)
        : popgen_level(data, default_ini, stage, difficulty, seed, error, capacity);
    if (!built) goto done;
    if (rename(last, backup) && errno != ENOENT) goto done;
    if (rename(stage, last)) {
        rename(backup, last);
        goto done;
    }
    util_remove_tree(backup);
    ok = 1;
done:
    if (!ok && stage) util_remove_tree(stage);
    free(data);
    free(exe);
    free(backup);
    free(last);
    free(stage);
    free(folder);
    return ok;
}

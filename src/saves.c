#include "saves.h"
#include "ini_manager.h"
#include "util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *g_levels_dir = NULL;      /* <data_dir>/levels */
static char *g_orig_backup_dir = NULL; /* <data_dir>/levels/original */
static char *g_active_save_dir = NULL;

static const char *g_save_slots[] = {"PRINCE.SAV", "quicksave.bin"};

static int migrate_legacy_original_backup(const char *legacy_dir, const char *new_dir) {
    int i;

    if (!legacy_dir || !new_dir) {
        return -1;
    }
    if (util_mkdir_p(new_dir) != 0) {
        return -1;
    }

    for (i = 0; i < (int)(sizeof(g_save_slots) / sizeof(g_save_slots[0])); ++i) {
        char *legacy_path = util_path_join(legacy_dir, g_save_slots[i]);
        char *new_path = util_path_join(new_dir, g_save_slots[i]);
        int rc = 0;

        if (!legacy_path || !new_path) {
            free(legacy_path);
            free(new_path);
            return -1;
        }
        if (!util_file_exists(new_path) && util_file_exists(legacy_path)) {
            rc = util_copy_file(legacy_path, new_path);
        }
        free(legacy_path);
        free(new_path);
        if (rc != 0) {
            return -1;
        }
    }

    return 0;
}

static char *get_mod_saves_dir(const char *mod_id) {
    char *mod_dir = util_path_join(g_levels_dir, mod_id);
    char *saves_dir;
    if (!mod_dir) return NULL;
    saves_dir = util_path_join(mod_dir, "saves");
    free(mod_dir);
    return saves_dir;
}

static int ensure_initialized(void) {
    return g_levels_dir && g_active_save_dir ? 0 : -1;
}

static int remove_file_if_exists(const char *path) {
    if (!path) {
        return -1;
    }
    if (remove(path) != 0 && util_file_exists(path)) {
        return -1;
    }
    return 0;
}

static int copy_slot(const char *src_dir, const char *dst_dir, const char *slot_name) {
    char *src = util_path_join(src_dir, slot_name);
    char *dst = util_path_join(dst_dir, slot_name);
    int rc = 0;

    if (!src || !dst) {
        free(src);
        free(dst);
        return -1;
    }

    if (util_file_exists(src)) {
        rc = util_copy_file(src, dst);
    } else {
        rc = remove_file_if_exists(dst);
    }

    free(src);
    free(dst);
    return rc;
}

static int backup_slot_for_mod(const char *src_dir, const char *dst_dir,
                               const char *slot_name) {
    char *src = util_path_join(src_dir, slot_name);
    char *dst = util_path_join(dst_dir, slot_name);
    int rc = 0;

    if (!src || !dst) {
        free(src);
        free(dst);
        return -1;
    }

    if (util_file_exists(src)) {
        rc = util_copy_file(src, dst);
    } else {
        rc = remove_file_if_exists(dst);
    }

    free(src);
    free(dst);
    return rc;
}

void saves_close(void) {
    free(g_levels_dir);
    free(g_orig_backup_dir);
    free(g_active_save_dir);
    g_levels_dir = NULL;
    g_orig_backup_dir = NULL;
    g_active_save_dir = NULL;
}

int saves_init(const char *data_dir, const char *ini_path) {
    IniDoc *doc = NULL;
    const char *savefile_location = NULL;
    char *ini_dir = NULL;
    char *legacy_orig_backup_dir = NULL;
    char *save_dir = NULL;

    if (!data_dir || !ini_path) {
        return -1;
    }

    saves_close();

    doc = spm_ini_load(ini_path);
    ini_dir = util_parent_dir(ini_path);
    if (!doc || !ini_dir) {
        spm_ini_free(doc);
        free(ini_dir);
        return -1;
    }

    savefile_location = spm_ini_get(doc, "general", "savefile_location");
    if (savefile_location && *savefile_location) {
        if (util_path_is_absolute(savefile_location)) {
            save_dir = util_strdup(savefile_location);
        } else {
            save_dir = util_path_join(ini_dir, savefile_location);
        }
    } else {
        save_dir = util_strdup(ini_dir);
    }

    g_levels_dir = util_path_join(data_dir, "levels");
    if (g_levels_dir) {
        g_orig_backup_dir = util_path_join(g_levels_dir, "original");
    }
    legacy_orig_backup_dir = util_path_join(data_dir, "_original_saves");
    g_active_save_dir = save_dir;
    save_dir = NULL;

    spm_ini_free(doc);
    free(ini_dir);

    if (!g_levels_dir || !g_orig_backup_dir || !g_active_save_dir || !legacy_orig_backup_dir) {
        free(g_levels_dir);
        free(g_orig_backup_dir);
        free(g_active_save_dir);
        free(legacy_orig_backup_dir);
        g_levels_dir = NULL;
        g_orig_backup_dir = NULL;
        g_active_save_dir = NULL;
        return -1;
    }

    if (util_mkdir_p(g_levels_dir) != 0) {
        free(g_levels_dir);
        free(g_orig_backup_dir);
        free(g_active_save_dir);
        free(legacy_orig_backup_dir);
        g_levels_dir = NULL;
        g_orig_backup_dir = NULL;
        g_active_save_dir = NULL;
        return -1;
    }

    if (migrate_legacy_original_backup(legacy_orig_backup_dir, g_orig_backup_dir) != 0) {
        free(g_levels_dir);
        free(g_orig_backup_dir);
        free(g_active_save_dir);
        free(legacy_orig_backup_dir);
        g_levels_dir = NULL;
        g_orig_backup_dir = NULL;
        g_active_save_dir = NULL;
        return -1;
    }

    free(legacy_orig_backup_dir);
    return 0;
}

int saves_backup_original(void) {
    int i;
    if (ensure_initialized() != 0) {
        return -1;
    }
    if (util_mkdir_p(g_orig_backup_dir) != 0) {
        return -1;
    }
    for (i = 0; i < (int)(sizeof(g_save_slots) / sizeof(g_save_slots[0])); ++i) {
        if (backup_slot_for_mod(g_active_save_dir, g_orig_backup_dir, g_save_slots[i]) != 0) {
            return -1;
        }
    }
    return 0;
}

int saves_swap_in(const char *mod_id) {
    int i;
    char *mod_dir;
    if (ensure_initialized() != 0 || !mod_id) {
        return -1;
    }
    if (saves_backup_original() != 0) {
        return -1;
    }
    mod_dir = get_mod_saves_dir(mod_id);
    if (!mod_dir) {
        return -1;
    }
    if (util_mkdir_p(mod_dir) != 0) {
        free(mod_dir);
        return -1;
    }
    for (i = 0; i < (int)(sizeof(g_save_slots) / sizeof(g_save_slots[0])); ++i) {
        if (copy_slot(mod_dir, g_active_save_dir, g_save_slots[i]) != 0) {
            free(mod_dir);
            return -1;
        }
    }
    free(mod_dir);
    return 0;
}

int saves_restore_original(void) {
    int i;
    if (ensure_initialized() != 0) {
        return -1;
    }
    for (i = 0; i < (int)(sizeof(g_save_slots) / sizeof(g_save_slots[0])); ++i) {
        if (copy_slot(g_orig_backup_dir, g_active_save_dir, g_save_slots[i]) != 0) {
            return -1;
        }
    }
    return 0;
}

int saves_swap_out(const char *mod_id) {
    int i;
    char *mod_dir;
    if (ensure_initialized() != 0 || !mod_id) {
        return -1;
    }
    mod_dir = get_mod_saves_dir(mod_id);
    if (!mod_dir) {
        return -1;
    }
    if (util_mkdir_p(mod_dir) != 0) {
        free(mod_dir);
        return -1;
    }
    for (i = 0; i < (int)(sizeof(g_save_slots) / sizeof(g_save_slots[0])); ++i) {
        if (backup_slot_for_mod(g_active_save_dir, mod_dir, g_save_slots[i]) != 0) {
            free(mod_dir);
            return -1;
        }
    }
    free(mod_dir);
    return saves_restore_original();
}

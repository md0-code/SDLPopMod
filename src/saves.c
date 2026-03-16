#include "saves.h"
#include "ini_manager.h"
#include "util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static char *g_saves_root = NULL;
static char *g_active_save_dir = NULL;

static const char *g_save_slots[] = {"PRINCE.SAV", "quicksave.bin"};

static int ensure_initialized(void) {
    return g_saves_root && g_active_save_dir ? 0 : -1;
}

static int remove_file_if_exists(const char *path) {
    if (!path) {
        return -1;
    }
    if (unlink(path) != 0 && access(path, F_OK) == 0) {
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

int saves_init(const char *data_dir, const char *ini_path) {
    IniDoc *doc = NULL;
    const char *savefile_location = NULL;
    char *ini_dir = NULL;
    char *save_dir = NULL;

    if (!data_dir || !ini_path) {
        return -1;
    }

    free(g_saves_root);
    free(g_active_save_dir);
    g_saves_root = NULL;
    g_active_save_dir = NULL;

    doc = spm_ini_load(ini_path);
    ini_dir = util_parent_dir(ini_path);
    if (!doc || !ini_dir) {
        spm_ini_free(doc);
        free(ini_dir);
        return -1;
    }

    savefile_location = spm_ini_get(doc, "general", "savefile_location");
    if (savefile_location && *savefile_location) {
        if (savefile_location[0] == '/') {
            save_dir = util_strdup(savefile_location);
        } else {
            save_dir = util_path_join(ini_dir, savefile_location);
        }
    } else {
        save_dir = util_strdup(ini_dir);
    }

    g_saves_root = util_path_join(data_dir, "saves");
    g_active_save_dir = save_dir;
    save_dir = NULL;

    spm_ini_free(doc);
    free(ini_dir);

    if (!g_saves_root || !g_active_save_dir) {
        free(g_saves_root);
        free(g_active_save_dir);
        g_saves_root = NULL;
        g_active_save_dir = NULL;
        return -1;
    }

    return util_mkdir_p(g_saves_root);
}

int saves_backup_original(void) {
    int i;
    char *original_dir;
    if (ensure_initialized() != 0) {
        return -1;
    }
    original_dir = util_path_join(g_saves_root, "_original");
    if (!original_dir) {
        return -1;
    }
    if (util_mkdir_p(original_dir) != 0) {
        free(original_dir);
        return -1;
    }
    for (i = 0; i < (int)(sizeof(g_save_slots) / sizeof(g_save_slots[0])); ++i) {
        if (copy_slot(g_active_save_dir, original_dir, g_save_slots[i]) != 0) {
            free(original_dir);
            return -1;
        }
    }
    free(original_dir);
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
    mod_dir = util_path_join(g_saves_root, mod_id);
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
    char *original_dir;
    if (ensure_initialized() != 0) {
        return -1;
    }
    original_dir = util_path_join(g_saves_root, "_original");
    if (!original_dir) {
        return -1;
    }
    for (i = 0; i < (int)(sizeof(g_save_slots) / sizeof(g_save_slots[0])); ++i) {
        if (copy_slot(original_dir, g_active_save_dir, g_save_slots[i]) != 0) {
            free(original_dir);
            return -1;
        }
    }
    free(original_dir);
    return 0;
}

int saves_swap_out(const char *mod_id) {
    int i;
    char *mod_dir;
    if (ensure_initialized() != 0 || !mod_id) {
        return -1;
    }
    mod_dir = util_path_join(g_saves_root, mod_id);
    if (!mod_dir) {
        return -1;
    }
    if (util_mkdir_p(mod_dir) != 0) {
        free(mod_dir);
        return -1;
    }
    for (i = 0; i < (int)(sizeof(g_save_slots) / sizeof(g_save_slots[0])); ++i) {
        if (copy_slot(g_active_save_dir, mod_dir, g_save_slots[i]) != 0) {
            free(mod_dir);
            return -1;
        }
    }
    free(mod_dir);
    return saves_restore_original();
}

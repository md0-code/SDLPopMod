#include "ini_manager.h"
#include "util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#endif

typedef struct {
    char *section;
    char *key;
    char *value;
} IniEntry;

struct IniDoc {
    IniEntry *entries;
    int count;
    int capacity;
};

static int ini_reserve(IniDoc *doc, int count) {
    IniEntry *entries;
    int capacity;

    if (doc->capacity >= count) {
        return 0;
    }

    capacity = doc->capacity == 0 ? 16 : doc->capacity * 2;
    while (capacity < count) {
        capacity *= 2;
    }

    entries = (IniEntry *)realloc(doc->entries, (size_t)capacity * sizeof(*entries));
    if (!entries) {
        return -1;
    }

    doc->entries = entries;
    doc->capacity = capacity;
    return 0;
}

IniDoc *spm_ini_create(void) {
    return (IniDoc *)calloc(1, sizeof(IniDoc));
}

static IniEntry *ini_find_entry(IniDoc *doc, const char *section, const char *key) {
    int i;
    if (!doc || !section || !key) {
        return NULL;
    }

    for (i = 0; i < doc->count; ++i) {
        if (strcmp(doc->entries[i].section, section) == 0 &&
            strcmp(doc->entries[i].key, key) == 0) {
            return &doc->entries[i];
        }
    }
    return NULL;
}

IniDoc *spm_ini_load(const char *path) {
    char *content;
    char *cursor;
    IniDoc *doc;
    char *current_section;

    content = util_read_file(path, NULL);
    if (!content) {
        return spm_ini_create();
    }

    doc = spm_ini_create();
    current_section = util_strdup("");
    if (!doc || !current_section) {
        free(content);
        spm_ini_free(doc);
        free(current_section);
        return NULL;
    }

    cursor = content;
    while (*cursor) {
        char *line = cursor;
        char *newline = strchr(cursor, '\n');
        char *trimmed;

        if (newline) {
            *newline = '\0';
            cursor = newline + 1;
        } else {
            cursor += strlen(cursor);
        }

        if (line[0] && line[strlen(line) - 1] == '\r') {
            line[strlen(line) - 1] = '\0';
        }

        trimmed = util_trim(line);
        if (*trimmed == '\0' || *trimmed == ';' || *trimmed == '#') {
            continue;
        }

        if (*trimmed == '[') {
            char *end = strchr(trimmed, ']');
            if (!end) {
                continue;
            }
            *end = '\0';
            free(current_section);
            current_section = util_strdup(trimmed + 1);
            if (!current_section) {
                free(content);
                spm_ini_free(doc);
                return NULL;
            }
            continue;
        }

        {
            char *eq = strchr(trimmed, '=');
            if (!eq) {
                continue;
            }
            *eq = '\0';
            spm_ini_set(doc, util_trim(current_section), util_trim(trimmed), util_trim(eq + 1));
        }
    }

    free(current_section);
    free(content);
    return doc;
}

const char *spm_ini_get(IniDoc *doc, const char *section, const char *key) {
    IniEntry *entry = ini_find_entry(doc, section, key);
    return entry ? entry->value : NULL;
}

void spm_ini_set(IniDoc *doc, const char *section, const char *key, const char *value) {
    IniEntry *entry;

    if (!doc || !section || !key) {
        return;
    }

    entry = ini_find_entry(doc, section, key);
    if (entry) {
        if (!value) {
            free(entry->section);
            free(entry->key);
            free(entry->value);
            memmove(entry, entry + 1, (size_t)(&doc->entries[doc->count] - (entry + 1)) * sizeof(*entry));
            --doc->count;
            return;
        }
        free(entry->value);
        entry->value = util_strdup(value);
        return;
    }

    if (!value || ini_reserve(doc, doc->count + 1) != 0) {
        return;
    }

    entry = &doc->entries[doc->count++];
    entry->section = util_strdup(section);
    entry->key = util_strdup(key);
    entry->value = util_strdup(value);
}

int spm_ini_save(IniDoc *doc, const char *path) {
    FILE *fp;
    int i;
    char *tmp_path;
    char *parent;
    char *current_section = NULL;
    int result = -1;

    if (!doc || !path) {
        return -1;
    }

    tmp_path = (char *)malloc(strlen(path) + 5);
    if (!tmp_path) {
        return -1;
    }
    sprintf(tmp_path, "%s.tmp", path);

    parent = util_parent_dir(path);
    if (!parent || util_mkdir_p(parent) != 0) {
        free(tmp_path);
        free(parent);
        return -1;
    }
    free(parent);

    fp = fopen(tmp_path, "wb");
    if (!fp) {
        free(tmp_path);
        return -1;
    }

    for (i = 0; i < doc->count; ++i) {
        IniEntry *entry = &doc->entries[i];
        if (!current_section || strcmp(current_section, entry->section) != 0) {
            if (i > 0 && fputc('\n', fp) == EOF) {
                goto cleanup;
            }
            if (fprintf(fp, "[%s]\n", entry->section) < 0) {
                goto cleanup;
            }
            free(current_section);
            current_section = util_strdup(entry->section);
            if (!current_section) {
                goto cleanup;
            }
        }
        if (fprintf(fp, "%s = %s\n", entry->key, entry->value) < 0) {
            goto cleanup;
        }
    }

    if (fclose(fp) != 0) {
        fp = NULL;
        goto cleanup;
    }
    fp = NULL;

    #ifdef _WIN32
    if (!MoveFileExA(tmp_path, path, MOVEFILE_REPLACE_EXISTING)) {
        goto cleanup;
    }
    #else
    if (rename(tmp_path, path) != 0) {
        goto cleanup;
    }
    #endif

    result = 0;

cleanup:
    if (fp) {
        fclose(fp);
    }
    if (result != 0) {
        remove(tmp_path);
    }
    free(current_section);
    free(tmp_path);
    return result;
}

void spm_ini_free(IniDoc *doc) {
    int i;
    if (!doc) {
        return;
    }
    for (i = 0; i < doc->count; ++i) {
        free(doc->entries[i].section);
        free(doc->entries[i].key);
        free(doc->entries[i].value);
    }
    free(doc->entries);
    free(doc);
}

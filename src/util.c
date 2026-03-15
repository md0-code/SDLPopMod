#include "util.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

char *util_strdup(const char *value) {
    size_t len;
    char *copy;

    if (!value) {
        return NULL;
    }

    len = strlen(value);
    copy = (char *)malloc(len + 1);
    if (!copy) {
        return NULL;
    }

    memcpy(copy, value, len + 1);
    return copy;
}

char *util_strndup(const char *value, size_t n) {
    char *copy;

    copy = (char *)malloc(n + 1);
    if (!copy) {
        return NULL;
    }

    memcpy(copy, value, n);
    copy[n] = '\0';
    return copy;
}

char *util_path_join(const char *left, const char *right) {
    size_t left_len;
    size_t right_len;
    int need_sep;
    char *joined;

    if (!left) {
        return util_strdup(right);
    }
    if (!right) {
        return util_strdup(left);
    }

    left_len = strlen(left);
    right_len = strlen(right);
    need_sep = left_len > 0 && left[left_len - 1] != '/';
    joined = (char *)malloc(left_len + right_len + (size_t)need_sep + 1);
    if (!joined) {
        return NULL;
    }

    memcpy(joined, left, left_len);
    if (need_sep) {
        joined[left_len++] = '/';
    }
    memcpy(joined + left_len, right, right_len);
    joined[left_len + right_len] = '\0';
    return joined;
}

char *util_parent_dir(const char *path) {
    const char *slash;
    if (!path) {
        return NULL;
    }
    slash = strrchr(path, '/');
    if (!slash) {
        return util_strdup(".");
    }
    if (slash == path) {
        return util_strdup("/");
    }
    return util_strndup(path, (size_t)(slash - path));
}

int util_mkdir_p(const char *path) {
    char *copy;
    char *cursor;

    if (!path || !*path) {
        return -1;
    }

    copy = util_strdup(path);
    if (!copy) {
        return -1;
    }

    for (cursor = copy + 1; *cursor; ++cursor) {
        if (*cursor == '/') {
            *cursor = '\0';
            if (mkdir(copy, 0755) != 0 && errno != EEXIST) {
                free(copy);
                return -1;
            }
            *cursor = '/';
        }
    }

    if (mkdir(copy, 0755) != 0 && errno != EEXIST) {
        free(copy);
        return -1;
    }

    free(copy);
    return 0;
}

int util_file_exists(const char *path) {
    struct stat st;
    return path && stat(path, &st) == 0;
}

long long util_file_size(const char *path) {
    struct stat st;
    if (!path || stat(path, &st) != 0) {
        return -1;
    }
    return (long long)st.st_size;
}

char *util_read_file(const char *path, size_t *size_out) {
    FILE *fp;
    long size;
    size_t read_size;
    char *buffer;

    if (size_out) {
        *size_out = 0;
    }

    fp = fopen(path, "rb");
    if (!fp) {
        return NULL;
    }

    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        return NULL;
    }
    size = ftell(fp);
    if (size < 0) {
        fclose(fp);
        return NULL;
    }
    rewind(fp);

    buffer = (char *)malloc((size_t)size + 1);
    if (!buffer) {
        fclose(fp);
        return NULL;
    }

    read_size = fread(buffer, 1, (size_t)size, fp);
    fclose(fp);
    if (read_size != (size_t)size) {
        free(buffer);
        return NULL;
    }

    buffer[size] = '\0';
    if (size_out) {
        *size_out = (size_t)size;
    }
    return buffer;
}

int util_write_file(const char *path, const char *data, size_t size) {
    FILE *fp;
    char *parent;
    size_t written;

    parent = util_parent_dir(path);
    if (!parent) {
        return -1;
    }
    if (util_mkdir_p(parent) != 0) {
        free(parent);
        return -1;
    }
    free(parent);

    fp = fopen(path, "wb");
    if (!fp) {
        return -1;
    }

    written = fwrite(data, 1, size, fp);
    if (fclose(fp) != 0 || written != size) {
        return -1;
    }
    return 0;
}

char *util_trim(char *value) {
    char *end;
    if (!value) {
        return NULL;
    }
    while (*value && isspace((unsigned char)*value)) {
        ++value;
    }
    end = value + strlen(value);
    while (end > value && isspace((unsigned char)end[-1])) {
        --end;
    }
    *end = '\0';
    return value;
}

char *util_iso8601_now(void) {
    time_t now;
    struct tm tm_now;
    char buffer[32];

    now = time(NULL);
    if (!gmtime_r(&now, &tm_now)) {
        return NULL;
    }

    if (strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%SZ", &tm_now) == 0) {
        return NULL;
    }
    return util_strdup(buffer);
}

char *util_resolve_data_dir(const char *override_dir) {
    const char *env_dir;
    const char *xdg;
    const char *home;
    char *path;

    if (override_dir && *override_dir) {
        return util_strdup(override_dir);
    }

    env_dir = getenv("SDLPOPMOD_DATA");
    if (env_dir && *env_dir) {
        return util_strdup(env_dir);
    }

    if (util_file_exists("sdlpopmod_data")) {
        return util_strdup("sdlpopmod_data");
    }

    xdg = getenv("XDG_DATA_HOME");
    if (xdg && *xdg) {
        return util_path_join(xdg, "sdlpop-sdlpopmod");
    }

    home = getenv("HOME");
    if (home && *home) {
        path = util_path_join(home, ".local/share");
        if (!path) {
            return NULL;
        }
        env_dir = path;
        path = util_path_join(env_dir, "sdlpop-sdlpopmod");
        free((void *)env_dir);
        return path;
    }

    return util_strdup("sdlpopmod_data");
}

int util_copy_file(const char *src, const char *dst) {
    FILE *in;
    FILE *out;
    char *parent;
    char buffer[8192];
    size_t nread;

    in = fopen(src, "rb");
    if (!in) {
        return -1;
    }

    parent = util_parent_dir(dst);
    if (!parent) {
        fclose(in);
        return -1;
    }
    if (util_mkdir_p(parent) != 0) {
        free(parent);
        fclose(in);
        return -1;
    }
    free(parent);

    out = fopen(dst, "wb");
    if (!out) {
        fclose(in);
        return -1;
    }

    while ((nread = fread(buffer, 1, sizeof(buffer), in)) > 0) {
        if (fwrite(buffer, 1, nread, out) != nread) {
            fclose(in);
            fclose(out);
            return -1;
        }
    }

    if (fclose(in) != 0 || fclose(out) != 0) {
        return -1;
    }
    return 0;
}

static int remove_tree_recursive(const char *path) {
    DIR *dir;
    struct dirent *entry;
    struct stat st;
    char *child_path;

    if (lstat(path, &st) != 0) {
        return errno == ENOENT ? 0 : -1;
    }

    if (!S_ISDIR(st.st_mode)) {
        return unlink(path);
    }

    dir = opendir(path);
    if (!dir) {
        return -1;
    }

    while ((entry = readdir(dir)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        child_path = util_path_join(path, entry->d_name);
        if (!child_path) {
            closedir(dir);
            return -1;
        }
        if (remove_tree_recursive(child_path) != 0) {
            free(child_path);
            closedir(dir);
            return -1;
        }
        free(child_path);
    }

    closedir(dir);
    return rmdir(path);
}

int util_remove_tree(const char *path) {
    return remove_tree_recursive(path);
}

int util_move_children_up_if_single_root(const char *dir) {
    DIR *root;
    struct dirent *entry;
    char *single_name = NULL;
    char *single_path = NULL;
    DIR *subdir = NULL;
    struct dirent *subentry;
    char *src = NULL;
    char *dst = NULL;
    int item_count = 0;
    int result = -1;

    root = opendir(dir);
    if (!root) {
        return -1;
    }

    while ((entry = readdir(root)) != NULL) {
        struct stat st;
        char *entry_path;

        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        ++item_count;
        if (item_count > 1) {
            closedir(root);
            return 0;
        }
        single_name = util_strdup(entry->d_name);
        entry_path = util_path_join(dir, entry->d_name);
        if (!single_name || !entry_path) {
            free(single_name);
            free(entry_path);
            closedir(root);
            return -1;
        }
        if (stat(entry_path, &st) != 0 || !S_ISDIR(st.st_mode)) {
            free(single_name);
            free(entry_path);
            closedir(root);
            return 0;
        }
        single_path = entry_path;
    }
    closedir(root);

    if (item_count != 1 || !single_name || !single_path) {
        free(single_name);
        free(single_path);
        return 0;
    }

    subdir = opendir(single_path);
    if (!subdir) {
        free(single_name);
        free(single_path);
        return -1;
    }

    while ((subentry = readdir(subdir)) != NULL) {
        if (strcmp(subentry->d_name, ".") == 0 || strcmp(subentry->d_name, "..") == 0) {
            continue;
        }
        src = util_path_join(single_path, subentry->d_name);
        dst = util_path_join(dir, subentry->d_name);
        if (!src || !dst || rename(src, dst) != 0) {
            free(src);
            free(dst);
            goto cleanup;
        }
        free(src);
        free(dst);
        src = NULL;
        dst = NULL;
    }

    if (rmdir(single_path) != 0) {
        goto cleanup;
    }

    result = 0;

cleanup:
    if (subdir) {
        closedir(subdir);
    }
    free(single_name);
    free(single_path);
    free(src);
    free(dst);
    return result;
}

char *util_shell_quote(const char *value) {
    size_t len = 2;
    size_t i;
    size_t j = 0;
    char *quoted;

    if (!value) {
        return NULL;
    }

    for (i = 0; value[i] != '\0'; ++i) {
        len += value[i] == '\'' ? 4 : 1;
    }

    quoted = (char *)malloc(len + 1);
    if (!quoted) {
        return NULL;
    }

    quoted[j++] = '\'';
    for (i = 0; value[i] != '\0'; ++i) {
        if (value[i] == '\'') {
            quoted[j++] = '\'';
            quoted[j++] = '\\';
            quoted[j++] = '\'';
            quoted[j++] = '\'';
        } else {
            quoted[j++] = value[i];
        }
    }
    quoted[j++] = '\'';
    quoted[j] = '\0';
    return quoted;
}

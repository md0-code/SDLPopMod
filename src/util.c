#include "util.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>

#ifdef _WIN32
#include <direct.h>
#include <windows.h>
#define SPM_MKDIR(path) _mkdir(path)
#else
#include <dirent.h>
#include <unistd.h>
#define SPM_MKDIR(path) mkdir(path, 0755)
#endif

static int util_is_path_sep(char ch) {
    return ch == '/' || ch == '\\';
}

static size_t util_root_prefix_len(const char *path) {
    if (!path || !*path) {
        return 0;
    }
    if (isalpha((unsigned char)path[0]) && path[1] == ':') {
        if (util_is_path_sep(path[2])) {
            return 3;
        }
        return 2;
    }
    if (util_is_path_sep(path[0])) {
        return 1;
    }
    return 0;
}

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

char *util_strtok_next(char *value, const char *delimiters, char **context) {
#ifdef _WIN32
    return strtok_s(value, delimiters, context);
#else
    return strtok_r(value, delimiters, context);
#endif
}

int util_path_is_absolute(const char *path) {
    return util_root_prefix_len(path) != 0;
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
    if (util_path_is_absolute(right)) {
        return util_strdup(right);
    }

    left_len = strlen(left);
    right_len = strlen(right);
    need_sep = left_len > 0 && !util_is_path_sep(left[left_len - 1]);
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
    const char *slash = NULL;
    const char *candidate;
    size_t root_len;
    if (!path) {
        return NULL;
    }
    root_len = util_root_prefix_len(path);
    candidate = strrchr(path, '/');
    if (candidate) {
        slash = candidate;
    }
    candidate = strrchr(path, '\\');
    if (candidate && (!slash || candidate > slash)) {
        slash = candidate;
    }
    if (!slash) {
        return util_strdup(".");
    }
    if ((size_t)(slash - path) < root_len) {
        return util_strndup(path, root_len);
    }
    if (slash == path) {
        return util_strdup("/");
    }
    return util_strndup(path, (size_t)(slash - path));
}

int util_mkdir_p(const char *path) {
    char *copy;
    char *cursor;
    size_t root_len;

    if (!path || !*path) {
        return -1;
    }

    copy = util_strdup(path);
    if (!copy) {
        return -1;
    }

    root_len = util_root_prefix_len(copy);

    for (cursor = copy + (root_len > 0 ? root_len : 1); *cursor; ++cursor) {
        if (util_is_path_sep(*cursor)) {
            *cursor = '\0';
            if (*copy != '\0' && SPM_MKDIR(copy) != 0 && errno != EEXIST) {
                free(copy);
                return -1;
            }
            *cursor = '/';
        }
    }

    if (SPM_MKDIR(copy) != 0 && errno != EEXIST) {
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
#ifdef _WIN32
    if (gmtime_s(&tm_now, &now) != 0) {
        return NULL;
    }
#else
    if (!gmtime_r(&now, &tm_now)) {
        return NULL;
    }
#endif

    if (strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%SZ", &tm_now) == 0) {
        return NULL;
    }
    return util_strdup(buffer);
}

time_t util_timegm_utc(const struct tm *utc_tm) {
    int year;
    int month;
    int day;
    long long adjusted_year;
    int era;
    unsigned int year_of_era;
    unsigned int day_of_year;
    unsigned int day_of_era;
    long long days_since_epoch;
    long long seconds_since_epoch;

    if (!utc_tm) {
        return (time_t)-1;
    }

    year = utc_tm->tm_year + 1900;
    month = utc_tm->tm_mon + 1;
    day = utc_tm->tm_mday;

    if (month < 1 || month > 12 || day < 1 || day > 31 ||
        utc_tm->tm_hour < 0 || utc_tm->tm_hour > 23 ||
        utc_tm->tm_min < 0 || utc_tm->tm_min > 59 ||
        utc_tm->tm_sec < 0 || utc_tm->tm_sec > 60) {
        return (time_t)-1;
    }

    adjusted_year = year - (month <= 2 ? 1 : 0);
    era = (adjusted_year >= 0 ? adjusted_year : adjusted_year - 399) / 400;
    year_of_era = (unsigned int)(adjusted_year - era * 400);
    day_of_year = (unsigned int)((153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1);
    day_of_era = year_of_era * 365 + year_of_era / 4 - year_of_era / 100 + day_of_year;
    days_since_epoch = (long long)era * 146097 + (long long)day_of_era - 719468;
    seconds_since_epoch = days_since_epoch * 86400LL +
        (long long)utc_tm->tm_hour * 3600LL +
        (long long)utc_tm->tm_min * 60LL +
        (long long)utc_tm->tm_sec;

    return (time_t)seconds_since_epoch;
}

char *util_exe_dir(void) {
#ifdef _WIN32
    char buf[MAX_PATH];
    DWORD len = GetModuleFileNameA(NULL, buf, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) {
        return NULL;
    }
    return util_parent_dir(buf);
#else
    char buf[4096];
    ssize_t len = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (len <= 0) {
        return NULL;
    }
    buf[len] = '\0';
    return util_parent_dir(buf);
#endif
}

char *util_resolve_data_dir(const char *override_dir) {
    const char *env_dir;
    char *exe_dir;

    if (override_dir && *override_dir) {
        return util_strdup(override_dir);
    }

    env_dir = getenv("SDLPOPMOD_DATA");
    if (env_dir && *env_dir) {
        return util_strdup(env_dir);
    }

    /* Portable: default to the directory containing the executable so that
     * the entire installation can be moved as a self-contained folder. */
    exe_dir = util_exe_dir();
    if (exe_dir) {
        return exe_dir;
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

    int failed = ferror(in);
    if (fclose(in) != 0) failed = 1;
    if (fclose(out) != 0) failed = 1;
    return failed ? -1 : 0;
}

static int remove_tree_recursive(const char *path) {
#ifdef _WIN32
    DWORD attrs;
    HANDLE find_handle;
    WIN32_FIND_DATAA find_data;
    char *pattern;

    attrs = GetFileAttributesA(path);
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        DWORD last_error = GetLastError();
        return (last_error == ERROR_FILE_NOT_FOUND || last_error == ERROR_PATH_NOT_FOUND) ? 0 : -1;
    }

    if ((attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
        if ((attrs & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            return RemoveDirectoryA(path) ? 0 : -1;
        }
        return DeleteFileA(path) ? 0 : -1;
    }

    if ((attrs & FILE_ATTRIBUTE_DIRECTORY) == 0) {
        return DeleteFileA(path) ? 0 : -1;
    }

    pattern = util_path_join(path, "*");
    if (!pattern) {
        return -1;
    }

    find_handle = FindFirstFileA(pattern, &find_data);
    free(pattern);
    if (find_handle == INVALID_HANDLE_VALUE) {
        DWORD last_error = GetLastError();
        if (last_error == ERROR_FILE_NOT_FOUND) {
            return RemoveDirectoryA(path) ? 0 : -1;
        }
        return -1;
    }

    do {
        char *child_path;

        if (strcmp(find_data.cFileName, ".") == 0 || strcmp(find_data.cFileName, "..") == 0) {
            continue;
        }

        child_path = util_path_join(path, find_data.cFileName);
        if (!child_path) {
            FindClose(find_handle);
            return -1;
        }
        if (remove_tree_recursive(child_path) != 0) {
            free(child_path);
            FindClose(find_handle);
            return -1;
        }
        free(child_path);
    } while (FindNextFileA(find_handle, &find_data) != 0);

    FindClose(find_handle);
    return RemoveDirectoryA(path) ? 0 : -1;
#else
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
#endif
}

int util_remove_tree(const char *path) {
    return remove_tree_recursive(path);
}

/* 1 when the folder held a single folder and its contents moved up, 0 when there was nothing to do. The single folder
 * is renamed first, so a child of the same name (set/set/...) does not collide with it. */
static int move_children_up_once(const char *dir) {
#ifdef _WIN32
    HANDLE root;
    WIN32_FIND_DATAA entry;
    char *root_pattern = NULL;
    char *single_name = NULL;
    char *single_path = NULL;
    char *sub_pattern = NULL;
    HANDLE subdir = INVALID_HANDLE_VALUE;
    WIN32_FIND_DATAA subentry;
    char *src = NULL;
    char *dst = NULL;
    int item_count = 0;
    int result = -1;
    DWORD attrs;

    root_pattern = util_path_join(dir, "*");
    if (!root_pattern) {
        return -1;
    }

    root = FindFirstFileA(root_pattern, &entry);
    free(root_pattern);
    if (root == INVALID_HANDLE_VALUE) {
        return -1;
    }

    do {
        if (strcmp(entry.cFileName, ".") == 0 || strcmp(entry.cFileName, "..") == 0) {
            continue;
        }
        ++item_count;
        if (item_count > 1) {
            FindClose(root);
            return 0;
        }
        single_name = util_strdup(entry.cFileName);
        if (!single_name) {
            FindClose(root);
            return -1;
        }
        single_path = util_path_join(dir, entry.cFileName);
        if (!single_path) {
            free(single_name);
            FindClose(root);
            return -1;
        }
        attrs = GetFileAttributesA(single_path);
        if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0 || (attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
            free(single_name);
            free(single_path);
            FindClose(root);
            return 0;
        }
    } while (FindNextFileA(root, &entry) != 0);
    FindClose(root);

    if (item_count != 1 || !single_name || !single_path) {
        free(single_name);
        free(single_path);
        return 0;
    }
    {
        char *staging = util_path_join(dir, ".sdlpopmod-unwrap");
        if (!staging || MoveFileExA(single_path, staging, 0) == 0) {
            free(staging);
            goto cleanup;
        }
        free(single_path);
        single_path = staging;
    }

    sub_pattern = util_path_join(single_path, "*");
    if (!sub_pattern) {
        goto cleanup;
    }

    subdir = FindFirstFileA(sub_pattern, &subentry);
    free(sub_pattern);
    sub_pattern = NULL;
    if (subdir == INVALID_HANDLE_VALUE) {
        goto cleanup;
    }

    do {
        if (strcmp(subentry.cFileName, ".") == 0 || strcmp(subentry.cFileName, "..") == 0) {
            continue;
        }
        src = util_path_join(single_path, subentry.cFileName);
        dst = util_path_join(dir, subentry.cFileName);
        if (!src || !dst || MoveFileExA(src, dst, MOVEFILE_REPLACE_EXISTING) == 0) {
            goto cleanup;
        }
        free(src);
        free(dst);
        src = NULL;
        dst = NULL;
    } while (FindNextFileA(subdir, &subentry) != 0);

    if (!RemoveDirectoryA(single_path)) {
        goto cleanup;
    }

    result = 1;

cleanup:
    if (subdir != INVALID_HANDLE_VALUE) {
        FindClose(subdir);
    }
    free(single_name);
    free(single_path);
    free(sub_pattern);
    free(src);
    free(dst);
    return result;
#else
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
    {
        char *staging = util_path_join(dir, ".sdlpopmod-unwrap");
        if (!staging || rename(single_path, staging) != 0) {
            free(staging);
            free(single_name);
            free(single_path);
            return -1;
        }
        free(single_path);
        single_path = staging;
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

    result = 1;

cleanup:
    if (subdir) {
        closedir(subdir);
    }
    free(single_name);
    free(single_path);
    free(src);
    free(dst);
    return result;
#endif
}

/* Archives often wrap the set in one or more folders (set/ or set/set/): unwrap them all. */
int util_move_children_up_if_single_root(const char *dir) {
    int result, depth = 0;
    while ((result = move_children_up_once(dir)) == 1 && ++depth < 8) {}
    return result < 0 ? -1 : 0;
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

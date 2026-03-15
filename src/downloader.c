#include "downloader.h"
#include "sdlpopmod.h"
#include "util.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static int parse_zipinfo_summary(const char *zip_path, int *file_count, long long *total_size) {
    char command[2048];
    char *quoted_path;
    FILE *pipe;
    char line[4096];

    *file_count = 0;
    *total_size = 0;

    quoted_path = util_shell_quote(zip_path);
    if (!quoted_path) {
        return -1;
    }
    snprintf(command, sizeof(command), "zipinfo -t %s", quoted_path);
    free(quoted_path);
    pipe = popen(command, "r");
    if (!pipe) {
        return -1;
    }

    while (fgets(line, sizeof(line), pipe) != NULL) {
        long long bytes = 0;
        int files = 0;
        if (sscanf(line, "%d files, %lld bytes uncompressed", &files, &bytes) == 2) {
            *file_count = files;
            *total_size = bytes;
        }
    }

    return pclose(pipe) == 0 ? 0 : -1;
}

int downloader_is_safe_archive_path(const char *path) {
    char *copy;
    char *segment;
    char *saveptr = NULL;

    if (!path || !*path) {
        return 0;
    }
    if (path[0] == '/' || strstr(path, "../") || strstr(path, "..\\") || strcmp(path, "..") == 0) {
        return 0;
    }
    if (strchr(path, '\\')) {
        return 0;
    }

    copy = util_strdup(path);
    if (!copy) {
        return 0;
    }
    for (segment = strtok_r(copy, "/", &saveptr); segment; segment = strtok_r(NULL, "/", &saveptr)) {
        if (strcmp(segment, ".") == 0 || strcmp(segment, "..") == 0 || strchr(segment, ':')) {
            free(copy);
            return 0;
        }
    }
    free(copy);
    return 1;
}

static int validate_archive_listing(const char *zip_path) {
    char command[2048];
    char *quoted_path;
    FILE *pipe;
    char line[4096];
    int file_count = 0;
    long long total_size = 0;

    if (parse_zipinfo_summary(zip_path, &file_count, &total_size) != 0) {
        return -1;
    }
    if (file_count > SDLPOPMOD_MAX_ARCHIVE_FILES || total_size > SDLPOPMOD_MAX_ARCHIVE_TOTAL_UNCOMPRESSED) {
        return -1;
    }

    quoted_path = util_shell_quote(zip_path);
    if (!quoted_path) {
        return -1;
    }
    snprintf(command, sizeof(command), "zipinfo -1 %s", quoted_path);
    free(quoted_path);
    pipe = popen(command, "r");
    if (!pipe) {
        return -1;
    }

    while (fgets(line, sizeof(line), pipe) != NULL) {
        char *trimmed = util_trim(line);
        size_t len = strlen(trimmed);
        if (len > 0 && trimmed[len - 1] == '/') {
            trimmed[len - 1] = '\0';
        }
        if (*trimmed == '\0') {
            continue;
        }
        if (!downloader_is_safe_archive_path(trimmed)) {
            pclose(pipe);
            return -1;
        }
    }

    return pclose(pipe) == 0 ? 0 : -1;
}

int downloader_extract(const char *zip_path, const char *dest_dir) {
    char command[4096];
    char *quoted_zip = NULL;
    char *quoted_dest = NULL;

    if (!zip_path || !dest_dir) {
        return -1;
    }
    if (validate_archive_listing(zip_path) != 0) {
        return -1;
    }

    util_remove_tree(dest_dir);
    if (util_mkdir_p(dest_dir) != 0) {
        return -1;
    }

    quoted_zip = util_shell_quote(zip_path);
    quoted_dest = util_shell_quote(dest_dir);
    if (!quoted_zip || !quoted_dest) {
        free(quoted_zip);
        free(quoted_dest);
        return -1;
    }
    snprintf(command, sizeof(command), "unzip -qq %s -d %s", quoted_zip, quoted_dest);
    free(quoted_zip);
    free(quoted_dest);
    if (system(command) != 0) {
        return -1;
    }

    return util_move_children_up_if_single_root(dest_dir);
}

int downloader_verify(const char *path, const char *expected_md5) {
    char command[2048];
    char *quoted_path;
    FILE *pipe;
    char line[256];
    char actual[33];
    int i;

    if (!expected_md5 || !*expected_md5) {
        return 0;
    }
    if (!path) {
        return -1;
    }

    quoted_path = util_shell_quote(path);
    if (!quoted_path) {
        return -1;
    }
    snprintf(command, sizeof(command), "md5sum %s", quoted_path);
    free(quoted_path);

    pipe = popen(command, "r");
    if (!pipe) {
        return -1;
    }
    if (!fgets(line, sizeof(line), pipe)) {
        pclose(pipe);
        return -1;
    }
    pclose(pipe);

    for (i = 0; i < 32 && isxdigit((unsigned char)line[i]); ++i) {
        actual[i] = (char)tolower((unsigned char)line[i]);
    }
    actual[i] = '\0';
    if (i != 32) {
        return -1;
    }
    return strcasecmp(actual, expected_md5) == 0 ? 0 : -1;
}

#ifndef SDLPOPMOD_UTIL_H
#define SDLPOPMOD_UTIL_H

#include <stddef.h>
#include <time.h>

char *util_strdup(const char *value);
char *util_strndup(const char *value, size_t n);
char *util_strtok_next(char *value, const char *delimiters, char **context);
int util_path_is_absolute(const char *path);
char *util_path_join(const char *left, const char *right);
char *util_parent_dir(const char *path);
int util_mkdir_p(const char *path);
int util_file_exists(const char *path);
long long util_file_size(const char *path);
char *util_read_file(const char *path, size_t *size_out);
int util_write_file(const char *path, const char *data, size_t size);
char *util_trim(char *value);
char *util_iso8601_now(void);
time_t util_timegm_utc(const struct tm *utc_tm);
char *util_exe_dir(void);
char *util_resolve_data_dir(const char *override_dir);
int util_copy_file(const char *src, const char *dst);
int util_remove_tree(const char *path);
int util_move_children_up_if_single_root(const char *dir);
char *util_shell_quote(const char *value);

#endif

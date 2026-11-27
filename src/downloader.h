#ifndef SDLPOPMOD_DOWNLOADER_H
#define SDLPOPMOD_DOWNLOADER_H

int downloader_check_archive(const char *zip_path);
int downloader_check_import(const char *zip_path);
int downloader_extract(const char *zip_path, const char *dest_dir);
int downloader_verify(const char *path, const char *expected_md5);
int downloader_is_safe_archive_path(const char *path);

#endif

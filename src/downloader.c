#include "downloader.h"
#include "sdlpopmod.h"
#include "util.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <io.h>
#define strcasecmp _stricmp

/* Run cmdline with no visible console window.
 * If out_buf/out_size are non-NULL, captures stdout into out_buf (NUL-terminated).
 * Returns the process exit code on success, -1 if the process could not be launched. */
static int win32_run_hidden(const char *cmdline, char *out_buf, size_t out_size)
{
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    HANDLE hRead = NULL, hWrite = NULL;
    DWORD exit_code = 1;
    BOOL capture = (out_buf != NULL && out_size > 0);
    BOOL ok;
    char *mutable_cmd;

    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;

    if (capture) {
        SECURITY_ATTRIBUTES sa;
        sa.nLength              = sizeof(sa);
        sa.lpSecurityDescriptor = NULL;
        sa.bInheritHandle       = TRUE;
        if (!CreatePipe(&hRead, &hWrite, &sa, 0)) return -1;
        SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);
        si.dwFlags   |= STARTF_USESTDHANDLES;
        si.hStdInput  = GetStdHandle(STD_INPUT_HANDLE);
        si.hStdOutput = hWrite;
        si.hStdError  = GetStdHandle(STD_ERROR_HANDLE);
    }

    mutable_cmd = util_strdup(cmdline);
    if (!mutable_cmd) {
        if (hWrite) CloseHandle(hWrite);
        if (hRead)  CloseHandle(hRead);
        return -1;
    }
    ok = CreateProcessA(NULL, mutable_cmd, NULL, NULL, capture,
                        CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    free(mutable_cmd);
    if (!ok) {
        if (hWrite) CloseHandle(hWrite);
        if (hRead)  CloseHandle(hRead);
        return -1;
    }

    if (capture) {
        DWORD n = 0;
        CloseHandle(hWrite); /* close our copy so ReadFile returns at pipe EOF */
        ReadFile(hRead, out_buf, (DWORD)(out_size - 1), &n, NULL);
        out_buf[n] = '\0';
        CloseHandle(hRead);
    }

    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &exit_code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return (int)exit_code;
}
#else
#include <strings.h>
#define popen  popen
#define pclose pclose
#endif

#define ZIP_EOCD_SIGNATURE 0x06054b50u
#define ZIP_CENTRAL_SIGNATURE 0x02014b50u
#define ZIP_UNIX_SYMLINK_MODE 0120000

static unsigned short read_le16(const unsigned char *p) {
    return (unsigned short)(p[0] | (p[1] << 8));
}

static unsigned int read_le32(const unsigned char *p) {
    return (unsigned int)(p[0] | (p[1] << 8) | (p[2] << 16) | (p[3] << 24));
}

static char *powershell_quote(const char *value) {
    size_t extra = 0;
    size_t i;
    size_t j = 0;
    char *quoted;

    if (!value) {
        return NULL;
    }

    for (i = 0; value[i] != '\0'; ++i) {
        extra += value[i] == '\'' ? 1u : 0u;
    }
    quoted = (char *)malloc(strlen(value) + extra + 3);
    if (!quoted) {
        return NULL;
    }

    quoted[j++] = '\'';
    for (i = 0; value[i] != '\0'; ++i) {
        quoted[j++] = value[i];
        if (value[i] == '\'') {
            quoted[j++] = '\'';
        }
    }
    quoted[j++] = '\'';
    quoted[j] = '\0';
    return quoted;
}

static int check_archive(const char *zip_path, int require_game_files) {
    FILE *fp = NULL;
    long long file_size;
    long long tail_size;
    unsigned char *tail = NULL;
    long long eocd_index = -1;
    unsigned int entries;
    unsigned int central_offset;
    unsigned int i;
    int file_count = 0;
    int game_files = 0;
    long long total_size = 0;

    if (!zip_path) {
        return -1;
    }

    fp = fopen(zip_path, "rb");
    if (!fp) {
        return -1;
    }

    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        return -1;
    }
    file_size = ftell(fp);
    if (file_size < 22) {
        fclose(fp);
        return -1;
    }

    tail_size = file_size < 65557 ? file_size : 65557;
    if (fseek(fp, (long)(file_size - tail_size), SEEK_SET) != 0) {
        fclose(fp);
        return -1;
    }

    tail = (unsigned char *)malloc((size_t)tail_size);
    if (!tail) {
        fclose(fp);
        return -1;
    }
    if (fread(tail, 1, (size_t)tail_size, fp) != (size_t)tail_size) {
        free(tail);
        fclose(fp);
        return -1;
    }

    for (long long pos = tail_size - 22; pos >= 0; --pos) {
        if (read_le32(tail + pos) == ZIP_EOCD_SIGNATURE) {
            eocd_index = pos;
            break;
        }
    }
    if (eocd_index < 0) {
        free(tail);
        fclose(fp);
        return -1;
    }

    entries = read_le16(tail + eocd_index + 10);
    central_offset = read_le32(tail + eocd_index + 16);
    if ((long long)central_offset >= file_size) {
        free(tail);
        fclose(fp);
        return -1;
    }
    free(tail);
    tail = NULL;

    if (fseek(fp, (long)central_offset, SEEK_SET) != 0) {
        fclose(fp);
        return -1;
    }

    for (i = 0; i < entries; ++i) {
        unsigned char header[46];
        unsigned short name_len;
        unsigned short extra_len;
        unsigned short comment_len;
        unsigned int uncomp_size;
        unsigned int external_attr;
        unsigned short made_by;
        char *name;
        size_t name_size;
        int is_directory;

        if (fread(header, 1, sizeof(header), fp) != sizeof(header) ||
            read_le32(header) != ZIP_CENTRAL_SIGNATURE) {
            fclose(fp);
            return -1;
        }

        name_len = read_le16(header + 28);
        extra_len = read_le16(header + 30);
        comment_len = read_le16(header + 32);
        uncomp_size = read_le32(header + 24);
        external_attr = read_le32(header + 38);
        made_by = read_le16(header + 4);
        if (uncomp_size == 0xffffffffu) {
            fclose(fp);
            return -1;
        }

        name_size = (size_t)name_len;
        name = (char *)malloc(name_size + 1);
        if (!name) {
            fclose(fp);
            return -1;
        }
        if (fread(name, 1, name_size, fp) != name_size) {
            free(name);
            fclose(fp);
            return -1;
        }
        name[name_size] = '\0';

        is_directory = name_size > 0 && name[name_size - 1] == '/';
        if (!is_directory) {
            if (!downloader_is_safe_archive_path(name)) {
                free(name);
                fclose(fp);
                return -1;
            }
            if (((made_by >> 8) == 3) && (((external_attr >> 16) & 0170000) == ZIP_UNIX_SYMLINK_MODE)) {
                free(name);
                fclose(fp);
                return -1;
            }
            ++file_count;
            if (require_game_files) {
                const char *leaf = strrchr(name, '/');
                leaf = leaf ? leaf + 1 : name;
                const char *ext = strrchr(leaf, '.');
                if (!strcasecmp(leaf, "LEVELS.DAT") || !strcasecmp(leaf, "SDLPoP.ini") ||
                    !strcasecmp(leaf, "PRINCE.EXE") || (ext && !strcasecmp(ext, ".plv")))
                    game_files = 1;
            }
            total_size += uncomp_size;
            if (file_count > SDLPOPMOD_MAX_ARCHIVE_FILES || total_size > SDLPOPMOD_MAX_ARCHIVE_TOTAL_UNCOMPRESSED) {
                free(name);
                fclose(fp);
                return -1;
            }
        } else {
            name[name_size - 1] = '\0';
            if (*name != '\0' && !downloader_is_safe_archive_path(name)) {
                free(name);
                fclose(fp);
                return -1;
            }
        }

        free(name);
        if (fseek(fp, (long)(extra_len + comment_len), SEEK_CUR) != 0) {
            fclose(fp);
            return -1;
        }
    }

    fclose(fp);
    return file_count > 0 && (!require_game_files || game_files) ? 0 : -1;
}

int downloader_check_archive(const char *zip_path) { return check_archive(zip_path, 0); }
int downloader_check_import(const char *zip_path) { return check_archive(zip_path, 1); }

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
    for (segment = util_strtok_next(copy, "/", &saveptr); segment; segment = util_strtok_next(NULL, "/", &saveptr)) {
        if (strcmp(segment, ".") == 0 || strcmp(segment, "..") == 0 || strchr(segment, ':')) {
            free(copy);
            return 0;
        }
    }
    free(copy);
    return 1;
}

int downloader_extract(const char *zip_path, const char *dest_dir) {
    char command[4096];
    char *quoted_zip = NULL;
    char *quoted_dest = NULL;

    if (!zip_path || !dest_dir) {
        return -1;
    }
    if (downloader_check_archive(zip_path) != 0) {
        return -1;
    }

    if (util_remove_tree(dest_dir) != 0 || util_mkdir_p(dest_dir) != 0) {
        return -1;
    }

#ifdef _WIN32
    quoted_zip = powershell_quote(zip_path);
    quoted_dest = powershell_quote(dest_dir);
    if (!quoted_zip || !quoted_dest) {
        free(quoted_zip);
        free(quoted_dest);
        return -1;
    }
    snprintf(command, sizeof(command),
             "powershell -NoLogo -NoProfile -NonInteractive -ExecutionPolicy Bypass -Command \"$ErrorActionPreference='Stop'; Add-Type -AssemblyName System.IO.Compression.FileSystem; [IO.Compression.ZipFile]::ExtractToDirectory(%s,%s)\"",
             quoted_zip, quoted_dest);
#else
    quoted_zip = util_shell_quote(zip_path);
    quoted_dest = util_shell_quote(dest_dir);
    if (!quoted_zip || !quoted_dest) {
        free(quoted_zip);
        free(quoted_dest);
        return -1;
    }
    snprintf(command, sizeof(command), "unzip -qq %s -d %s", quoted_zip, quoted_dest);
#endif
    free(quoted_zip);
    free(quoted_dest);
#ifdef _WIN32
    if (win32_run_hidden(command, NULL, 0) != 0) {
#else
    if (system(command) != 0) {
#endif
        return -1;
    }

    return util_move_children_up_if_single_root(dest_dir);
}

int downloader_verify(const char *path, const char *expected_md5) {
    char command[2048];
    char *quoted_path;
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
#ifdef _WIN32
    free(quoted_path);
    quoted_path = powershell_quote(path);
    if (!quoted_path) {
        return -1;
    }
    snprintf(command, sizeof(command),
             "powershell -NoLogo -NoProfile -NonInteractive -ExecutionPolicy Bypass -Command \"(Get-FileHash -LiteralPath %s -Algorithm MD5).Hash\"",
             quoted_path);
#else
    snprintf(command, sizeof(command), "md5sum %s", quoted_path);
#endif
    free(quoted_path);

#ifdef _WIN32
    if (win32_run_hidden(command, line, sizeof(line)) < 0) {
        return -1;
    }
#else
    {
        FILE *pipe = popen(command, "r");
        if (!pipe) { return -1; }
        if (!fgets(line, sizeof(line), pipe)) { pclose(pipe); return -1; }
        pclose(pipe);
    }
#endif

    for (i = 0; i < 32 && isxdigit((unsigned char)line[i]); ++i) {
        actual[i] = (char)tolower((unsigned char)line[i]);
    }
    actual[i] = '\0';
    if (i != 32) {
        return -1;
    }
    return strcasecmp(actual, expected_md5) == 0 ? 0 : -1;
}

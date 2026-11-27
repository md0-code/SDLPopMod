#include "scraper.h"
#include "downloader.h"
#include "util.h"

#include <curl/curl.h>

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#ifdef _WIN32
#include <windows.h>
static LONG stopping;
void scraper_reset_cancel(void) { InterlockedExchange(&stopping, 0); }
void scraper_cancel(void) { InterlockedExchange(&stopping, 1); }
int scraper_cancelled(void) { return InterlockedCompareExchange(&stopping, 0, 0) != 0; }
#else
#include <stdatomic.h>
static atomic_int stopping;
void scraper_reset_cancel(void) { atomic_store(&stopping, 0); }
void scraper_cancel(void) { atomic_store(&stopping, 1); }
int scraper_cancelled(void) { return atomic_load(&stopping); }
#endif

#define SDLPOPMOD_USER_AGENT "sdlpopmod/1.0 (SDLPoP mod manager)"
#define SDLPOPMOD_MODS_XML_URL "https://www.popot.org/xml/mods.xml"
#define SDLPOPMOD_MOD_URL_FMT "https://www.popot.org/custom_levels/software/%s.zip"

typedef struct {
    char *data;
    size_t size;
    size_t capacity;
} MemoryBuffer;

typedef struct {
    CURL *curl;
    FILE *fp;
    scraper_progress_cb progress_cb;
    void *progress_userdata;
} DownloadContext;

static size_t memory_write_cb(void *contents, size_t size, size_t nmemb, void *userdata) {
    MemoryBuffer *buffer = (MemoryBuffer *)userdata;
    size_t bytes = size * nmemb;
    char *data;

    if (bytes == 0) {
        return 0;
    }

    if (buffer->size + bytes + 1 > buffer->capacity) {
        size_t capacity = buffer->capacity == 0 ? 8192 : buffer->capacity * 2;
        while (capacity < buffer->size + bytes + 1) {
            capacity *= 2;
        }
        data = (char *)realloc(buffer->data, capacity);
        if (!data) {
            return 0;
        }
        buffer->data = data;
        buffer->capacity = capacity;
    }

    memcpy(buffer->data + buffer->size, contents, bytes);
    buffer->size += bytes;
    buffer->data[buffer->size] = '\0';
    return bytes;
}

static int progress_cb(void *clientp, curl_off_t dltotal, curl_off_t dlnow, curl_off_t ultotal, curl_off_t ulnow) {
    DownloadContext *ctx = (DownloadContext *)clientp;
    (void)ultotal;
    (void)ulnow;

    if (scraper_cancelled()) return 1;
    if (ctx && ctx->progress_cb) {
        ctx->progress_cb("download", (long long)dlnow, (long long)dltotal, ctx->progress_userdata);
    }
    return 0;
}

static CURL *scraper_init_curl(const char *url) {
    CURL *curl = curl_easy_init();
    if (!curl) {
        return NULL;
    }

    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, SDLPOPMOD_USER_AGENT);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 3L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, progress_cb);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, (void *)NULL);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 30L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1024L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 60L);
    return curl;
}

char *scraper_download_mods_xml(void) {
    CURL *curl;
    MemoryBuffer buffer;

    memset(&buffer, 0, sizeof(buffer));

    curl = scraper_init_curl(SDLPOPMOD_MODS_XML_URL);
    if (!curl) return NULL;

    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, memory_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &buffer);

    if (curl_easy_perform(curl) == CURLE_OK) {
        long response = 0;
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &response);
        if (response >= 200 && response < 300 && buffer.data) {
            curl_easy_cleanup(curl);
            return buffer.data;
        }
    }
    curl_easy_cleanup(curl);
    free(buffer.data);
    return NULL;
}

typedef struct {
    ModMetadata *items;
    int count;
    int capacity;
} ModArray;

static int mod_array_push(ModArray *mods, const ModMetadata *mod) {
    ModMetadata *items;
    int capacity;

    if (mods->count == mods->capacity) {
        capacity = mods->capacity == 0 ? 16 : mods->capacity * 2;
        items = (ModMetadata *)realloc(mods->items, (size_t)capacity * sizeof(*items));
        if (!items) {
            return -1;
        }
        mods->items = items;
        mods->capacity = capacity;
    }

    mods->items[mods->count++] = *mod;
    return 0;
}

void mod_metadata_free(ModMetadata *mod) {
    int i;
    if (!mod) {
        return;
    }
    free(mod->id);
    free(mod->name);
    free(mod->description);
    free(mod->cheat_code);
    free(mod->s_executable_sdlpop);
    for (i = 0; i < mod->authors_count; ++i) {
        free(mod->authors[i].author_name);
    }
    free(mod->authors);
    for (i = 0; i < mod->tags_count; ++i) {
        free(mod->tags[i].tag_name);
    }
    free(mod->tags);
    memset(mod, 0, sizeof(*mod));
}

void mod_metadata_array_free(ModMetadata *mods, int count) {
    int i;
    if (!mods) {
        return;
    }
    for (i = 0; i < count; ++i) {
        mod_metadata_free(&mods[i]);
    }
    free(mods);
}

static char *decode_entities(const char *value) {
    size_t len;
    char *decoded;
    size_t i;
    size_t j = 0;

    if (!value) {
        return NULL;
    }

    len = strlen(value);
    decoded = (char *)malloc(len + 1);
    if (!decoded) {
        return NULL;
    }

    for (i = 0; i < len; ++i) {
        if (value[i] == '&') {
            if (strncmp(value + i, "&amp;", 5) == 0) {
                decoded[j++] = '&';
                i += 4;
            } else if (strncmp(value + i, "&lt;", 4) == 0) {
                decoded[j++] = '<';
                i += 3;
            } else if (strncmp(value + i, "&gt;", 4) == 0) {
                decoded[j++] = '>';
                i += 3;
            } else if (strncmp(value + i, "&quot;", 6) == 0) {
                decoded[j++] = '"';
                i += 5;
            } else if (strncmp(value + i, "&#039;", 6) == 0) {
                decoded[j++] = '\'';
                i += 5;
            } else {
                decoded[j++] = value[i];
            }
        } else {
            decoded[j++] = value[i];
        }
    }
    decoded[j] = '\0';
    return decoded;
}

typedef struct {
    int author_id;
    char *author_name;
    int author_type;
} PendingAuthor;

static int ensure_author_slot(PendingAuthor **authors, int *capacity, int index) {
    PendingAuthor *items;
    int new_capacity = *capacity;
    if (index <= new_capacity) {
        return 0;
    }
    new_capacity = new_capacity == 0 ? 4 : new_capacity;
    while (new_capacity < index) {
        new_capacity *= 2;
    }
    items = (PendingAuthor *)realloc(*authors, (size_t)new_capacity * sizeof(*items));
    if (!items) {
        return -1;
    }
    memset(items + *capacity, 0, (size_t)(new_capacity - *capacity) * sizeof(*items));
    *authors = items;
    *capacity = new_capacity;
    return 0;
}

static int add_tag(ModMetadata *mod, int tag_id, const char *tag_name) {
    ModTag *tags = (ModTag *)realloc(mod->tags, (size_t)(mod->tags_count + 1) * sizeof(*tags));
    if (!tags) {
        return -1;
    }
    mod->tags = tags;
    mod->tags[mod->tags_count].tag_id = tag_id;
    mod->tags[mod->tags_count].tag_name = util_strdup(tag_name ? tag_name : "");
    if (!mod->tags[mod->tags_count].tag_name) {
        return -1;
    }
    ++mod->tags_count;
    return 0;
}

static int finalize_authors(ModMetadata *mod, PendingAuthor *authors, int capacity) {
    int i;
    int count = 0;
    for (i = 0; i < capacity; ++i) {
        if (authors[i].author_id != 0 || authors[i].author_name || authors[i].author_type != 0) {
            ++count;
        }
    }
    if (count == 0) {
        return 0;
    }

    mod->authors = (ModAuthor *)calloc((size_t)count, sizeof(*mod->authors));
    if (!mod->authors) {
        return -1;
    }

    count = 0;
    for (i = 0; i < capacity; ++i) {
        if (authors[i].author_id != 0 || authors[i].author_name || authors[i].author_type != 0) {
            mod->authors[count].author_id = authors[i].author_id;
            mod->authors[count].author_type = authors[i].author_type;
            mod->authors[count].author_name = authors[i].author_name ? util_strdup(authors[i].author_name) : util_strdup("");
            if (!mod->authors[count].author_name) {
                return -1;
            }
            ++count;
        }
    }
    mod->authors_count = count;
    return 0;
}

static int parse_author_field(const char *name, int *index, int *kind) {
    if (sscanf(name, "i_author%d_id", index) == 1) {
        *kind = 1;
        return 1;
    }
    if (sscanf(name, "s_author%d_name", index) == 1) {
        *kind = 2;
        return 1;
    }
    if (sscanf(name, "i_author%d_type", index) == 1) {
        *kind = 3;
        return 1;
    }
    return 0;
}

static int set_mod_field(ModMetadata *mod, PendingAuthor **authors, int *authors_capacity, const char *name, const char *value, int in_tags, int current_tag_id) {
    int author_index;
    int author_kind;
    char *decoded;

    if (in_tags && strcmp(name, "tag") == 0) {
        return add_tag(mod, current_tag_id, value);
    }

    decoded = decode_entities(value);
    if (!decoded) {
        return -1;
    }

    if (strcmp(name, "s_name") == 0) {
        free(mod->name);
        mod->name = decoded;
        return 0;
    }
    if (strcmp(name, "i_pop_version") == 0) {
        mod->pop_version = atoi(decoded);
    } else if (strcmp(name, "i_creation_year") == 0) {
        mod->creation_year = atoi(decoded);
    } else if (strcmp(name, "s_description") == 0) {
        free(mod->description);
        mod->description = decoded;
        return 0;
    } else if (strcmp(name, "i_starting_minutes") == 0) {
        mod->starting_minutes = atoi(decoded);
    } else if (strcmp(name, "s_cheat_code") == 0) {
        free(mod->cheat_code);
        mod->cheat_code = decoded;
        return 0;
    } else if (strcmp(name, "i_altered_graphics") == 0) {
        mod->altered_graphics = atoi(decoded);
    } else if (strcmp(name, "i_altered_audio") == 0) {
        mod->altered_audio = atoi(decoded);
    } else if (strcmp(name, "i_levels_changed") == 0) {
        mod->levels_changed = atoi(decoded);
    } else if (strcmp(name, "i_screenshots") == 0) {
        mod->n_screenshots = atoi(decoded);
    } else if (strcmp(name, "f_enjoyment") == 0) {
        mod->enjoyment_score = atof(decoded);
    } else if (strcmp(name, "f_difficulty") == 0) {
        mod->difficulty_score = atof(decoded);
    } else if (strcmp(name, "s_executable_sdlpop") == 0) {
        free(mod->s_executable_sdlpop);
        mod->s_executable_sdlpop = decoded;
        return 0;
    } else if (parse_author_field(name, &author_index, &author_kind)) {
        if (ensure_author_slot(authors, authors_capacity, author_index) != 0) {
            free(decoded);
            return -1;
        }
        if (author_kind == 1) {
            (*authors)[author_index - 1].author_id = atoi(decoded);
        } else if (author_kind == 2) {
            free((*authors)[author_index - 1].author_name);
            (*authors)[author_index - 1].author_name = decoded;
            return 0;
        } else if (author_kind == 3) {
            (*authors)[author_index - 1].author_type = atoi(decoded);
        }
    }

    free(decoded);
    return 0;
}

static const char *find_attr(const char *tag, const char *attr) {
    static char value[64];
    const char *pos = strstr(tag, attr);
    const char *start;
    const char *end;
    size_t len;

    if (!pos) {
        return NULL;
    }
    pos += strlen(attr);
    while (*pos && isspace((unsigned char)*pos)) {
        ++pos;
    }
    if (*pos != '=') {
        return NULL;
    }
    ++pos;
    while (*pos && isspace((unsigned char)*pos)) {
        ++pos;
    }
    if (*pos != '"' && *pos != '\'') {
        return NULL;
    }
    start = ++pos;
    end = strchr(start, pos[-1]);
    if (!end) {
        return NULL;
    }
    len = (size_t)(end - start);
    if (len >= sizeof(value)) {
        len = sizeof(value) - 1;
    }
    memcpy(value, start, len);
    value[len] = '\0';
    return value;
}

int scraper_parse_mods_xml(const char *xml, ModMetadata **out_mods, int *out_count) {
    const char *cursor = xml;
    ModArray mods;
    ModMetadata current_mod;
    PendingAuthor *authors = NULL;
    int authors_capacity = 0;
    int in_mod = 0;
    int in_tags = 0;
    int current_tag_id = 0;
    char current_field[64] = {0};

    if (!xml || !out_mods || !out_count) {
        return -1;
    }

    memset(&mods, 0, sizeof(mods));
    memset(&current_mod, 0, sizeof(current_mod));

    while (*cursor) {
        const char *lt = strchr(cursor, '<');
        if (!lt) {
            break;
        }
        if (strncmp(lt, "<![CDATA[", 9) == 0) {
            const char *end = strstr(lt + 9, "]]>");
            char *text;
            if (!end) {
                goto fail;
            }
            if (in_mod && current_field[0] != '\0') {
                text = util_strndup(lt + 9, (size_t)(end - (lt + 9)));
                if (!text) {
                    goto fail;
                }
                if (set_mod_field(&current_mod, &authors, &authors_capacity, current_field, text, in_tags, current_tag_id) != 0) {
                    free(text);
                    goto fail;
                }
                free(text);
            }
            cursor = end + 3;
            continue;
        }
        if (strncmp(lt, "<!--", 4) == 0) {
            const char *end = strstr(lt + 4, "-->");
            if (!end) {
                goto fail;
            }
            cursor = end + 3;
            continue;
        }
        if (lt > cursor && in_mod && current_field[0] != '\0') {
            char *text = util_strndup(cursor, (size_t)(lt - cursor));
            char *trimmed;
            if (!text) {
                goto fail;
            }
            trimmed = util_trim(text);
            if (*trimmed != '\0' && set_mod_field(&current_mod, &authors, &authors_capacity, current_field, trimmed, in_tags, current_tag_id) != 0) {
                free(text);
                goto fail;
            }
            free(text);
        }

        {
            const char *gt = strchr(lt, '>');
            size_t tag_len;
            char *tag;

            if (!gt) {
                goto fail;
            }
            tag_len = (size_t)(gt - lt - 1);
            tag = util_strndup(lt + 1, tag_len);
            if (!tag) {
                goto fail;
            }
            if (tag[0] == '?') {
                free(tag);
                cursor = gt + 1;
                continue;
            }

            if (tag[0] == '/') {
                char *name = util_trim(tag + 1);
                if (strcmp(name, "mod") == 0) {
                    if (finalize_authors(&current_mod, authors, authors_capacity) != 0 ||
                        mod_array_push(&mods, &current_mod) != 0) {
                        free(tag);
                        goto fail;
                    }
                    memset(&current_mod, 0, sizeof(current_mod));
                    free(authors);
                    authors = NULL;
                    authors_capacity = 0;
                    in_mod = 0;
                    in_tags = 0;
                } else if (strcmp(name, "tags") == 0) {
                    in_tags = 0;
                }
                current_field[0] = '\0';
            } else {
                int self_closing = tag_len > 0 && tag[tag_len - 1] == '/';
                char *name_end;
                char *name = util_trim(tag);
                char *full_tag = util_strdup(name);
                const char *attr_id = NULL;

                if (!full_tag) {
                    free(tag);
                    goto fail;
                }

                if (self_closing) {
                    tag[tag_len - 1] = '\0';
                }
                name_end = name;
                while (*name_end && !isspace((unsigned char)*name_end)) {
                    ++name_end;
                }
                if (*name_end) {
                    *name_end = '\0';
                }

                if (strcmp(name, "mod") == 0) {
                    const char *id = find_attr(full_tag, "id");
                    memset(&current_mod, 0, sizeof(current_mod));
                    if (!id) {
                        free(full_tag);
                        free(tag);
                        goto fail;
                    }
                    current_mod.id = util_strdup(id);
                    if (!current_mod.id) {
                        free(full_tag);
                        free(tag);
                        goto fail;
                    }
                    in_mod = 1;
                } else if (in_mod && strcmp(name, "tags") == 0) {
                    in_tags = 1;
                } else if (in_mod && in_tags && strcmp(name, "tag") == 0) {
                    attr_id = find_attr(full_tag, "id");
                    current_tag_id = attr_id ? atoi(attr_id) : 0;
                    strncpy(current_field, "tag", sizeof(current_field) - 1);
                    current_field[sizeof(current_field) - 1] = '\0';
                } else if (in_mod) {
                    strncpy(current_field, name, sizeof(current_field) - 1);
                    current_field[sizeof(current_field) - 1] = '\0';
                }

                if (self_closing) {
                    current_field[0] = '\0';
                }
                free(full_tag);
            }
            free(tag);
            cursor = gt + 1;
        }
    }

    *out_mods = mods.items;
    *out_count = mods.count;
    free(authors);
    return 0;

fail:
    mod_metadata_free(&current_mod);
    if (authors) {
        int i;
        for (i = 0; i < authors_capacity; ++i) {
            free(authors[i].author_name);
        }
    }
    free(authors);
    mod_metadata_array_free(mods.items, mods.count);
    return -1;
}

static size_t file_write_cb(void *contents, size_t size, size_t nmemb, void *userdata) {
    FILE *fp = (FILE *)userdata;
    return fwrite(contents, size, nmemb, fp);
}

int scraper_is_browser_page(const char *text) {
    if (!text) return 0;
    text += strspn(text, " \t\r\n");
    return (!strncmp(text, "<!doctype html", 14) || !strncmp(text, "<!DOCTYPE html", 14) ||
            !strncmp(text, "<html", 5)) &&
           (strstr(text, "Bot controle") || strstr(text, "<title>Even geduld"));
}

/* An HTTP success can still be the site's browser-verification page. */
static int html_download_result(const char *path) {
    FILE *fp = fopen(path, "rb");
    if (!fp) return -1;
    char text[8193];
    size_t n = fread(text, 1, sizeof text - 1, fp);
    fclose(fp);
    text[n] = 0;
    const char *body = text + strspn(text, " \t\r\n");
    if (*body != '<') return -1;
    if (scraper_is_browser_page(body))
        return SCRAPER_BROWSER_PAGE;
    return SCRAPER_RETRY_LATER;
}

static int perform_download(const char *url, const char *dest_path, scraper_progress_cb progress_cb_fn, void *userdata) {
    CURL *curl;
    FILE *fp;
    char *parent;
    char *part_path = NULL;
    DownloadContext ctx;
    int result = -1;

    part_path = (char *)malloc(strlen(dest_path) + 6);
    if (!part_path) {
        return -1;
    }
    sprintf(part_path, "%s.part", dest_path);

    parent = util_parent_dir(dest_path);
    if (!parent || util_mkdir_p(parent) != 0) {
        free(parent);
        free(part_path);
        return -1;
    }
    free(parent);

    fp = fopen(part_path, "wb");
    if (!fp) {
        free(part_path);
        return -1;
    }

    curl = scraper_init_curl(url);
    if (!curl) {
        fclose(fp);
        remove(part_path);
        free(part_path);
        return -1;
    }

    memset(&ctx, 0, sizeof(ctx));
    ctx.curl = curl;
    ctx.fp = fp;
    ctx.progress_cb = progress_cb_fn;
    ctx.progress_userdata = userdata;

    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, file_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, fp);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, progress_cb);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &ctx);
    CURLcode transfer = curl_easy_perform(curl);
    long response = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &response);
    if (transfer == CURLE_WRITE_ERROR) {
        result = -1;
    } else if (transfer != CURLE_OK || response == 403 || response == 429 || response >= 500) {
        result = SCRAPER_RETRY_LATER;
    } else if (response == 200) {
        int closed = fclose(fp);
        fp = NULL;
        if (closed == 0 && downloader_check_archive(part_path) == 0) {
#ifdef _WIN32
            if (MoveFileExA(part_path, dest_path, MOVEFILE_REPLACE_EXISTING)) result = 0;
#else
            if (rename(part_path, dest_path) == 0) result = 0;
#endif
        } else if (closed == 0) {
            result = html_download_result(part_path);
        }
    }

    if (fp) {
        fclose(fp);
    }
    curl_easy_cleanup(curl);

    if (result != 0) {
        remove(part_path);
    }

    free(part_path);
    return result;
}

int scraper_download_mod(const char *mod_id, const char *dest_path, scraper_progress_cb progress_cb_fn, void *userdata) {
    char url[256];
    if (!mod_id || !dest_path) {
        return -1;
    }
    snprintf(url, sizeof(url), SDLPOPMOD_MOD_URL_FMT, mod_id);
    return perform_download(url, dest_path, progress_cb_fn, userdata);
}


/* A preview is fetched only when the player opens it. Never cache a web verification page as a PNG. */
static size_t screenshot_write(void *data, size_t size, size_t count, void *user) {
    MemoryBuffer *buffer = user;
    if (!size || count > (8u * 1024u * 1024u - buffer->size) / size) return 0;
    return memory_write_cb(data, size, count, buffer);
}

typedef struct {
    time_t deadline;
    int (*cancel)(void *);
    void *user;
} PreviewTransfer;

static int preview_progress(void *userdata, curl_off_t total, curl_off_t done, curl_off_t upload, curl_off_t sent) {
    PreviewTransfer *transfer = userdata;
    (void)total; (void)done; (void)upload; (void)sent;
    return scraper_cancelled() || time(NULL) >= transfer->deadline ||
           (transfer->cancel && transfer->cancel(transfer->user));
}

int scraper_download_screenshot(const char *id, int index, const char *path, int (*cancel)(void *), void *user) {
    char url[256];
    MemoryBuffer buffer = {0};
    long response = 0;
    int result = -1;
    if (!id || !*id || index < 1 || !path) return -1;
    for (const unsigned char *p = (const unsigned char *)id; *p; ++p)
        if (!isalnum(*p) && *p != '-' && *p != '_') return -1;
    snprintf(url, sizeof(url), "https://www.popot.org/custom_levels/screenshots/%s_%d.png", id, index);
    CURL *curl = scraper_init_curl(url);
    if (!curl) return -1;
    PreviewTransfer transfer = {time(NULL) + 12, cancel, user};
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, preview_progress);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &transfer);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 5L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 5L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, screenshot_write);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &buffer);
    CURLcode code = curl_easy_perform(curl);
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &response);
    if (code == CURLE_OK && response == 200 && buffer.size >= 33 &&
        !memcmp(buffer.data, "\x89PNG\r\n\x1a\n", 8) && !memcmp(buffer.data + 12, "IHDR", 4)) {
        const unsigned char *dim = (const unsigned char *)buffer.data + 16;
        if (dim[0] == 0 && dim[1] == 0 && dim[2] < 16 && dim[4] == 0 && dim[5] == 0 && dim[6] < 16) {
            char *part = malloc(strlen(path) + 6);
            if (part) {
                sprintf(part, "%s.part", path);
                if (util_write_file(part, buffer.data, buffer.size) == 0) {
#ifdef _WIN32
                    result = MoveFileExA(part, path, MOVEFILE_REPLACE_EXISTING) ? 0 : -1;
#else
                    result = rename(part, path);
#endif
                }
                if (result) remove(part);
                free(part);
            }
        }
    }
    free(buffer.data);
    curl_easy_cleanup(curl);
    return result;
}

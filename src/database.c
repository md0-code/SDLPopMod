/*
 * database.c — XML-backed level store.
 *
 * All catalog metadata and per-level local state are persisted as
 *   <data_dir>/levels/levels.xml
 *
 * The file is read once on db_open() into an in-memory array of JLevel
 * records plus a small settings table.  Every mutating call rewrites the
 * file atomically (write to .tmp, then rename/MoveFileEx).
 *
 * Thread safety: a platform mutex guards every public function that
 * touches g_levels / g_settings. Open the store before starting workers and
 * close it after they have joined.
 */

#include "database.h"
#include "util.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* -------------------------------------------------------------------------
 * Platform mutex shim
 * -------------------------------------------------------------------------*/
#ifdef _WIN32
#  define WIN32_LEAN_AND_MEAN
#  include <windows.h>
static SRWLOCK g_cs = SRWLOCK_INIT;
static void lock_acquire(void) { AcquireSRWLockExclusive(&g_cs); }
static void lock_release(void) { ReleaseSRWLockExclusive(&g_cs); }
#else
#  include <pthread.h>
static pthread_mutex_t g_mutex = PTHREAD_MUTEX_INITIALIZER;
static void lock_acquire(void) { pthread_mutex_lock(&g_mutex); }
static void lock_release(void) { pthread_mutex_unlock(&g_mutex); }
#endif

/* -------------------------------------------------------------------------
 * In-memory model
 * -------------------------------------------------------------------------*/
typedef struct { int id; char *name; int type; } JAuthor;
typedef struct { int id; char *name;            } JTag;

typedef struct {
    char   *id;
    char   *name;
    int     pop_version;
    int     creation_year;
    char   *description;
    int     starting_minutes;
    char   *cheat_code;
    int     altered_graphics;
    int     altered_audio;
    int     levels_changed;
    int n_screenshots;
    double  enjoyment_score;
    double  difficulty_score;
    char   *s_executable_sdlpop;
    char   *xml_fetched_at;
    /* local mutable state */
    int     is_downloaded;
    char   *downloaded_at;
    char   *extracted_path;
    int     play_count;
    char   *last_played_at;
    /* related arrays */
    JAuthor *authors;
    int      authors_count;
    JTag    *tags;
    int      tags_count;
} JLevel;

#define MAX_SETTINGS 16
typedef struct { char *key; char *value; } JSetting;

static JLevel   *g_levels          = NULL;
static int       g_levels_count    = 0;
static int       g_levels_capacity = 0;
static JSetting  g_settings[MAX_SETTINGS];
static int       g_settings_count  = 0;
static char     *g_store_path      = NULL;
static int       g_open            = 0;

/* -------------------------------------------------------------------------
 * Internal helpers
 * -------------------------------------------------------------------------*/
static void jauthors_free(JAuthor *a, int n) {
    int i; for (i = 0; i < n; ++i) free(a[i].name); free(a);
}
static void jtags_free(JTag *t, int n) {
    int i; for (i = 0; i < n; ++i) free(t[i].name); free(t);
}
static void jlevel_free(JLevel *lv) {
    int i;
    if (!lv) return;
    free(lv->id); free(lv->name); free(lv->description);
    free(lv->cheat_code); free(lv->s_executable_sdlpop); free(lv->xml_fetched_at);
    free(lv->downloaded_at); free(lv->extracted_path); free(lv->last_played_at);
    jauthors_free(lv->authors, lv->authors_count);
    jtags_free(lv->tags, lv->tags_count);
    memset(lv, 0, sizeof(*lv));
}

static void store_reset(void) {
    int i;
    for (i = 0; i < g_levels_count; ++i) jlevel_free(&g_levels[i]);
    free(g_levels); g_levels = NULL; g_levels_count = 0; g_levels_capacity = 0;
    for (i = 0; i < g_settings_count; ++i) {
        free(g_settings[i].key); free(g_settings[i].value);
    }
    g_settings_count = 0;
    free(g_store_path); g_store_path = NULL;
}

static JLevel *find_level(const char *id) {
    int i;
    if (!id) return NULL;
    for (i = 0; i < g_levels_count; ++i)
        if (g_levels[i].id && strcmp(g_levels[i].id, id) == 0) return &g_levels[i];
    return NULL;
}

static JLevel *ensure_level(const char *id) {
    JLevel *lv = find_level(id);
    if (lv) return lv;
    if (g_levels_count == g_levels_capacity) {
        int nc = g_levels_capacity == 0 ? 64 : g_levels_capacity * 2;
        JLevel *nb = (JLevel *)realloc(g_levels, (size_t)nc * sizeof(*nb));
        if (!nb) return NULL;
        g_levels = nb; g_levels_capacity = nc;
    }
    lv = &g_levels[g_levels_count];
    memset(lv, 0, sizeof(*lv));
    lv->id = util_strdup(id);
    if (!lv->id) return NULL;
    ++g_levels_count;
    return lv;
}

/* -------------------------------------------------------------------------
 * XML parser/writer helpers
 * -------------------------------------------------------------------------*/

/* Decode XML character entities in-place; return the modified string. */
static char *xdecode(char *s) {
    char *r = s, *w = s;
    if (!s) return s;
    while (*r) {
        if (*r != '&') { *w++ = *r++; continue; }
        if      (strncmp(r, "&amp;",  5) == 0) { *w++ = '&';  r += 5; }
        else if (strncmp(r, "&lt;",   4) == 0) { *w++ = '<';  r += 4; }
        else if (strncmp(r, "&gt;",   4) == 0) { *w++ = '>';  r += 4; }
        else if (strncmp(r, "&quot;", 6) == 0) { *w++ = '"';  r += 6; }
        else if (strncmp(r, "&apos;", 6) == 0) { *w++ = '\''; r += 6; }
        else { *w++ = *r++; }
    }
    *w = '\0';
    return s;
}

/* Return a malloc'd, entity-decoded value of attribute `attr' in `tag_buf'.
 * The attribute name must be preceded by whitespace (or be at the start).
 * Returns NULL when not found. */
static char *xa_find(const char *tag_buf, const char *attr) {
    size_t alen = strlen(attr);
    const char *p = tag_buf;
    while (*p) {
        const char *found = strstr(p, attr);
        if (!found) return NULL;
        /* Left word-boundary: must be preceded by whitespace or be start. */
        if (found != tag_buf && !isspace((unsigned char)found[-1])) { p = found + 1; continue; }
        {   const char *q = found + alen;
            while (*q && isspace((unsigned char)*q)) q++;
            if (*q != '=') { p = found + 1; continue; }
            q++;
            while (*q && isspace((unsigned char)*q)) q++;
            if (*q != '"' && *q != '\'') { p = found + 1; continue; }
            {   char qc = *q++;
                const char *start = q;
                const char *end   = strchr(start, qc);
                if (!end) return NULL;
                {   char *v = util_strndup(start, (size_t)(end - start));
                    if (v) xdecode(v);
                    return v;
                }
            }
        }
    }
    return NULL;
}

/* -------------------------------------------------------------------------
 * XML parser for levels/levels.xml
 * -------------------------------------------------------------------------*/

/* Assign the text content of a <level> child element to the JLevel struct.
 * Nullable fields are only updated when `text' is non-empty. */
static void xlevel_set_text(JLevel *lv, const char *field, const char *text) {
    if      (strcmp(field, "name")                == 0) { free(lv->name);              lv->name              = util_strdup(text); }
    else if (strcmp(field, "description")         == 0) { free(lv->description);       lv->description       = util_strdup(text); }
    else if (strcmp(field, "cheat_code")          == 0) { free(lv->cheat_code);        lv->cheat_code        = util_strdup(text); }
    else if (strcmp(field, "s_executable_sdlpop") == 0) { free(lv->s_executable_sdlpop); lv->s_executable_sdlpop = util_strdup(text); }
    else if (strcmp(field, "xml_fetched_at")      == 0) { if (*text) { free(lv->xml_fetched_at);  lv->xml_fetched_at  = util_strdup(text); } }
    else if (strcmp(field, "downloaded_at")       == 0) { if (*text) { free(lv->downloaded_at);   lv->downloaded_at   = util_strdup(text); } }
    else if (strcmp(field, "extracted_path")      == 0) { if (*text) { free(lv->extracted_path);  lv->extracted_path  = util_strdup(text); } }
    else if (strcmp(field, "last_played_at")      == 0) { if (*text) { free(lv->last_played_at);  lv->last_played_at  = util_strdup(text); } }
}

static int parse_store(const char *xml, size_t len) {
    const char *cursor  = xml;
    const char *xml_end = xml + len;
    /* Parser state */
    int root_seen = 0, root_closed = 0;
    int in_settings = 0, in_levels = 0;
    int in_level = 0, in_authors = 0, in_tags = 0;
    char child_elem[64]  = {0};
    char setting_key[64] = {0};
    JLevel cur;
    memset(&cur, 0, sizeof(cur));

    while (cursor < xml_end) {
        const char *lt = (const char *)memchr(cursor, '<', (size_t)(xml_end - cursor));
        if (!lt) break;

        /* ---- Text content between this position and the '<' ---- */
        if (lt > cursor) {
            if (in_level && !in_authors && !in_tags && child_elem[0]) {
                char *raw = util_strndup(cursor, (size_t)(lt - cursor));
                if (raw) {
                    xdecode(raw);
                    xlevel_set_text(&cur, child_elem, util_trim(raw));
                    free(raw);
                }
            } else if (in_settings && setting_key[0]) {
                char *raw = util_strndup(cursor, (size_t)(lt - cursor));
                if (raw && g_settings_count < MAX_SETTINGS) {
                    char *trimmed;
                    xdecode(raw);
                    trimmed = util_trim(raw);
                    g_settings[g_settings_count].key   = util_strdup(setting_key);
                    g_settings[g_settings_count].value = *trimmed ? util_strdup(trimmed) : NULL;
                    ++g_settings_count;
                    setting_key[0] = '\0';  /* consumed; don't add again on </s> */
                }
                free(raw);
            }
        }

        /* ---- Skip XML comments ---- */
        if (strncmp(lt, "<!--", 4) == 0) {
            const char *ce = strstr(lt + 4, "-->");
            cursor = ce ? ce + 3 : xml_end;
            continue;
        }

        /* ---- Parse the tag ---- */
        {   const char *gt = (const char *)memchr(lt, '>', (size_t)(xml_end - lt));
            if (!gt) break;
            {   size_t tlen = (size_t)(gt - lt - 1);
                char *tag = util_strndup(lt + 1, tlen);
                if (!tag) return -1;

                /* Skip processing instructions */
                if (tag[0] == '?') { free(tag); cursor = gt + 1; continue; }

                /* Self-closing? Strip the trailing '/'. */
                {   int sc = (tlen > 0 && tag[tlen - 1] == '/');
                    if (sc) tag[--tlen] = '\0';

                    if (tag[0] == '/') {
                        /* --- Closing tag --- */
                        char *name = util_trim(tag + 1);
                        if (strcmp(name, "sdlpopmod_db") == 0) root_closed = root_seen && !in_settings && !in_levels && !in_level;
                        else if (strcmp(name, "settings") == 0) { in_settings = 0; }
                        else if (strcmp(name, "levels")   == 0) { in_levels   = 0; }
                        else if (strcmp(name, "level")    == 0) {
                            if (cur.id && cur.pop_version == 1) {
                                JLevel *lv = ensure_level(cur.id);
                                if (!lv) { free(tag); return -1; }
                                jlevel_free(lv); *lv = cur;
                            } else { jlevel_free(&cur); }
                            memset(&cur, 0, sizeof(cur));
                            in_level = in_authors = in_tags = 0;
                            child_elem[0] = '\0';
                        }
                        else if (strcmp(name, "authors")  == 0) { in_authors = 0; }
                        else if (strcmp(name, "tags")     == 0) { in_tags    = 0; }
                        else if (in_settings && strcmp(name, "s") == 0) {
                            /* Empty element means NULL value */
                            if (setting_key[0] && g_settings_count < MAX_SETTINGS) {
                                g_settings[g_settings_count].key   = util_strdup(setting_key);
                                g_settings[g_settings_count].value = NULL;
                                ++g_settings_count;
                            }
                            setting_key[0] = '\0';
                        }
                        else if (in_level && !in_authors && !in_tags &&
                                 strcmp(name, child_elem) == 0) {
                            child_elem[0] = '\0';
                        }
                    } else {
                        /* --- Opening (or self-closing) tag --- */
                        /* Read the element name without destroying the full tag,
                         * because attribute parsing below still needs it intact. */
                        char *full = util_trim(tag);
                        char name_buf[64];
                        size_t name_len = 0;
                        while (full[name_len] && !isspace((unsigned char)full[name_len])) name_len++;
                        if (name_len >= sizeof(name_buf)) name_len = sizeof(name_buf) - 1;
                        memcpy(name_buf, full, name_len);
                        name_buf[name_len] = '\0';

                        if (strcmp(name_buf, "sdlpopmod_db") == 0) { root_seen = 1; root_closed = sc; }
                        else if (strcmp(name_buf, "settings") == 0) { in_settings = 1; }
                        else if (strcmp(name_buf, "levels")   == 0) { in_levels   = 1; }
                        else if (strcmp(name_buf, "level")    == 0 && !sc) {
                            char *av;
                            jlevel_free(&cur); memset(&cur, 0, sizeof(cur));
                            cur.id = xa_find(full, "id");
                            cur.n_screenshots = -1; /* Older catalogs did not store screenshot counts. */
                            if ((av = xa_find(full, "n_screenshots")) != NULL) { cur.n_screenshots = atoi(av); free(av); }
                            if ((av = xa_find(full, "pop_version"))     != NULL) { cur.pop_version      = atoi(av); free(av); }
                            if ((av = xa_find(full, "creation_year"))   != NULL) { cur.creation_year    = atoi(av); free(av); }
                            if ((av = xa_find(full, "starting_minutes"))!= NULL) { cur.starting_minutes = atoi(av); free(av); }
                            if ((av = xa_find(full, "altered_graphics"))!= NULL) { cur.altered_graphics = atoi(av); free(av); }
                            if ((av = xa_find(full, "altered_audio"))   != NULL) { cur.altered_audio    = atoi(av); free(av); }
                            if ((av = xa_find(full, "levels_changed"))  != NULL) { cur.levels_changed   = atoi(av); free(av); }
                            if ((av = xa_find(full, "enjoyment_score")) != NULL) { cur.enjoyment_score  = atof(av); free(av); }
                            if ((av = xa_find(full, "difficulty_score"))!= NULL) { cur.difficulty_score = atof(av); free(av); }
                            if ((av = xa_find(full, "is_downloaded"))   != NULL) { cur.is_downloaded    = atoi(av); free(av); }
                            if ((av = xa_find(full, "play_count"))      != NULL) { cur.play_count       = atoi(av); free(av); }
                            in_level = 1; child_elem[0] = '\0';
                        }
                        else if (strcmp(name_buf, "authors")  == 0 && !sc) { in_authors = 1; }
                        else if (strcmp(name_buf, "tags")     == 0 && !sc) { in_tags    = 1; }
                        else if (in_level && in_authors && strcmp(name_buf, "author") == 0) {
                            char *aid   = xa_find(full, "id");
                            char *aname = xa_find(full, "name");
                            char *atype = xa_find(full, "type");
                            {   JAuthor *nb = (JAuthor *)realloc(cur.authors,
                                    (size_t)(cur.authors_count + 1) * sizeof(JAuthor));
                                if (nb) {
                                    cur.authors = nb;
                                    cur.authors[cur.authors_count].id   = aid   ? atoi(aid)   : 0;
                                    cur.authors[cur.authors_count].name = aname ? aname : util_strdup("");
                                    cur.authors[cur.authors_count].type = atype ? atoi(atype) : 0;
                                    ++cur.authors_count;
                                    aname = NULL; /* ownership transferred */
                                }
                            }
                            free(aid); free(aname); free(atype);
                        }
                        else if (in_level && in_tags && strcmp(name_buf, "tag") == 0) {
                            char *tid   = xa_find(full, "id");
                            char *tname = xa_find(full, "name");
                            {   JTag *nb = (JTag *)realloc(cur.tags,
                                    (size_t)(cur.tags_count + 1) * sizeof(JTag));
                                if (nb) {
                                    cur.tags = nb;
                                    cur.tags[cur.tags_count].id   = tid   ? atoi(tid)   : 0;
                                    cur.tags[cur.tags_count].name = tname ? tname : util_strdup("");
                                    ++cur.tags_count;
                                    tname = NULL; /* ownership transferred */
                                }
                            }
                            free(tid); free(tname);
                        }
                        else if (in_settings && strcmp(name_buf, "s") == 0) {
                            char *k = xa_find(full, "key");
                            if (k) {
                                strncpy(setting_key, k, sizeof(setting_key) - 1);
                                setting_key[sizeof(setting_key) - 1] = '\0';
                                free(k);
                            }
                            if (sc && g_settings_count < MAX_SETTINGS) {
                                /* Self-closing: record NULL value immediately */
                                g_settings[g_settings_count].key   = util_strdup(setting_key);
                                g_settings[g_settings_count].value = NULL;
                                ++g_settings_count;
                                setting_key[0] = '\0';
                            }
                        }
                        else if (in_level && !in_authors && !in_tags && !sc) {
                            strncpy(child_elem, name_buf, sizeof(child_elem) - 1);
                            child_elem[sizeof(child_elem) - 1] = '\0';
                        }
                    }
                }
                free(tag);
            }
            cursor = gt + 1;
        }
    }
    jlevel_free(&cur);
    return root_closed ? 0 : -1;
}

/* -------------------------------------------------------------------------
 * XML writer: buffer + escape helpers
 * -------------------------------------------------------------------------*/
typedef struct { char *buf; size_t used; size_t cap; } JBuf;

static int jb_init(JBuf *b) {
    b->buf  = (char *)malloc(4096);
    b->used = 0;
    b->cap  = b->buf ? 4096 : 0;
    return b->buf ? 0 : -1;
}

static int jb_append(JBuf *b, const char *s, size_t n) {
    if (b->used + n + 1 > b->cap) {
        size_t nc = b->cap * 2;
        char *nb;
        while (nc < b->used + n + 1) nc *= 2;
        nb = (char *)realloc(b->buf, nc);
        if (!nb) return -1;
        b->buf = nb; b->cap = nc;
    }
    memcpy(b->buf + b->used, s, n);
    b->used += n;
    b->buf[b->used] = '\0';
    return 0;
}

static int jb_s(JBuf *b, const char *s) { return jb_append(b, s, strlen(s)); }

/* Append XML-escaped text content (&amp; &lt; &gt;). */
static int xb_text(JBuf *b, const char *s) {
    char ch;
    if (!s) return 0;
    while ((ch = *s++) != '\0') {
        if      (ch == '&') { if (jb_s(b, "&amp;") != 0) return -1; }
        else if (ch == '<') { if (jb_s(b, "&lt;")  != 0) return -1; }
        else if (ch == '>') { if (jb_s(b, "&gt;")  != 0) return -1; }
        else                { if (jb_append(b, &ch, 1) != 0) return -1; }
    }
    return 0;
}

/* Append XML-escaped attribute value (&amp; &lt; &quot; — value goes between ""). */
static int xb_aval(JBuf *b, const char *s) {
    char ch;
    if (!s) return 0;
    while ((ch = *s++) != '\0') {
        if      (ch == '&') { if (jb_s(b, "&amp;")  != 0) return -1; }
        else if (ch == '<') { if (jb_s(b, "&lt;")   != 0) return -1; }
        else if (ch == '"') { if (jb_s(b, "&quot;") != 0) return -1; }
        else                { if (jb_append(b, &ch, 1) != 0) return -1; }
    }
    return 0;
}

static int serialize_store(JBuf *b) {
    int i, j;
    char tmp[256];
    if (jb_init(b) != 0) return -1;
    if (jb_s(b, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
               "<sdlpopmod_db schema_version=\"1\">\n"
               "<settings>\n") != 0) return -1;
    for (i = 0; i < g_settings_count; ++i) {
        if (jb_s(b, "<s key=\"")                                           != 0 ||
            xb_aval(b, g_settings[i].key)                                  != 0 ||
            jb_s(b, "\">")                                                  != 0 ||
            xb_text(b, g_settings[i].value ? g_settings[i].value : "")    != 0 ||
            jb_s(b, "</s>\n")                                               != 0) return -1;
    }
    if (jb_s(b, "</settings>\n<levels>\n") != 0) return -1;

    for (i = 0; i < g_levels_count; ++i) {
        const JLevel *lv = &g_levels[i];

        /* Opening <level> tag with all scalar attributes. */
        if (jb_s(b, "<level id=\"") != 0 || xb_aval(b, lv->id ? lv->id : "") != 0) return -1;
        snprintf(tmp, sizeof(tmp),
                 "\" pop_version=\"%d\" creation_year=\"%d\""
                 " starting_minutes=\"%d\""
                 " altered_graphics=\"%d\" altered_audio=\"%d\""
                 " levels_changed=\"%d\" n_screenshots=\"%d\"",
                 lv->pop_version, lv->creation_year, lv->starting_minutes,
                 lv->altered_graphics, lv->altered_audio, lv->levels_changed, lv->n_screenshots);
        if (jb_s(b, tmp) != 0) return -1;
        snprintf(tmp, sizeof(tmp),
                 " enjoyment_score=\"%.4f\" difficulty_score=\"%.4f\""
                 " is_downloaded=\"%d\" play_count=\"%d\">\n",
                 lv->enjoyment_score, lv->difficulty_score,
                 lv->is_downloaded, lv->play_count);
        if (jb_s(b, tmp) != 0) return -1;

/* Mandatory string child element — always written, empty string if NULL. */
#define WEL(tag, val) \
        do { if (jb_s(b,"<" tag ">") || xb_text(b,(val)?(val):"") || jb_s(b,"</" tag ">\n")) return -1; } while(0)
/* Optional string child element — omitted entirely when NULL. */
#define WEL_OPT(tag, val) \
        do { if ((val) && (jb_s(b,"<" tag ">") || xb_text(b,val) || jb_s(b,"</" tag ">\n"))) return -1; } while(0)

        WEL    ("name",             lv->name);
        WEL    ("description",      lv->description);
        WEL    ("cheat_code",       lv->cheat_code);
        WEL    ("s_executable_sdlpop", lv->s_executable_sdlpop);
        WEL_OPT("xml_fetched_at",   lv->xml_fetched_at);
        WEL_OPT("downloaded_at",    lv->downloaded_at);
        WEL_OPT("extracted_path",   lv->extracted_path);
        WEL_OPT("last_played_at",   lv->last_played_at);

#undef WEL
#undef WEL_OPT

        if (jb_s(b, "<authors>\n") != 0) return -1;
        for (j = 0; j < lv->authors_count; ++j) {
            if (jb_s(b, "<author id=\"") != 0) return -1;
            snprintf(tmp, sizeof(tmp), "%d", lv->authors[j].id);
            if (jb_s(b, tmp) != 0 || jb_s(b, "\" name=\"") != 0 ||
                xb_aval(b, lv->authors[j].name ? lv->authors[j].name : "") != 0 ||
                jb_s(b, "\" type=\"") != 0) return -1;
            snprintf(tmp, sizeof(tmp), "%d", lv->authors[j].type);
            if (jb_s(b, tmp) != 0 || jb_s(b, "\"/>\n") != 0) return -1;
        }
        if (jb_s(b, "</authors>\n<tags>\n") != 0) return -1;
        for (j = 0; j < lv->tags_count; ++j) {
            if (jb_s(b, "<tag id=\"") != 0) return -1;
            snprintf(tmp, sizeof(tmp), "%d", lv->tags[j].id);
            if (jb_s(b, tmp) != 0 || jb_s(b, "\" name=\"") != 0 ||
                xb_aval(b, lv->tags[j].name ? lv->tags[j].name : "") != 0 ||
                jb_s(b, "\"/>\n") != 0) return -1;
        }
        if (jb_s(b, "</tags>\n</level>\n") != 0) return -1;
    }
    return jb_s(b, "</levels>\n</sdlpopmod_db>\n");
}

static int flush_store(void) {
    JBuf b = {NULL, 0, 0};
    char *tmp_path = NULL;
    int rc = -1;
    if (!g_store_path) return -1;
    if (serialize_store(&b) != 0) goto done;
    tmp_path = (char *)malloc(strlen(g_store_path) + 5);
    if (!tmp_path) goto done;
    snprintf(tmp_path, strlen(g_store_path) + 5, "%s.tmp", g_store_path);
    if (util_write_file(tmp_path, b.buf, b.used) != 0) { free(tmp_path); tmp_path = NULL; goto done; }
#ifdef _WIN32
    if (!MoveFileExA(tmp_path, g_store_path, MOVEFILE_REPLACE_EXISTING)) goto done;
#else
    if (rename(tmp_path, g_store_path) != 0) goto done;
#endif
    rc = 0;
done:
    if (rc != 0 && tmp_path) remove(tmp_path);
    free(b.buf); free(tmp_path); return rc;
}

/* -------------------------------------------------------------------------
 * Public API
 * -------------------------------------------------------------------------*/

int db_open(const char *data_dir) {
    char *xml;
    char *store_dir;
    if (g_open) return 0;
    if (!data_dir) return -1;
    if (util_mkdir_p(data_dir) != 0) return -1;
    free(g_store_path);
    g_store_path = util_path_join(data_dir, "levels/levels.xml");
    if (!g_store_path) return -1;
    store_dir = util_parent_dir(g_store_path);
    if (!store_dir) return -1;
    if (util_mkdir_p(store_dir) != 0) {
        free(store_dir);
        return -1;
    }
    free(store_dir);
    if (util_file_exists(g_store_path)) {
        xml = util_read_file(g_store_path, NULL);
        const int ok = xml && parse_store(xml, strlen(xml)) == 0;
        free(xml);
        if (!ok) { store_reset(); return -1; }
    }
    g_open = 1;
    return 0;
}

void db_close(void) {
    if (!g_open) return;
    lock_acquire();
    store_reset();
    g_open = 0;
    lock_release();
}

int db_migrate(void) { return 0; /* no-op: XML store has no versioned schema */ }

static int catalog_level(JLevel *lv, const JLevel *old, const ModMetadata *m, const char *fetched) {
    lv->id = util_strdup(m->id);
    lv->name = util_strdup(m->name ? m->name : "");
    lv->description = util_strdup(m->description ? m->description : "");
    lv->cheat_code = util_strdup(m->cheat_code ? m->cheat_code : "");
    lv->s_executable_sdlpop = util_strdup(m->s_executable_sdlpop ? m->s_executable_sdlpop : "");
    lv->xml_fetched_at = util_strdup(fetched ? fetched : "");
    if (!lv->id || !lv->name || !lv->description || !lv->cheat_code || !lv->s_executable_sdlpop || !lv->xml_fetched_at)
        return 0;
    lv->pop_version = m->pop_version;
    lv->creation_year = m->creation_year;
    lv->starting_minutes = m->starting_minutes;
    lv->altered_graphics = m->altered_graphics;
    lv->altered_audio = m->altered_audio;
    lv->levels_changed = m->levels_changed;
    lv->n_screenshots = m->n_screenshots;
    lv->enjoyment_score = m->enjoyment_score;
    lv->difficulty_score = m->difficulty_score;
    lv->is_downloaded = old->is_downloaded;
    lv->play_count = old->play_count;
    if (old->downloaded_at && !(lv->downloaded_at = util_strdup(old->downloaded_at))) return 0;
    if (old->extracted_path && !(lv->extracted_path = util_strdup(old->extracted_path))) return 0;
    if (old->last_played_at && !(lv->last_played_at = util_strdup(old->last_played_at))) return 0;
    if (m->authors_count) {
        lv->authors = calloc((size_t)m->authors_count, sizeof *lv->authors);
        if (!lv->authors) return 0;
    }
    for (int j = 0; j < m->authors_count; ++j) {
        lv->authors[j].id = m->authors[j].author_id;
        lv->authors[j].type = m->authors[j].author_type;
        lv->authors[j].name = util_strdup(m->authors[j].author_name ? m->authors[j].author_name : "");
        if (!lv->authors[j].name) return 0;
        ++lv->authors_count;
    }
    if (m->tags_count) {
        lv->tags = calloc((size_t)m->tags_count, sizeof *lv->tags);
        if (!lv->tags) return 0;
    }
    for (int j = 0; j < m->tags_count; ++j) {
        lv->tags[j].id = m->tags[j].tag_id;
        lv->tags[j].name = util_strdup(m->tags[j].tag_name ? m->tags[j].tag_name : "");
        if (!lv->tags[j].name) return 0;
        ++lv->tags_count;
    }
    return 1;
}

int db_upsert_mods(const ModMetadata *mods, int count, const char *xml_fetched_at) {
    if (!g_open || !mods || count < 0) return -1;
    struct change { int index; JLevel old; };
    struct change *changes = calloc((size_t)(count ? count : 1), sizeof *changes);
    if (!changes) return -1;
    int used = 0, ok = 1;
    lock_acquire();
    const int original_count = g_levels_count;
    for (int i = 0; i < count && ok; ++i) {
        const ModMetadata *m = &mods[i];
        if (!m->id || m->pop_version != 1) continue;
        JLevel *lv = ensure_level(m->id);
        if (!lv) { ok = 0; break; }
        struct change *change = &changes[used++];
        change->index = (int)(lv - g_levels);
        change->old = *lv;
        memset(lv, 0, sizeof *lv);
        ok = catalog_level(lv, &change->old, m, xml_fetched_at);
    }
    ok = ok && flush_store() == 0;
    while (used) {
        struct change *change = &changes[--used];
        if (ok) jlevel_free(&change->old);
        else {
            jlevel_free(&g_levels[change->index]);
            g_levels[change->index] = change->old;
        }
    }
    if (!ok) while (g_levels_count > original_count) jlevel_free(&g_levels[--g_levels_count]);
    lock_release();
    free(changes);
    return ok ? 0 : -1;
}

int db_set_setting(const char *key, const char *value) {
    int i;
    if (!g_open || !key) return -1;
    lock_acquire();
    for (i = 0; i < g_settings_count && strcmp(g_settings[i].key, key); ++i) {}
    const int added = i == g_settings_count;
    int ok = 0;
    if (i < MAX_SETTINGS) {
        JSetting next = {added ? util_strdup(key) : g_settings[i].key, value ? util_strdup(value) : NULL};
        if (next.key && (!value || next.value)) {
            JSetting previous = added ? (JSetting){0} : g_settings[i];
            g_settings[i] = next;
            if (added) ++g_settings_count;
            ok = flush_store() == 0;
            if (ok) free(previous.value);
            else {
                if (added) --g_settings_count;
                g_settings[i] = previous;
            }
        }
        if (!ok) { if (added) free(next.key); free(next.value); }
    }
    lock_release();
    return ok ? 0 : -1;
}

char *db_get_setting(const char *key) {
    int i; char *val = NULL;
    if (!g_open || !key) return NULL;
    lock_acquire();
    for (i = 0; i < g_settings_count; ++i) {
        if (strcmp(g_settings[i].key, key) == 0) {
            val = g_settings[i].value ? util_strdup(g_settings[i].value) : NULL;
            break;
        }
    }
    lock_release();
    return val;
}

int db_get_mod(const char *mod_id, ModMetadata *out_mod) {
    int i; const JLevel *lv;
    if (!g_open || !mod_id || !out_mod) return -1;
    lock_acquire();
    lv = find_level(mod_id);
    if (!lv) { lock_release(); return -1; }
    memset(out_mod, 0, sizeof(*out_mod));
    out_mod->id                  = util_strdup(lv->id);
    out_mod->name                = util_strdup(lv->name ? lv->name : "");
    out_mod->pop_version         = lv->pop_version;
    out_mod->creation_year       = lv->creation_year;
    out_mod->description         = util_strdup(lv->description ? lv->description : "");
    out_mod->starting_minutes    = lv->starting_minutes;
    out_mod->cheat_code          = util_strdup(lv->cheat_code ? lv->cheat_code : "");
    out_mod->altered_graphics    = lv->altered_graphics;
    out_mod->altered_audio       = lv->altered_audio;
    out_mod->levels_changed      = lv->levels_changed;
    out_mod->n_screenshots = lv->n_screenshots;
    out_mod->enjoyment_score     = lv->enjoyment_score;
    out_mod->difficulty_score    = lv->difficulty_score;
    out_mod->s_executable_sdlpop = util_strdup(lv->s_executable_sdlpop ? lv->s_executable_sdlpop : "");
    out_mod->authors_count = lv->authors_count;
    if (lv->authors_count > 0) {
        out_mod->authors = (ModAuthor *)calloc((size_t)lv->authors_count, sizeof(ModAuthor));
        if (out_mod->authors) {
            for (i = 0; i < lv->authors_count; ++i) {
                out_mod->authors[i].author_id   = lv->authors[i].id;
                out_mod->authors[i].author_name = util_strdup(lv->authors[i].name ? lv->authors[i].name : "");
                out_mod->authors[i].author_type = lv->authors[i].type;
            }
        }
    }
    out_mod->tags_count = lv->tags_count;
    if (lv->tags_count > 0) {
        out_mod->tags = (ModTag *)calloc((size_t)lv->tags_count, sizeof(ModTag));
        if (out_mod->tags) {
            for (i = 0; i < lv->tags_count; ++i) {
                out_mod->tags[i].tag_id   = lv->tags[i].id;
                out_mod->tags[i].tag_name = util_strdup(lv->tags[i].name ? lv->tags[i].name : "");
            }
        }
    }
    lock_release();
    return out_mod->id ? 0 : -1;
}

int db_get_mod_count(void) {
    int c;
    if (!g_open) return -1;
    lock_acquire(); c = g_levels_count; lock_release();
    return c;
}

/* Build a comma-separated author string, skipping empty / placeholder "?" names. */
static char *build_authors_string(const JLevel *lv) {
    char *buf = NULL; size_t cap = 64, used = 0; int j, first = 1;
    buf = (char *)malloc(cap); if (!buf) return NULL; buf[0] = '\0';
    for (j = 0; j < lv->authors_count; ++j) {
        const char *n = lv->authors[j].name; size_t nlen;
        const char *t; char *nb;
        if (!n || !*n) continue;
        /* skip pure-whitespace or pure-"?" names */
        t = n;
        while (*t != '\0' && (*t == '?' || (unsigned char)*t <= ' ')) {
            ++t;
        }
        if (*t == '\0') continue;
        nlen = strlen(n);
        if (!first) {
            if (used + 2 + nlen + 1 >= cap) {
                nb = (char *)realloc(buf, cap * 2 + nlen + 4);
                if (!nb) { free(buf); return NULL; } buf = nb; cap = cap * 2 + nlen + 4;
            }
            buf[used++] = ','; buf[used++] = ' ';
        }
        if (used + nlen + 1 >= cap) {
            nb = (char *)realloc(buf, cap * 2 + nlen + 4);
            if (!nb) { free(buf); return NULL; } buf = nb; cap = cap * 2 + nlen + 4;
        }
        memcpy(buf + used, n, nlen); used += nlen; buf[used] = '\0'; first = 0;
    }
    return buf;
}

static char *build_tags_string(const JLevel *lv) {
    char *buf = NULL; size_t cap = 64, used = 0; int j, first = 1;
    buf = (char *)malloc(cap); if (!buf) return NULL; buf[0] = '\0';
    for (j = 0; j < lv->tags_count; ++j) {
        const char *n = lv->tags[j].name; size_t nlen; char *nb;
        if (!n || !*n) continue;
        nlen = strlen(n);
        if (!first) {
            if (used + 2 + nlen + 1 >= cap) {
                nb = (char *)realloc(buf, cap * 2 + nlen + 4);
                if (!nb) { free(buf); return NULL; } buf = nb; cap = cap * 2 + nlen + 4;
            }
            buf[used++] = ','; buf[used++] = ' ';
        }
        if (used + nlen + 1 >= cap) {
            nb = (char *)realloc(buf, cap * 2 + nlen + 4);
            if (!nb) { free(buf); return NULL; } buf = nb; cap = cap * 2 + nlen + 4;
        }
        memcpy(buf + used, n, nlen); used += nlen; buf[used] = '\0'; first = 0;
    }
    return buf;
}

/* Case-insensitive substring match. */
static int str_icontains(const char *hay, const char *needle) {
    size_t nlen; const char *h;
    if (!hay || !needle || !*needle) return 1;
    nlen = strlen(needle); h = hay;
    while (*h) {
        size_t i = 0;
        while (i < nlen && tolower((unsigned char)h[i]) == tolower((unsigned char)needle[i])) ++i;
        if (i == nlen) return 1;
        ++h;
    }
    return 0;
}

/* Snapshot copy for sort (shallow: string pointers borrow from g_levels). */
static DbModSort g_sort_for_cmp;

static int level_cmp(const void *a, const void *b) {
    const JLevel *la = (const JLevel *)a;
    const JLevel *lb = (const JLevel *)b;
    switch (g_sort_for_cmp) {
        case DB_MOD_SORT_YEAR:
            if (lb->creation_year != la->creation_year) return lb->creation_year - la->creation_year;
            break;
        case DB_MOD_SORT_ENJOYMENT: {
            double d = lb->enjoyment_score - la->enjoyment_score;
            if (d != 0.0) return d > 0.0 ? 1 : -1;
            break;
        }
        case DB_MOD_SORT_PLAY_COUNT:
            if (lb->play_count != la->play_count) return lb->play_count - la->play_count;
            break;
        case DB_MOD_SORT_LAST_PLAYED: {
            const char *pa = la->last_played_at ? la->last_played_at : "";
            const char *pb = lb->last_played_at ? lb->last_played_at : "";
            int c = strcmp(pb, pa);
            if (c != 0) return c;
            break;
        }
        default: break;
    }
    /* Secondary / primary: name ascending, case-insensitive */
    { const char *na = la->name ? la->name : ""; const char *nb = lb->name ? lb->name : "";
      int i = 0;
      while (na[i] && nb[i]) {
          int ca = tolower((unsigned char)na[i]); int cb = tolower((unsigned char)nb[i]);
          if (ca != cb) return ca - cb; ++i;
      }
      return (unsigned char)na[i] - (unsigned char)nb[i]; }
}

int db_query_mods(const DbModQuery *query, DbModBrowseEntry **out_entries, int *out_count) {
    int i;
    DbModBrowseEntry *entries = NULL;
    int count = 0, capacity = 0;
    JLevel *snapshot = NULL;
    int snap_count = 0;

    if (!g_open || !query || !out_entries || !out_count) return -1;

    lock_acquire();
    if (g_levels_count > 0) {
        snapshot = (JLevel *)malloc((size_t)g_levels_count * sizeof(JLevel));
        if (!snapshot) { lock_release(); return -1; }
        memcpy(snapshot, g_levels, (size_t)g_levels_count * sizeof(JLevel));
        snap_count = g_levels_count;
    }
    /* The sorted records borrow catalog strings until the browse entries own copies. */

    if (snap_count > 0) {
        g_sort_for_cmp = query->sort;
        qsort(snapshot, (size_t)snap_count, sizeof(JLevel), level_cmp);
    }

    for (i = 0; i < snap_count; ++i) {
        const JLevel *lv = &snapshot[i];
        DbModBrowseEntry *entry;
        char *authors_str, *tags_str;
        int j;

        if (query->downloaded_only && lv->is_downloaded != 2) continue;

        if (query->search && *query->search) {
            int found = 0;
            if (str_icontains(lv->name, query->search)) found = 1;
            if (!found && str_icontains(lv->description, query->search)) found = 1;
            if (!found) for (j = 0; j < lv->authors_count && !found; ++j)
                if (str_icontains(lv->authors[j].name, query->search)) found = 1;
            if (!found) for (j = 0; j < lv->tags_count && !found; ++j)
                if (str_icontains(lv->tags[j].name, query->search)) found = 1;
            if (!found) continue;
        }

        if (count == capacity) {
            int nc = capacity == 0 ? 32 : capacity * 2;
            DbModBrowseEntry *ne = (DbModBrowseEntry *)realloc(entries, (size_t)nc * sizeof(*ne));
            if (!ne) { db_free_browse_entries(entries, count); free(snapshot); lock_release(); return -1; }
            entries = ne; capacity = nc;
        }

        authors_str = build_authors_string(lv);
        tags_str    = build_tags_string(lv);

        entry = &entries[count];
        memset(entry, 0, sizeof(*entry));
        entry->id               = util_strdup(lv->id);
        entry->name             = util_strdup(lv->name ? lv->name : "");
        entry->description      = util_strdup(lv->description ? lv->description : "");
        entry->authors          = authors_str ? authors_str : util_strdup("");
        entry->tags             = tags_str    ? tags_str    : util_strdup("");
        entry->extracted_path   = util_strdup(lv->extracted_path ? lv->extracted_path : "");
        entry->last_played_at   = util_strdup(lv->last_played_at ? lv->last_played_at : "");
        entry->pop_version      = lv->pop_version;
        entry->creation_year    = lv->creation_year;
        entry->levels_changed   = lv->levels_changed;
        entry->n_screenshots = lv->n_screenshots;
        entry->altered_graphics = lv->altered_graphics;
        entry->altered_audio    = lv->altered_audio;
        entry->is_downloaded    = lv->is_downloaded;
        entry->play_count       = lv->play_count;
        entry->enjoyment_score  = lv->enjoyment_score;
        entry->difficulty_score = lv->difficulty_score;
        ++count;
    }

    lock_release();
    free(snapshot);
    *out_entries = entries;
    *out_count   = count;
    return 0;
}

void db_free_browse_entries(DbModBrowseEntry *entries, int count) {
    int i;
    if (!entries) return;
    for (i = 0; i < count; ++i) {
        free(entries[i].id);   free(entries[i].name);  free(entries[i].description);
        free(entries[i].authors); free(entries[i].tags);
        free(entries[i].extracted_path);
        free(entries[i].last_played_at);
    }
    free(entries);
}

int db_get_download_state(const char *mod_id, int *out_is_downloaded) {
    JLevel *lv;

    if (!g_open || !mod_id || !out_is_downloaded) {
        return -1;
    }

    lock_acquire();
    lv = find_level(mod_id);
    if (!lv) {
        lock_release();
        return -1;
    }

    *out_is_downloaded = lv->is_downloaded;
    lock_release();
    return 0;
}

int db_mark_downloaded(const char *mod_id, int is_downloaded,
                       const char *downloaded_at, const char *extracted_path) {
    JLevel *lv;
    if (!g_open || !mod_id) return -1;
    lock_acquire();
    lv = find_level(mod_id);
    if (!lv) { lock_release(); return -1; }
    char *date = downloaded_at ? util_strdup(downloaded_at) : NULL;
    char *path = extracted_path ? util_strdup(extracted_path) : NULL;
    int ok = 0;
    if ((!downloaded_at || date) && (!extracted_path || path)) {
        const JLevel before = *lv;
        lv->is_downloaded = is_downloaded;
        lv->downloaded_at = date;
        lv->extracted_path = path;
        ok = flush_store() == 0;
        if (ok) { free(before.downloaded_at); free(before.extracted_path); }
        else *lv = before;
    }
    if (!ok) { free(date); free(path); }
    lock_release();
    return ok ? 0 : -1;
}

int db_record_mod_played(const char *mod_id, const char *played_at) {
    JLevel *lv;
    if (!g_open || !mod_id) return -1;
    lock_acquire();
    lv = find_level(mod_id);
    if (!lv) { lock_release(); return -1; }
    char *date = played_at ? util_strdup(played_at) : NULL;
    char *previous = lv->last_played_at;
    int ok = 0;
    if (!played_at || date) {
        ++lv->play_count;
        lv->last_played_at = date;
        ok = flush_store() == 0;
        if (ok) free(previous);
        else { --lv->play_count; lv->last_played_at = previous; free(date); }
    }
    lock_release();
    return ok ? 0 : -1;
}

int db_count_pending_downloads(void) {
    int i, count = 0;
    if (!g_open) return 0;
    lock_acquire();
    for (i = 0; i < g_levels_count; ++i) count += g_levels[i].is_downloaded != 2;
    lock_release();
    return count;
}

int db_query_pending_download_ids(char ***out_ids, int *out_count) {
    int i, count = 0, capacity = 16;
    char **ids;
    if (!g_open || !out_ids || !out_count) return -1;
    ids = (char **)malloc((size_t)capacity * sizeof(char *));
    if (!ids) return -1;
    lock_acquire();
    for (i = 0; i < g_levels_count; ++i) {
        char **nb;
        if (g_levels[i].is_downloaded == 2) continue;
        if (count == capacity) {
            nb = (char **)realloc(ids, (size_t)(capacity * 2) * sizeof(char *));
            if (!nb) {
                int k; for (k=0;k<count;++k) free(ids[k]); free(ids);
                lock_release(); return -1;
            }
            ids = nb; capacity *= 2;
        }
        ids[count++] = util_strdup(g_levels[i].id);
    }
    lock_release();
    /* Sort oldest-first: creation_year ASC, then id ASC. Simple bubble sort for typical
     * counts; this runs after lock release so g_levels may change but the
     * IDs are already copied. */
    { int a, b;
      for (a = 0; a < count - 1; ++a) {
          for (b = a + 1; b < count; ++b) {
              const JLevel *la, *lb; int swap = 0;
              lock_acquire();
              la = find_level(ids[a]); lb = find_level(ids[b]);
              if (la && lb) {
                  if (la->creation_year > lb->creation_year) swap = 1;
                  else if (la->creation_year == lb->creation_year && strcmp(ids[a], ids[b]) > 0) swap = 1;
              }
              lock_release();
              if (swap) { char *tmp = ids[a]; ids[a] = ids[b]; ids[b] = tmp; }
          }
      }
    }
    *out_ids   = ids;
    *out_count = count;
    return 0;
}

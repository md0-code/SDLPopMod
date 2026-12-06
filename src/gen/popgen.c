/* The level sets popmcp builds (build.py, campaign.py), from the generator in C: a single level as level 2, or a
 * campaign of twelve levels from easy to expert with the scripted events on levels of their own and the ending
 * after them. Each is a folder with data/LEVELS/res20NN.bin written over SDLPoP's own level 2, and its mod.ini. */
#include "popgen.h"
#include "generate.h"
#include "pyrand.h"

#include "../util.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct text { char *s; size_t n, cap; } text;

static void add(text *t, const char *fmt, ...) {
    va_list ap, again;
    va_start(ap, fmt);
    va_copy(again, ap);
    const int len = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (len >= 0 && t->n + (size_t)len + 1 > t->cap) {
        const size_t cap = (t->n + (size_t)len + 1) * 2;
        char *p = realloc(t->s, cap);
        if (p) {
            t->s = p;
            t->cap = cap;
        }
    }
    if (len >= 0 && t->n + (size_t)len + 1 <= t->cap) {
        vsnprintf(t->s + t->n, (size_t)len + 1, fmt, again);
        t->n += (size_t)len;
    }
    va_end(again);
}

static int read_base(const char *data_dir, uint8_t base[LEVEL_SIZE], char *err, size_t errlen) {
    char *path = util_path_join(data_dir, "LEVELS/res2002.bin");
    size_t size = 0;
    char *data = path && util_file_size(path) == LEVEL_SIZE ? util_read_file(path, &size) : NULL;
    free(path);
    if (!data || size != LEVEL_SIZE) {
        free(data);
        snprintf(err, errlen, "SDLPoP's level 2 (data/LEVELS/res2002.bin) is missing");
        return 0;
    }
    memcpy(base, data, LEVEL_SIZE);
    free(data);
    return 1;
}

static int write_level_file(const char *out_dir, int number, const glevel *lv, const uint8_t *base, char *err, size_t errlen) {
    uint8_t payload[LEVEL_SIZE];
    if (!level_encode(lv, base, payload)) { snprintf(err, errlen, "the level's event table overflows"); return 0; }
    char name[48];
    snprintf(name, sizeof name, "data/LEVELS/res%d.bin", 2000 + number);
    char *path = util_path_join(out_dir, name);
    int ok = path && util_write_file(path, (const char *)payload, LEVEL_SIZE) == 0;
    if (!ok) snprintf(err, errlen, "cannot write %s", name);
    free(path);
    return ok;
}

/* _feather_timer: the [Enhancements] lines that make slow fall last its full time with the sound off, all other fixes
 * off (their names read from SDLPoP's shipped SDLPoP.ini). */
static int cmp_str(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

static void feather_timer(text *t, const char *ini) {
    char *keys[256];
    int n = 0;
    keys[n++] = "fix_register_quick_input";
    const size_t size = ini ? strlen(ini) : 0;
    char *copy = malloc(size + 1);
    if (copy) {
        memcpy(copy, ini ? ini : "", size);
        copy[size] = 0;
        int in_section = 0;
        for (char *line = strtok(copy, "\r\n"); line; line = strtok(NULL, "\r\n")) {
            while (*line == ' ' || *line == '\t') ++line;
            char *end = line + strlen(line);
            while (end > line && (end[-1] == ' ' || end[-1] == '\t')) *--end = 0;
            if (line[0] == '[') { in_section = !strcmp(line, "[Enhancements]"); continue; }
            char *eq = strchr(line, '=');
            if (!in_section || !eq || line[0] == ';') continue;
            *eq = 0;
            char *k = eq;
            while (k > line && (k[-1] == ' ' || k[-1] == '\t')) *--k = 0;
            if (!strcmp(line, "use_fixes_and_enhancements")) continue;
            int dup = 0;
            for (int i = 0; i < n && !dup; ++i) dup = !strcmp(keys[i], line);
            if (!dup && n < 256) keys[n++] = line;
        }
    }
    qsort(keys, (size_t)n, sizeof keys[0], cmp_str);
    add(t, "[Enhancements]\nuse_fixes_and_enhancements = true");
    for (int i = 0; i < n; ++i) add(t, "\n%s = %s", keys[i], !strcmp(keys[i], "fix_quicksave_during_feather") ? "true" : "false");
    free(copy);
}

/* feature_ini: the [CustomGameplay] lines that put a level's scripted events on level `number`. */
static void feature_ini(text *t, const gen_result *r, int number) {
    if (r->has_skeleton)
        add(t, "\nskeleton_level = %d\nskeleton_room = %d\nskeleton_trigger_column_1 = %d\nskeleton_trigger_column_2 = %d"
               "\nskeleton_column = %d\nskeleton_row = %d\nskeleton_require_open_level_door = false\nskeleton_skill = %d",
            number, r->skel_room, r->skel_trig1, r->skel_trig2, r->skel_col, r->skel_row, r->skel_skill);
    if (r->has_skeleton || r->skeleton_guards) add(t, "\nskeleton_reappear_room = 255");
    if (r->has_mirror)
        add(t, "\nmirror_level = %d\nmirror_room = %d\nmirror_column = %d\nmirror_row = %d", number, r->mirror_room, r->mirror_col,
            r->mirror_row);
    if (r->has_mouse) add(t, "\nmouse_level = %d\nmouse_room = %d\nmouse_start_x = 190", number, r->mouse_room);
}

static int write_text(const char *out_dir, const char *name, const text *t, char *err, size_t errlen) {
    char *path = util_path_join(out_dir, name);
    int ok = path && util_write_file(path, t->s ? t->s : "", t->n) == 0;
    if (!ok) snprintf(err, errlen, "cannot write %s", name);
    free(path);
    return ok;
}

static int difficulty_of(const char *name) {
    if (!strcmp(name, "easy")) return DIFF_EASY;
    if (!strcmp(name, "hard")) return DIFF_HARD;
    if (!strcmp(name, "expert")) return DIFF_EXPERT;
    return DIFF_NORMAL;
}

int popgen_level(const char *data_dir, const char *ini, const char *out_dir, const char *difficulty, uint64_t seed, char *err,
                 size_t errlen) {
    uint8_t base[LEVEL_SIZE];
    if (!read_base(data_dir, base, err, errlen)) return 0;
    gen_result *r = malloc(sizeof *r);
    if (!r) { snprintf(err, errlen, "out of memory"); return 0; }
    if (!gen_level(seed, difficulty_of(difficulty), 1, 0, 0, r, err, errlen) || !write_level_file(out_dir, 2, &r->level, base, err, errlen)) {
        free(r);
        return 0;
    }
    text t = {0};
    add(&t, "[CustomGameplay]\nuse_custom_options = true\ndrawn_tile_left_level_edge = empty\nhave_sword_from_level = 2");
    feature_ini(&t, r, 2);
    if (r->slow_fall) {
        add(&t, "\n\n");
        feather_timer(&t, ini);
    }
    add(&t, "\n\n[Level 2]\nlevel_type = dungeon\n");
    if (r->skeleton_guards) add(&t, "guard_type = skel\n");
    if (r->guard_hp) add(&t, "guard_hp = %d\n", r->guard_hp);
    add(&t, "; generated by popmcp\n");
    const int ok = write_text(out_dir, "mod.ini", &t, err, errlen);
    free(t.s);
    free(r);
    return ok;
}

/* --- campaigns ----------------------------------------------------------------------------------------------------- */

#define LEVELS 12
#define FINALE (LEVELS + 1)
#define MIN_RUN 3

/* _compositions(12) with at least two runs, in Python's order: runs of at least MIN_RUN levels. */
typedef struct runs { int len[4], n; } runs;

static void compositions(int total, int *prefix, int depth, runs *out, int *count) {
    if (!total) {
        if (*count < 64) {
            out[*count].n = depth;
            for (int i = 0; i < depth; ++i) out[*count].len[i] = prefix[i];
            ++*count;
        }
        return;
    }
    for (int first = MIN_RUN; first <= total; ++first) {
        if (depth >= 4) return;
        prefix[depth] = first;
        compositions(total - first, prefix, depth + 1, out, count);
    }
}

static void finale(glevel *lv) {
    memset(lv, 0, sizeof *lv);
    lv->nrooms = 2;
    for (int i = 0; i < 2; ++i) {
        groom *r = &lv->own_rooms[i];
        r->id = i + 1;
        r->map_x = i;
        for (int k = 0; k < 10; ++k) r->tiles[k] = T_WALL, r->tiles[10 + k] = T_EMPTY, r->tiles[20 + k] = T_FLOOR;
        r->tiles[i == 0 ? 20 : 29] = T_WALL;
        if (i == 0) r->links[SIDE_RIGHT] = 2;
        else r->links[SIDE_LEFT] = 1;
        lv->rooms[i] = r;
    }
    lv->start = (gpoint){1, 2, 5};
    lv->start_left = 0;
}

int popgen_campaign(const char *data_dir, const char *ini, const char *out_dir, uint64_t seed, int minutes, char *err,
                    size_t errlen) {
    static const int DIFFICULTIES[LEVELS] = {DIFF_EASY, DIFF_NORMAL, DIFF_NORMAL, DIFF_NORMAL, DIFF_NORMAL, DIFF_HARD,
                                             DIFF_HARD, DIFF_HARD, DIFF_HARD, DIFF_HARD, DIFF_HARD, DIFF_EXPERT};
    uint8_t base[LEVEL_SIZE];
    if (!read_base(data_dir, base, err, errlen)) return 0;
    char label[64];
    snprintf(label, sizeof label, "campaign:%llu", (unsigned long long)seed);
    pyrand rng;
    pyrand_seed_str(&rng, label);
    runs splits[64];
    int nsplits = 0, prefix[4];
    compositions(LEVELS, prefix, 0, splits, &nsplits);
    int kept = 0;
    for (int i = 0; i < nsplits; ++i)
        if (splits[i].n >= 2) splits[kept++] = splits[i];
    const runs chosen = splits[pyrand_below(&rng, (uint32_t)kept)];
    int palace[LEVELS + 1], at = 1;
    for (int r = 0; r < chosen.n; ++r)
        for (int k = 0; k < chosen.len[r]; ++k) palace[at++] = r % 2;
    unsigned features[LEVELS + 1] = {0};
    const int skeleton = 2 + (int)pyrand_below(&rng, 3), mirror = 4 + (int)pyrand_below(&rng, 4), mouse = 8 + (int)pyrand_below(&rng, 4);
    static const int GUARD_RANGE[9] = {3, 4, 5, 6, 7, 8, 9, 10, 11};
    int guards[2];
    pyrand_sample(&rng, GUARD_RANGE, 9, 2, sizeof(int), guards);
    features[skeleton] |= FEAT_SKELETON;
    features[mirror] |= FEAT_MIRROR;
    features[mouse] |= FEAT_MOUSE;
    features[guards[0]] |= FEAT_SKELETON_GUARDS;
    features[guards[1]] |= FEAT_SKELETON_GUARDS;

    gen_result *results = calloc(LEVELS + 1, sizeof *results);
    if (!results) { snprintf(err, errlen, "out of memory"); return 0; }
    for (int number = 1; number <= LEVELS; ++number) {
        const int armed = number > 1;
        const uint32_t skip = number == 12 ? 1u << 15 : 0;
        int have = 0;
        char last_error[256] = "";
        for (int attempt = 0; attempt < 10; ++attempt) {
            const uint64_t level_seed = seed * 1000 + (uint64_t)number * 10 + (uint64_t)attempt;
            if (!gen_level(level_seed, DIFFICULTIES[number - 1], armed, skip, features[number], &results[number], last_error, sizeof last_error)) {
                have = 0;
                continue;
            }
            have = 1;
            int guarded = 0;
            for (int i = 0; i < results[number].level.nrooms; ++i) guarded |= results[number].level.rooms[i]->has_guard;
            if (armed || guarded) break;
        }
        if (!have) {
            snprintf(err, errlen, "level %d could not be generated: %s", number, last_error);
            free(results);
            return 0;
        }
    }
    int feather = 0;
    text scripted = {0}, sections = {0};
    for (int number = 1; number <= LEVELS; ++number) {
        const gen_result *r = &results[number];
        if (!write_level_file(out_dir, number, &r->level, base, err, errlen)) { free(results); free(scripted.s); free(sections.s); return 0; }
        feather |= r->slow_fall;
        feature_ini(&scripted, r, number);
        add(&sections, "[Level %d]\nlevel_type = %s\nlevel_color = 0\nguard_type = %s\nentry_pose = turning\nseamless_exit = -1",
            number, palace[number] ? "palace" : "dungeon", r->skeleton_guards ? "skel" : "guard");
        if (r->guard_hp) add(&sections, "\nguard_hp = %d", r->guard_hp);
        add(&sections, "\n\n");
    }
    glevel *end = malloc(sizeof *end);
    if (!end) { free(results); free(scripted.s); free(sections.s); snprintf(err, errlen, "out of memory"); return 0; }
    finale(end);
    const int ok_finale = write_level_file(out_dir, FINALE, end, base, err, errlen);
    free(end);
    if (!ok_finale) { free(results); free(scripted.s); free(sections.s); return 0; }
    add(&sections, "[Level %d]\nlevel_type = %s\nlevel_color = 0\nguard_type = none\nentry_pose = running\nseamless_exit = -1", FINALE,
        palace[LEVELS] ? "palace" : "dungeon");

    /* The scripted lines once each, in order; the engine's own events on levels the campaign does not use are off. */
    text options = {0};
    add(&options, "[CustomGameplay]\nuse_custom_options = true\nfirst_level = 1\nstart_minutes_left = %d\nhave_sword_from_level = 2"
                  "\ndrawn_tile_left_level_edge = empty\nwin_level = %d\nwin_room = 2\nhide_level_number_from_level = %d",
        minutes, FINALE, FINALE);
    static const char *const NEVER[] = {"checkpoint_level", "skeleton_level", "mirror_level", "shadow_steal_level", "shadow_step_level",
                                        "falling_exit_level", "falling_entry_level", "mouse_level", "loose_tiles_level", "jaffar_victory_level"};
    char *lines[256];
    int nl = 0;
    for (char *line = scripted.s ? strtok(scripted.s, "\n") : NULL; line; line = strtok(NULL, "\n")) {
        int dup = 0;
        for (int i = 0; i < nl && !dup; ++i) dup = !strcmp(lines[i], line);
        if (!dup && nl < 256) lines[nl++] = line;
    }
    for (size_t k = 0; k < sizeof NEVER / sizeof NEVER[0]; ++k) {
        int used = 0;
        const size_t len = strlen(NEVER[k]);
        for (int i = 0; i < nl && !used; ++i) used = !strncmp(lines[i], NEVER[k], len) && !strncmp(lines[i] + len, " = ", 3);
        if (!used) add(&options, "\n%s = never", NEVER[k]);
    }
    for (int i = 0; i < nl; ++i) add(&options, "\n%s", lines[i]);
    if (feather) {
        add(&options, "\n\n");
        feather_timer(&options, ini);
    }
    add(&options, "\n\n%s\n; generated by popmcp\n", sections.s ? sections.s : "");
    const int ok = write_text(out_dir, "mod.ini", &options, err, errlen);
    free(options.s);
    free(scripted.s);
    free(sections.s);
    free(results);
    return ok;
}

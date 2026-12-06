/* The first half of generate.py in C: the difficulty profile, the topology of rooms and branches, the marks on
 * rooms, the ports between them, each room's terrain profile, and the challenges, gates and guards planned on it.
 * Every random draw is the one Python makes, in the same order. */
#include "internal.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const int SPACING[5] = {2, 2, 4, 2, 2};       /* switch trap jam nested loop */
const int GATE_REACH[5] = {1, 1, 3, 1, 1};

void gen_fail(gen *g, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g->error, sizeof g->error, fmt, ap);
    va_end(ap);
    longjmp(g->try_top->jb, 1);
}

int pick(gen *g, span2 s) { return pyrand_randint(&g->rng, s.lo, s.hi); }

/* --- CPython's set of small integers -------------------------------------------------------------------------------- */

void pyset_clear(pyset *s) {
    s->size = 8;
    s->used = s->fill = 0;
    for (int i = 0; i < 64; ++i) s->slot[i] = -1;
}

static void insert_clean(int *slots, int size, int v) {
    const unsigned mask = (unsigned)size - 1;
    unsigned perturb = (unsigned)v, i = (unsigned)v & mask;
    for (;;) {
        if (slots[i] < 0) { slots[i] = v; return; }
        if (i + 9 <= mask)
            for (int j = 0; j < 9; ++j)
                if (slots[i + 1 + (unsigned)j] < 0) { slots[i + 1 + (unsigned)j] = v; return; }
        perturb >>= 5;
        i = (i * 5 + 1 + perturb) & mask;
    }
}

void pyset_add(pyset *s, int v) {
    if (!s->size) pyset_clear(s);
    const unsigned mask = (unsigned)s->size - 1;
    unsigned perturb = (unsigned)v, i = (unsigned)v & mask;
    for (;;) {
        const unsigned probes = i + 9 <= mask ? 9 : 0;
        for (unsigned k = 0; k <= probes; ++k) {
            const int at = s->slot[i + k];
            if (at < 0) {
                s->slot[i + k] = v;
                ++s->fill;
                ++s->used;
                if ((unsigned)s->fill * 5 >= mask * 3) {
                    int size = 8;
                    while (size <= s->used * 4) size <<= 1;
                    int fresh[64];
                    for (int x = 0; x < 64; ++x) fresh[x] = -1;
                    for (int x = 0; x < s->size; ++x)
                        if (s->slot[x] >= 0) insert_clean(fresh, size, s->slot[x]);
                    memcpy(s->slot, fresh, sizeof fresh);
                    s->size = size;
                }
                return;
            }
            if (at == v) return;
        }
        perturb >>= 5;
        i = (i * 5 + 1 + perturb) & mask;
    }
}

int pyset_has(const pyset *s, int v) {
    for (int i = 0; i < s->size; ++i)
        if (s->slot[i] == v) return 1;
    return 0;
}

int pyset_list(const pyset *s, int *out) {
    int n = 0;
    for (int i = 0; i < s->size; ++i)
        if (s->slot[i] >= 0) out[n++] = s->slot[i];
    return n;
}

/* --- the profile --------------------------------------------------------------------------------------------------- */

static const profile PRESETS[4] = {
    {DIFF_EASY, FLAVOR_BALANCED, {14, 17}, {2, 2}, {1, 1}, {1, 2}, {0, 1}, {0.34, 0.60}, {0, 1}, {0, 1}, {0, 0},
     0.3, 0.25, 0.06, {0, 1}, 0, {1, 2, 3}, 3, 0.5, 3, 0, 2, 0, 0.12, {2, 3}, 2, {3, 4}, 2, 3, 1.0, {0, 0},
     LIFE_TREASURE, {0, 0}, 0, 1.0, {2.0, 4.0, 3.0}, 0.25, {0, 0}, {1, 1}, {2, 3}},
    {DIFF_NORMAL, FLAVOR_BALANCED, {18, 21}, {3, 3}, {1, 1}, {1, 2}, {1, 1}, {0.50, 0.68}, {1, 2}, {1, 1}, {0, 1},
     0.45, 0.3, 0.1, {0, 1}, 0, {1, 2, 3}, 3, 0.7, 2, 1, 4, 0, 0.15, {3, 4, 5, 6}, 4, {5, 6}, 2, 4, 0.7, {0, 1},
     LIFE_TREASURE, {0, 1}, 0, 1.2, {2.0, 5.0, 2.5}, 0.35, {1, 1}, {1, 1}, {2, 4}},
    {DIFF_HARD, FLAVOR_BALANCED, {22, 23}, {3, 3}, {1, 2}, {1, 1}, {0, 1}, {0.58, 0.72}, {2, 3}, {1, 1}, {0, 1},
     0.6, 0.4, 0.15, {1, 2}, 1, {2, 3}, 2, 0.85, 2, 1, 4, 1, 0.18, {4, 5, 6}, 3, {9, 10, 11}, 3, 5, 0.5, {1, 2},
     LIFE_SECRET, {1, 1}, 1, 1.4, {2.0, 6.0, 2.0}, 0.45, {1, 1}, {1, 1}, {3, 4}},
    {DIFF_EXPERT, FLAVOR_BALANCED, {23, 24}, {3, 3}, {1, 2}, {1, 1}, {0, 1}, {0.64, 0.745}, {2, 3}, {1, 1}, {0, 1},
     0.65, 0.45, 0.18, {1, 2}, 1, {2, 3}, 2, 0.95, 2, 1, 4, 1, 0.20, {5, 6, 7}, 3, {10, 11}, 2, 6, 0.35, {2, 3},
     LIFE_SECRET, {1, 1}, 1, 1.4, {2.0, 6.0, 2.0}, 0.5, {1, 1}, {1, 1}, {4, 4}},
};

void make_profile(profile *p, int difficulty, uint64_t seed) {
    char label[64];
    snprintf(label, sizeof label, "%llu:profile", (unsigned long long)seed);
    pyrand rng;
    pyrand_seed_str(&rng, label);
    static const double FLAVOR_WEIGHTS[5] = {4, 1.5, 1.5, 1.5, 1.5};
    const int flavor = pyrand_choices(&rng, FLAVOR_WEIGHTS, 5);
    *p = PRESETS[difficulty];
    p->flavor = flavor;
    const profile *base = &PRESETS[difficulty];
    switch (flavor) {
    case FLAVOR_GAUNTLET:
        p->loose = base->loose * 1.3; p->spikes = base->spikes * 1.3; p->chompers = base->chompers * 1.5;
        p->guards = base->guards * 0.7; p->jump_rooms = base->jump_rooms * 1.3;
        break;
    case FLAVOR_LABYRINTH:
        p->loose = base->loose * 0.8; p->spikes = base->spikes * 0.8; p->chompers = base->chompers * 0.8;
        p->guards = base->guards * 0.9;
        p->gate_puzzles.lo += 1; p->gate_puzzles.hi += 1; p->detour.lo += 1; p->detour.hi += 1;
        p->exit_detour.lo += 1; p->exit_detour.hi += 1; p->nested.lo += 1; p->nested.hi += 1;
        break;
    case FLAVOR_DUEL:
        p->loose = base->loose * 0.7; p->spikes = base->spikes * 0.7; p->chompers = base->chompers * 0.7;
        p->guards = base->guards * 1.8; p->jump_rooms = base->jump_rooms * 0.7;
        for (int i = 0; i < p->nguard_skills; ++i) p->guard_skills[i] = base->guard_skills[i] + 1 < 7 ? base->guard_skills[i] + 1 : 7;
        break;
    case FLAVOR_TOWER:
        p->vertical = base->vertical * 2.0; p->chompers = base->chompers * 0.8;
        if (difficulty != DIFF_EASY) { p->hidden_routes.lo += 1; p->hidden_routes.hi += 1; }
        break;
    default: break;
    }
    double *jittered[7] = {&p->loose, &p->spikes, &p->chompers, &p->guards, &p->heal_per_6, &p->vertical, &p->jump_rooms};
    for (int i = 0; i < 7; ++i) *jittered[i] = py_round(*jittered[i] * pyrand_uniform(&rng, 0.85, 1.15), 3);
}

unsigned profile_moves(const profile *p) {
    unsigned m = BASE_MOVES;
    if (p->min_runup) m |= MOVE(MV_JUMP3);
    if (p->grabs) m |= MOVE(MV_GRAB3) | MOVE(MV_GRABDOWN) | MOVE(MV_HANGGRAB);
    if (p->jump_down) m |= MOVE(MV_JUMPDOWN);
    return m;
}

int profile_gate_frames(const profile *p) {
    const long r = py_round_int(GATE_WINDOW * p->timing[1]) + 25;
    const long v = r > 100 ? r : 100;
    return (int)(v < GATE_FRAMES ? v : GATE_FRAMES);
}

/* --- cells ---------------------------------------------------------------------------------------------------------- */

static const int DX[SIDES] = {-1, 1, 0, 0}, DY[SIDES] = {0, 0, -1, 1};
static const int OPP[SIDES] = {SIDE_RIGHT, SIDE_LEFT, SIDE_DOWN, SIDE_UP};

static void cell_init(cell *n, int index, int x, int y, int is_main) {
    memset(n, 0, sizeof *n);
    n->index = index;
    n->x = x;
    n->y = y;
    n->is_main = is_main;
    n->attach = -1;
    n->branch = -1;
    for (int s = 0; s < SIDES; ++s) n->ports[s] = -1;
    for (int c = 0; c < 10; ++c) n->fixed[c] = n->rows[c] = -1;
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 10; ++c) n->mods[r][c] = -1;
    pyset_clear(&n->waypoints);
    n->switch_col = n->potion_col = n->hint_col = n->objective_col = -1;
    n->skeleton_col = n->pit_col = -1;
    n->role = is_main ? ROLE_MAIN : ROLE_BRANCH;
}

int link_get(const cell *n, int side) {
    for (int i = 0; i < n->nlinks; ++i)
        if (n->link_side[i] == side) return n->link_target[i];
    return -1;
}

int link_side_of(const cell *n, int target) {
    for (int i = 0; i < n->nlinks; ++i)
        if (n->link_target[i] == target) return n->link_side[i];
    return -1;
}

static void link_set(cell *n, int side, int target) {
    for (int i = 0; i < n->nlinks; ++i)
        if (n->link_side[i] == side) { n->link_target[i] = target; return; }
    n->link_side[n->nlinks] = side;
    n->link_target[n->nlinks++] = target;
}

static void link_cells(cell *a, cell *b) {
    for (int s = 0; s < SIDES; ++s)
        if (a->x + DX[s] == b->x && a->y + DY[s] == b->y) {
            link_set(a, s, b->index);
            link_set(b, OPP[s], a->index);
            return;
        }
}

colset port_cols(const cell *n) {
    colset s = 0;
    if (n->ports[SIDE_LEFT] >= 0) s |= cbit(0);
    if (n->ports[SIDE_RIGHT] >= 0) s |= cbit(9);
    for (int side = SIDE_UP; side <= SIDE_DOWN; ++side)
        if (n->ports[side] >= 0) s |= cbit(n->ports[side] - 1) | cbit(n->ports[side]) | cbit(n->ports[side] + 1);
    return s;
}

int port_col(const cell *n, int other) {
    const int side = link_side_of(n, other);
    if (side == SIDE_LEFT) return 0;
    if (side == SIDE_RIGHT) return 9;
    return side >= 0 && n->ports[side] >= 0 ? n->ports[side] : 0;
}

int entry_col(const cell *n) {
    for (int i = 0; i < n->nlinks; ++i)
        if (n->link_target[i] < n->index) return port_col(n, n->link_target[i]);
    int lowest = 1 << 30;
    for (int i = 0; i < n->nlinks; ++i)
        if (n->link_target[i] < lowest) lowest = n->link_target[i];
    return port_col(n, lowest);
}

static int cmp_int(const void *a, const void *b) { return *(const int *)a - *(const int *)b; }

int onward(const gen *g, const cell *n, int *out) {
    (void)g;
    int k = 0;
    for (int i = 0; i < n->nlinks; ++i)
        if (n->link_target[i] > n->index) out[k++] = n->link_target[i];
    qsort(out, (size_t)k, sizeof *out, cmp_int);
    return k;
}

void span_of(const cell *n, int *lo, int *hi) {
    *lo = link_get(n, SIDE_LEFT) >= 0 ? 0 : 1;
    *hi = link_get(n, SIDE_RIGHT) >= 0 ? 9 : 8;
}

/* --- the route walk and the branches -------------------------------------------------------------------------------- */

typedef struct xy { int x, y; } xy;

static int occupied_has(const xy *cells, int n, int x, int y) {
    for (int i = 0; i < n; ++i)
        if (cells[i].x == x && cells[i].y == y) return 1;
    return 0;
}

/* _walk: the main route over map cells; 0 when it boxes itself in. */
static int walk(gen *g, int length, int branching, double vertical, xy *cells) {
    int n = 1;
    cells[0] = (xy){0, 0};
    int heading = 1;
    if (branching) heading = pyrand_below(&g->rng, 2) ? 1 : -1;
    int level_run = 0, steps = 0, last_dy = 0;
    while (n < length) {
        const int x = cells[n - 1].x, y = cells[n - 1].y;
        xy opt[3];
        int dys[3], no = 0;
        double w[3];
        if (!occupied_has(cells, n, x + heading, y)) { opt[no] = (xy){x + heading, y}; dys[no] = 0; w[no++] = 4.0; }
        if (branching && steps < 2) {
            static const int DYS[2] = {1, -1};
            static const double WS[2] = {1.0, 0.7};
            for (int k = 0; k < 2; ++k) {
                const int dy = DYS[k];
                if ((steps && dy != last_dy) || occupied_has(cells, n, x, y + dy)) continue;
                const double boost = 1 + 0.5 * (level_run - 2 > 0 ? level_run - 2 : 0);
                opt[no] = (xy){x, y + dy};
                dys[no] = dy;
                w[no++] = vertical * boost * (level_run > 1 ? WS[k] : WS[k] * 0.3);
            }
        }
        if (!no) return 0;
        const int c = pyrand_choices(&g->rng, w, no);
        cells[n++] = opt[c];
        if (dys[c]) {
            steps += 1;
            last_dy = dys[c];
            level_run = 0;
            if (pyrand_random(&g->rng) < 0.3) heading = -heading;
        } else {
            steps = 0;
            level_run += 1;
        }
    }
    return 1;
}

static int crossings(const xy *cells, int n) {
    int count = 0;
    for (int i = 1; i + 1 < n; ++i) {
        const xy p = cells[i - 1], c = cells[i], q = cells[i + 1];
        if (p.y == c.y && c.y == q.y && ((p.x == c.x - 1 && q.x == c.x + 1) || (p.x == c.x + 1 && q.x == c.x - 1)) &&
            (!occupied_has(cells, n, c.x, c.y - 1) || !occupied_has(cells, n, c.x, c.y + 1)))
            ++count;
    }
    return count;
}

/* list.remove(found[-1]): the first branch equal to the last one found (equal while unattached: kind and size). */
static void remove_equal(branch *list, int *n, int last) {
    int at = last;
    for (int i = 0; i < *n; ++i)
        if (list[i].kind == list[last].kind && list[i].size == list[last].size) { at = i; break; }
    memmove(&list[at], &list[at + 1], sizeof list[0] * (size_t)(*n - at - 1));
    --*n;
}

/* _plan: the main route's length and the branches the room budget allows. */
static int plan(gen *g, int room_count, int branching) {
    profile *p = &g->prof;
    g->nbranches = 0;
    if (!branching) return room_count;
    const int gates = room_count >= 6 ? pick(g, p->gate_puzzles) : 0;
    int special[16], ns = 0;
    const int nested = pick(g, p->nested), jams = pick(g, p->jams), traps = pick(g, p->trap_gates);
    for (int i = 0; i < nested; ++i) special[ns++] = B_NESTED;
    for (int i = 0; i < jams; ++i) special[ns++] = B_JAM;
    for (int i = 0; i < traps; ++i) special[ns++] = B_TRAP;
    pyrand_shuffle(&g->rng, special, ns, sizeof(int));
    int list[32], nl = 0;
    const int loops = pick(g, p->loops);
    for (int i = 0; i < loops; ++i) list[nl++] = B_LOOP;
    for (int i = 0; i < ns; ++i) list[nl++] = special[i];
    for (int i = 0; i < gates; ++i) list[nl++] = B_SWITCH;
    int kinds[16], nk = gates < nl ? gates : nl;
    for (int i = 0; i < nk; ++i) kinds[i] = list[i];
    pyrand_shuffle(&g->rng, kinds, nk, sizeof(int));
    branch puzzles[16], extras[16];
    int np = 0, ne = 0;
    for (int i = 0; i < nk; ++i) {
        const int detour = pick(g, p->detour), loop_size = pick(g, p->loop_len);
        int size = detour < 2 ? detour : 2;
        if (kinds[i] == B_NESTED) size = 3;
        else if (kinds[i] == B_LOOP) size = loop_size - loop_size % 2 > 2 ? loop_size - loop_size % 2 : 2;
        memset(&puzzles[np], 0, sizeof puzzles[np]);
        puzzles[np].kind = kinds[i];
        puzzles[np++].size = size;
    }
    const int exit_size = room_count >= 7 ? pick(g, p->exit_detour) : 0;
#define EXTRA(k, s) do { memset(&extras[ne], 0, sizeof extras[ne]); extras[ne].kind = (k); extras[ne++].size = (s); } while (0)
    if (exit_size) EXTRA(B_EXIT, exit_size);
    const int secrets = pick(g, p->secrets);
    for (int i = 0; i < secrets; ++i) EXTRA(B_SECRET, 1);
    if (!p->hidden_mandatory) {
        const int hidden = pick(g, p->hidden_routes);
        for (int i = 0; i < hidden; ++i) EXTRA(B_HIDDEN, 1);
    }
    if (p->feather) EXTRA(B_RETURN, 4);
    const int treasures = room_count < 9 ? 0 : (room_count >= 13 ? 2 : 1);
    const int t = treasures - (p->feather ? 2 : 0);
    for (int i = 0; i < (t > 0 ? t : 0); ++i) EXTRA(B_TREASURE, 1);
    const int life_room = p->life == LIFE_TREASURE ? B_TREASURE : p->life == LIFE_SECRET ? B_SECRET : -1;
    for (;;) {
        int sizes = 0, exit_branch = 0, spacing = 0;
        for (int i = 0; i < np; ++i) sizes += puzzles[i].size, spacing += SPACING[puzzles[i].kind];
        for (int i = 0; i < ne; ++i) sizes += extras[i].size, exit_branch |= extras[i].kind == B_EXIT;
        const int main = room_count - sizes;
        int need = 1 + spacing + (exit_branch ? 2 : 0) + (np + 1) / 2;
        if (need < 4) need = 4;
        if (main >= need && main - 2 >= np + ne) {
            for (int i = 0; i < np; ++i) g->branches[g->nbranches++] = puzzles[i];
            for (int i = 0; i < ne; ++i) g->branches[g->nbranches++] = extras[i];
            return main;
        }
        int changed = 0;
        for (int step = 0; step < 16 && !changed; ++step) {
            int kind = -1, keep = 0, last = -1, count = 0;
            switch (step) {
            case 0: kind = B_TREASURE; keep = life_room == B_TREASURE ? 1 : 0; break;
            case 1: /* drop_puzzle("switch", 2) */
                for (int i = 0; i < np; ++i) if (puzzles[i].kind == B_SWITCH) { last = i; ++count; }
                if (count > 2) { remove_equal(puzzles, &np, last); changed = 1; }
                continue;
            case 2: case 7: { /* shrink_exit(2), shrink_exit(1) */
                const int least = step == 2 ? 2 : 1;
                for (int i = 0; i < ne; ++i)
                    if (extras[i].kind == B_EXIT) {
                        if (extras[i].size > least) { extras[i].size -= 1; changed = 1; }
                        break;
                    }
                continue;
            }
            case 3: /* drop_puzzle("trap", 1) */
                for (int i = 0; i < np; ++i) if (puzzles[i].kind == B_TRAP) { last = i; ++count; }
                if (count > 1) { remove_equal(puzzles, &np, last); changed = 1; }
                continue;
            case 4: kind = B_HIDDEN; break;
            case 5: kind = B_SECRET; keep = life_room == B_SECRET ? 1 : 0; break;
            case 6: kind = B_TREASURE; break;
            case 8: case 9: case 10: { /* simplify("jam"), ("nested"), ("loop") */
                const int which = step == 8 ? B_JAM : step == 9 ? B_NESTED : B_LOOP;
                for (int i = 0; i < np; ++i)
                    if (puzzles[i].kind == which) { puzzles[i].kind = B_SWITCH; puzzles[i].size = 1; changed = 1; break; }
                continue;
            }
            case 11: kind = B_RETURN; break;
            case 12: kind = B_SECRET; break;
            case 13: case 15: { /* drop_puzzle(None, 1), drop_puzzle(None, 0) */
                const int k2 = step == 13 ? 1 : 0;
                if (np > k2) { remove_equal(puzzles, &np, np - 1); changed = 1; }
                continue;
            }
            case 14: kind = B_EXIT; break;
            default: break;
            }
            for (int i = 0; i < ne; ++i) if (extras[i].kind == kind) { last = i; ++count; }
            if (count > keep) {
                remove_equal(extras, &ne, last);
                changed = 1;
            }
        }
        if (!changed) return room_count;
    }
#undef EXTRA
}

typedef struct attach_ctx {
    gen *g;
    xy occupied[64];
    int nocc;
    uint32_t attached;
    int budget;
} attach_ctx;

static int free_cells(const attach_ctx *a, int x, int y, unsigned sides_mask, int *sides, xy *out) {
    int n = 0;
    for (int s = 0; s < SIDES; ++s) {
        if (!(sides_mask & (1u << s))) continue;
        const int cx = x + DX[s], cy = y + DY[s];
        if (occupied_has(a->occupied, a->nocc, cx, cy)) continue;
        if (sides) sides[n] = s;
        out[n++] = (xy){cx, cy};
    }
    return n;
}

#define ALL_SIDES 15u
#define HORIZONTAL ((1u << SIDE_LEFT) | (1u << SIDE_RIGHT))
#define VERTICAL ((1u << SIDE_UP) | (1u << SIDE_DOWN))

static double side_weight(const gen *g, int side, int uphill) {
    if (uphill) return side == SIDE_UP ? 4.0 : side == SIDE_DOWN ? 0.3 : 1.0;
    return side == SIDE_UP || side == SIDE_DOWN ? g->prof.vertical : 1.0;
}

static cell *new_cell(attach_ctx *a, int x, int y, int parent, int b) {
    gen *g = a->g;
    cell *n = &g->nodes[g->nnodes];
    cell_init(n, g->nnodes++, x, y, 0);
    n->attach = parent;
    n->branch = b;
    a->occupied[a->nocc++] = (xy){x, y};
    link_cells(&g->nodes[parent], n);
    return n;
}

static void grow(attach_ctx *a, int b, int parent, xy c, int size, int uphill, int *out, int *nout) {
    gen *g = a->g;
    *nout = 0;
    for (int step = 0; step < size; ++step) {
        cell *n = new_cell(a, c.x, c.y, parent, b);
        out[(*nout)++] = n->index;
        parent = n->index;
        if (step + 1 < size) {
            xy opt[4];
            int sides[4];
            const int no = free_cells(a, c.x, c.y, ALL_SIDES, sides, opt);
            if (!no) gen_fail(g, "side branch is boxed in");
            double w[4];
            for (int i = 0; i < no; ++i) w[i] = side_weight(g, sides[i], uphill);
            c = opt[pyrand_choices(&g->rng, w, no)];
        }
    }
}

typedef struct loop_search { attach_ctx *a; xy target; int length, steps; xy path[32]; } loop_search;

static int in_path(const xy *path, int n, xy c) {
    for (int i = 0; i < n; ++i)
        if (path[i].x == c.x && path[i].y == c.y) return 1;
    return 0;
}

static int loop_walk(loop_search *s, xy *path, int n, xy *found, int *nfound) {
    if (++s->steps > 4000) return 0;
    if (path[n - 1].x == s->target.x && path[n - 1].y == s->target.y) {
        memcpy(found, path, sizeof *path * (size_t)n);
        *nfound = n;
        return 1;
    }
    if (n >= s->length) return 0;
    xy opt[4];
    int sides[4];
    const int no = free_cells(s->a, path[n - 1].x, path[n - 1].y, ALL_SIDES, sides, opt);
    xy cand[4];
    double key[4];
    int nc = 0;
    for (int i = 0; i < no; ++i) {
        if (in_path(path, n, opt[i])) continue;
        cand[nc] = opt[i];
        const int sideways = sides[i] == SIDE_LEFT || sides[i] == SIDE_RIGHT;
        key[nc++] = pow(pyrand_random(&s->a->g->rng), sideways ? 1.0 / 3 : 1.0);
    }
    /* sort by key, descending, stable */
    for (int i = 1; i < nc; ++i) {
        const xy cv = cand[i];
        const double kv = key[i];
        int j = i - 1;
        while (j >= 0 && key[j] < kv) { cand[j + 1] = cand[j]; key[j + 1] = key[j]; --j; }
        cand[j + 1] = cv;
        key[j + 1] = kv;
    }
    for (int i = 0; i < nc; ++i) {
        const xy c = cand[i];
        if (c.x == s->target.x && c.y == s->target.y && n + 1 < s->length) continue;
        if (abs(c.x - s->target.x) + abs(c.y - s->target.y) > s->length - n - 1) continue;
        path[n] = c;
        if (loop_walk(s, path, n + 1, found, nfound)) return 1;
    }
    return 0;
}

/* loop_path: rooms from one of the starts round to the target, of exactly `length` rooms; 0 when none. */
static int loop_path(attach_ctx *a, const xy *starts, int nstarts, xy target, int length, xy *out, int *nout) {
    gen *g = a->g;
    loop_search s = {a, target, length, 0, {{0, 0}}};
    xy best[32], found[32], path[32];
    int nbest = 0, nfound = 0;
    const int tries = g->prof.feather || g->prof.double_drops.hi ? 6 : 1;
    for (int t = 0; t < tries; ++t) {
        for (int i = 0; i < nstarts; ++i) {
            s.steps = 0;
            path[0] = starts[i];
            if (loop_walk(&s, path, 1, found, &nfound)) {
                if (!nbest) { memcpy(best, found, sizeof *found * (size_t)nfound); nbest = nfound; }
                for (int k = 0; k + 2 < nfound; ++k)
                    if (found[k + 1].y == found[k].y + 1) {
                        memcpy(out, found, sizeof *found * (size_t)nfound);
                        *nout = nfound;
                        return 1;
                    }
            }
        }
        if (nbest && !(g->prof.feather || g->prof.double_drops.hi)) break;
    }
    if (!nbest) return 0;
    memcpy(out, best, sizeof *best * (size_t)nbest);
    *nout = nbest;
    return 1;
}

static int open_room(attach_ctx *a, int index, unsigned sides, int room) {
    if (a->attached & (1u << index)) return 0;
    const cell *n = &a->g->nodes[index];
    xy opt[4];
    const int no = free_cells(a, n->x, n->y, sides, NULL, opt);
    for (int i = 0; i < no; ++i) {
        xy f[4];
        if (free_cells(a, opt[i].x, opt[i].y, ALL_SIDES, NULL, f) >= room) return 1;
    }
    return 0;
}

/* attach(): a free cell beside the room for a branch, the room marked as taken; 0 when none. */
static int attach_cell(attach_ctx *a, int index, unsigned sides_mask, int room, int uphill, xy *out) {
    gen *g = a->g;
    const cell *n = &g->nodes[index];
    xy opt[4], cand[4];
    int sides[4], cs[4], nc = 0;
    const int no = free_cells(a, n->x, n->y, sides_mask, sides, opt);
    for (int i = 0; i < no; ++i) {
        xy f[4];
        if (free_cells(a, opt[i].x, opt[i].y, ALL_SIDES, NULL, f) >= room) { cand[nc] = opt[i]; cs[nc++] = sides[i]; }
    }
    if ((a->attached & (1u << index)) || !nc) return 0;
    a->attached |= 1u << index;
    double w[4];
    for (int i = 0; i < nc; ++i) w[i] = cs[i] == SIDE_LEFT || cs[i] == SIDE_RIGHT ? 3.0 : side_weight(g, cs[i], uphill);
    *out = cand[pyrand_choices(&g->rng, w, nc)];
    return 1;
}

static int crossing(const gen *g, int index) {
    const cell *n = &g->nodes[index];
    const int l = link_get(n, SIDE_LEFT), r = link_get(n, SIDE_RIGHT);
    return (l == index - 1 || l == index + 1) && (r == index - 1 || r == index + 1) && l >= 0 && r >= 0;
}

static int fits(attach_ctx *a, int kind, int index, int strict) {
    gen *g = a->g;
    const int room = kind == B_NESTED ? 2 : 0;
    if (kind == B_JAM) return open_room(a, index, HORIZONTAL, room);
    if (kind == B_LOOP) {
        if (index + 1 >= g->main_count) return 0;
        const cell *gate_room = &g->nodes[index + 1];
        return !occupied_has(a->occupied, a->nocc, gate_room->x, gate_room->y - 1) && open_room(a, index, ALL_SIDES, 0);
    }
    const unsigned sides = kind == B_TRAP ? (1u << SIDE_DOWN) : VERTICAL;
    return strict && crossing(g, index) && open_room(a, index, sides, room);
}

typedef struct plan_item { int branch, index, strict; } plan_item;

static int search(attach_ctx *a, const int *remaining, int nrem, int low, plan_item *out) {
    gen *g = a->g;
    if (!nrem) return 0;
    if (--a->budget < 0) return -1;
    int total = 0, exit_b = 0;
    for (int i = 0; i < nrem; ++i) total += SPACING[g->branches[remaining[i]].kind];
    for (int i = 0; i < g->nbranches; ++i) exit_b |= g->branches[i].kind == B_EXIT;
    int high = g->main_count - (exit_b ? 2 : 0) - total;
    if (g->main_count - 2 < high) high = g->main_count - 2;
    int order[MAX_BRANCHES];
    memcpy(order, remaining, sizeof *order * (size_t)nrem);
    pyrand_shuffle(&g->rng, order, nrem, sizeof(int));
    for (int strict = 1; strict >= 0; --strict) {
        unsigned tried = 0;
        for (int oi = 0; oi < nrem; ++oi) {
            const int b = order[oi], kind = g->branches[b].kind;
            if (tried & (1u << kind)) continue;
            tried |= 1u << kind;
            int rest[MAX_BRANCHES], nr = 0;
            for (int i = 0; i < nrem; ++i)
                if (remaining[i] != b) rest[nr++] = remaining[i];
            int tries = 0;
            for (int k = low; k <= high && tries < 2; ++k) {
                if (!fits(a, kind, k, strict)) continue;
                ++tries;
                const int found = search(a, rest, nr, k + SPACING[kind], out + 1);
                if (found >= 0) {
                    out[0] = (plan_item){b, k, strict};
                    return found + 1;
                }
            }
        }
    }
    return -1;
}

static void attach_branches(gen *g, const xy *cells, int main_count) {
    attach_ctx actx;
    attach_ctx *a = &actx;
    memset(a, 0, sizeof *a);
    a->g = g;
    a->budget = 300;
    g->nnodes = 0;
    for (int i = 0; i < main_count; ++i) {
        cell_init(&g->nodes[i], i, cells[i].x, cells[i].y, 1);
        a->occupied[a->nocc++] = cells[i];
    }
    g->nnodes = main_count;
    for (int i = 0; i + 1 < main_count; ++i) link_cells(&g->nodes[i], &g->nodes[i + 1]);
    g->spare = 0;
    /* A retry starts from the plan again. */
    int kept = 0;
    for (int i = 0; i < g->nbranches; ++i)
        if (!g->branches[i].spare) g->branches[kept++] = g->branches[i];
    g->nbranches = kept;
    for (int i = 0; i < g->nbranches; ++i) {
        branch *b = &g->branches[i];
        if (b->kind == B_LOOP || b->kind == B_RETURN) {
            if (!b->planned) b->planned = b->size;
            b->size = b->planned;
        }
    }
    int puzzles[MAX_BRANCHES], npz = 0, exit_b = -1;
    for (int i = 0; i < g->nbranches; ++i) {
        if (is_puzzle(g->branches[i].kind)) puzzles[npz++] = i;
        if (g->branches[i].kind == B_EXIT && exit_b < 0) exit_b = i;
    }
    plan_item plan_list[MAX_BRANCHES];
    const int planned = search(a, puzzles, npz, 1, plan_list);
    if (planned < 0) gen_fail(g, "no room on the route for the gate puzzles");
    /* Later stages walk the puzzles in route order. */
    branch reordered[MAX_BRANCHES];
    int nre = 0;
    for (int i = 0; i < planned; ++i) reordered[nre++] = g->branches[plan_list[i].branch];
    for (int i = 0; i < g->nbranches; ++i)
        if (!is_puzzle(g->branches[i].kind)) reordered[nre++] = g->branches[i];
    memcpy(g->branches, reordered, sizeof reordered[0] * (size_t)nre);
    g->nbranches = nre;
    for (int i = 0; i < planned; ++i) plan_list[i].branch = i;
    exit_b = -1;
    for (int i = 0; i < g->nbranches; ++i)
        if (g->branches[i].kind == B_EXIT && exit_b < 0) exit_b = i;
    int low = 1;
    for (int pi = 0; pi < planned; ++pi) {
        branch *b = &g->branches[plan_list[pi].branch];
        const int index = plan_list[pi].index;
        const int room = b->kind == B_NESTED ? 2 : (b->size > 1 ? 1 : 0);
        const unsigned sides = b->kind == B_JAM ? HORIZONTAL : b->kind == B_TRAP ? (1u << SIDE_DOWN) : b->kind == B_LOOP ? ALL_SIDES : VERTICAL;
        xy c;
        if (!attach_cell(a, index, sides, b->kind == B_LOOP ? 0 : room, 0, &c)) gen_fail(g, "no room on the route for a gate puzzle");
        b->attach = index;
        if (b->kind == B_LOOP) {
            const cell *parent = &g->nodes[index], *gate_room = &g->nodes[index + 1];
            const xy target = {gate_room->x, gate_room->y - 1};
            xy opt[4], starts[4];
            const int no = free_cells(a, parent->x, parent->y, ALL_SIDES, NULL, opt);
            int ns = 0;
            for (int i = 0; i < no; ++i)
                if (!(opt[i].x == target.x && opt[i].y == target.y)) starts[ns++] = opt[i];
            pyrand_shuffle(&g->rng, starts, ns, sizeof(xy));
            xy path[32];
            int npath = 0, have = 0;
            const int lengths[2] = {b->size, b->size - 1};
            for (int li = 0; li < 2; ++li) {
                if (lengths[li] < 2 || have) continue;
                have = loop_path(a, starts, ns, target, lengths[li], path, &npath);
            }
            if (!have) gen_fail(g, "no loop of rooms round to the gate room");
            g->spare += b->size - npath;
            b->size = npath;
            b->ncells = 0;
            int parent_index = index;
            const int bi = (int)(b - g->branches);
            for (int i = 0; i < npath; ++i) {
                cell *n = new_cell(a, path[i].x, path[i].y, parent_index, bi);
                b->cells[b->ncells++] = n->index;
                parent_index = n->index;
            }
            link_cells(&g->nodes[b->cells[b->ncells - 1]], &g->nodes[index + 1]);
            g->nodes[index + 1].loop_landing = 1;
            low = index + SPACING[b->kind];
            continue;
        }
        const int bi = (int)(b - g->branches);
        if (b->kind == B_NESTED) {
            int first_cells[2], nfirst;
            grow(a, bi, index, c, 1, 0, first_cells, &nfirst);
            const cell *first = &g->nodes[first_cells[0]];
            const int away = link_get(&g->nodes[index], SIDE_LEFT) == index - 1 ? SIDE_RIGHT : SIDE_LEFT;
            const int order4[4] = {away, OPP[away], SIDE_UP, SIDE_DOWN};
            xy pool[4];
            int npool = 0;
            for (int k = 0; k < 4; ++k) {
                const int s = order4[k];
                const int cx = first->x + DX[s], cy = first->y + DY[s];
                if (!occupied_has(a->occupied, a->nocc, cx, cy)) pool[npool++] = (xy){cx, cy};
            }
            if (npool < 2) gen_fail(g, "nested puzzle has no room for its side switch");
            int side_cells[2], nside;
            grow(a, bi, first_cells[0], pool[1], 1, 0, side_cells, &nside);
            b->switch_cell = side_cells[0];
            int rest[MAX_CELLS], nrest;
            grow(a, bi, first_cells[0], pool[0], b->size - 2, 0, rest, &nrest);
            b->ncells = 0;
            b->cells[b->ncells++] = first_cells[0];
            for (int i = 0; i < nrest; ++i) b->cells[b->ncells++] = rest[i];
        } else {
            grow(a, bi, index, c, b->size, 0, b->cells, &b->ncells);
        }
        low = index + SPACING[b->kind];
    }
    int return_b = -1;
    for (int i = 0; i < g->nbranches; ++i)
        if (g->branches[i].kind == B_RETURN && return_b < 0) return_b = i;
    if (return_b >= 0) {
        branch *rb = &g->branches[return_b];
        span2 windows[MAX_BRANCHES];
        int nw = 0;
        for (int i = 0; i < planned; ++i) {
            const branch *b = &g->branches[plan_list[i].branch];
            windows[nw++] = (span2){b->attach, b->attach + GATE_REACH[b->kind]};
        }
        int pairs[MAX_CELLS], npairs = 0;
        for (int k = 1; k < main_count - 2; ++k) {
            if (link_get(&g->nodes[k], SIDE_DOWN) != k + 1) continue;
            int bad = 0;
            for (int w = 0; w < nw; ++w) bad |= windows[w].lo - 1 <= k && k <= windows[w].hi;
            if (!bad) pairs[npairs++] = k;
        }
        pyrand_shuffle(&g->rng, pairs, npairs, sizeof(int));
        xy path[32];
        int npath = 0, have = 0, chosen = -1;
        for (int pi = 0; pi < npairs && !have; ++pi) {
            const int k = pairs[pi];
            const cell *upper = &g->nodes[k], *lower = &g->nodes[k + 1];
            xy ends[4], starts[4], st2[4];
            const int nends = free_cells(a, upper->x, upper->y, ALL_SIDES, NULL, ends);
            const int nstarts = free_cells(a, lower->x, lower->y, ALL_SIDES, NULL, starts);
            pyrand_shuffle(&g->rng, ends, nends, sizeof(xy));
            for (int e = 0; e < nends && !have; ++e) {
                for (int length = 2; length <= rb->size && !have; ++length) {
                    int ns2 = 0;
                    for (int s = 0; s < nstarts; ++s)
                        if (!(starts[s].x == ends[e].x && starts[s].y == ends[e].y)) st2[ns2++] = starts[s];
                    have = loop_path(a, st2, ns2, ends[e], length, path, &npath);
                }
            }
            if (have) chosen = k;
        }
        if (!have) {
            g->spare += rb->size;
            rb->attach = -1;
        } else {
            g->spare += rb->size - npath;
            rb->size = npath;
            rb->attach = chosen + 1;
            int parent_index = chosen + 1;
            for (int i = 0; i < npath; ++i) {
                cell *n = new_cell(a, path[i].x, path[i].y, parent_index, return_b);
                rb->cells[rb->ncells++] = n->index;
                parent_index = n->index;
            }
            link_cells(&g->nodes[parent_index], &g->nodes[chosen]);
        }
    }
    if (exit_b >= 0) {
        branch *eb = &g->branches[exit_b];
        int spots[MAX_CELLS], nspots = 0;
        const int need = eb->size > 1 ? 1 : 0;
        for (int k = low; k < main_count - 1; ++k)
            if (open_room(a, k, ALL_SIDES, need)) spots[nspots++] = k;
        if (!nspots) gen_fail(g, "no room after the gates for the exit switch branch");
        const int index = g->prof.feather ? spots[nspots - 1] : spots[pyrand_below(&g->rng, (uint32_t)nspots)];
        eb->attach = index;
        xy c;
        if (!attach_cell(a, index, ALL_SIDES, need, 0, &c)) gen_fail(g, "no free cell for the exit branch");
        grow(a, exit_b, index, c, eb->size, 0, eb->cells, &eb->ncells);
    }
    for (int i = 0; i < g->nbranches; ++i) {
        branch *b = &g->branches[i];
        if (is_puzzle(b->kind) || b->kind == B_EXIT || b->kind == B_RETURN) continue;
        const unsigned sides = b->kind == B_SECRET ? HORIZONTAL : b->kind == B_HIDDEN ? VERTICAL : ALL_SIDES;
        int spots[MAX_CELLS], nspots = 0;
        for (int k = 1; k < main_count - 1; ++k)
            if (open_room(a, k, sides, 0)) spots[nspots++] = k;
        if (!nspots) gen_fail(g, "no free cell for a side room");
        const int index = spots[pyrand_below(&g->rng, (uint32_t)nspots)];
        xy c;
        if (!attach_cell(a, index, sides, 0, 0, &c)) gen_fail(g, "no free cell for a side room");
        b->attach = index;
        grow(a, i, index, c, b->size, 0, b->cells, &b->ncells);
    }
    for (int s = 0; s < g->spare; ++s) {
        int spots[MAX_CELLS], nspots = 0;
        for (int k = 1; k < main_count - 1; ++k)
            if (open_room(a, k, ALL_SIDES, 0)) spots[nspots++] = k;
        if (!nspots) gen_fail(g, "no free cell for a reward room");
        const int index = spots[pyrand_below(&g->rng, (uint32_t)nspots)];
        if (g->nbranches >= MAX_BRANCHES) gen_fail(g, "too many branches");
        branch *b = &g->branches[g->nbranches];
        memset(b, 0, sizeof *b);
        b->kind = B_TREASURE;
        b->size = 1;
        b->attach = index;
        b->spare = 1;
        b->switch_cell = -1;
        b->inner_slot = -1;
        const int bi = g->nbranches++;
        xy c;
        if (!attach_cell(a, index, ALL_SIDES, 0, 0, &c)) gen_fail(g, "no free cell for a reward room");
        grow(a, bi, index, c, 1, 0, b->cells, &b->ncells);
    }
}

/* One try of _attach_branches: 1 when it planned the branches, else 0 with the reason in g->error. */
static int try_attach(gen *g, const xy *cells, int main_count) {
    gtry t;
    if (!GEN_TRY(g, t)) {
        GEN_END(g, t);
        return 0;
    }
    attach_branches(g, cells, main_count);
    GEN_END(g, t);
    return 1;
}

void topology(gen *g, int room_count) {
    const int main_count = plan(g, room_count, 1);
    g->main_count = main_count;
    for (int i = 0; i < g->nbranches; ++i) {
        g->branches[i].attach = -1;
        g->branches[i].switch_cell = -1;
        g->branches[i].inner_slot = -1;
    }
    int timed = 0;
    for (int i = 0; i < g->nbranches; ++i) timed += is_puzzle(g->branches[i].kind) && g->branches[i].kind != B_JAM;
    char error[256];
    snprintf(error, sizeof error, "route walk leaves too few rooms for switch rooms");
    xy cells[MAX_CELLS];
    for (int w = 0; w < 40; ++w) {
        if (!walk(g, main_count, 1, g->prof.vertical, cells)) continue;
        if (main_count >= 8) {
            int turns = 0;
            for (int i = 0; i + 1 < main_count; ++i) turns += cells[i].y != cells[i + 1].y;
            if (turns < 2) continue;
        }
        if (crossings(cells, main_count) < timed + 1) continue;
        for (int k = 0; k < 4; ++k) {
            for (int i = 0; i < g->nbranches; ++i) {
                g->branches[i].attach = -1;
                g->branches[i].ncells = 0;
                g->branches[i].switch_cell = -1;
            }
            if (try_attach(g, cells, main_count)) return;
            snprintf(error, sizeof error, "%s", g->error);
        }
    }
    gen_fail(g, "%s", error);
}

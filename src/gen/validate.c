/* popmcp's route checks (validation.py) and generation rules (generate.py's validate_*), in C. The movement graph keeps
 * Python's insertion order of each position's moves, so that the quickest route between two places is the same one. */
#include "model.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const int MOVE_FRAMES[MOVES] = {4, 22, 24, 62, 30, 62, 22, 55, 110, 33, 29, 70, 22, 60};

static int in_floors(int k) {
    switch (k) {
    case 1: case 2: case 3: case 4: case 5: case 6: case 7: case 8: case 10: case 11: case 13: case 14: case 15:
    case 16: case 17: case 18: case 19: case 21: case 22: case 23: case 24: case 25: case 30: return 1;
    default: return 0;
    }
}
static int in_safe(int k) {
    switch (k) {
    case 1: case 3: case 5: case 6: case 10: case 14: case 15: case 16: case 17: case 19: case 22: case 30: return 1;
    default: return 0;
    }
}
static int in_knock(int k) { return k == 1 || k == 3 || k == 14 || k == 19 || k == 30; }
static int in_jump_landings(int k) { return in_floors(k) && k != 2 && k != 18; }

groom *level_room(const glevel *lv, int id) {
    for (int i = 0; i < lv->nrooms; ++i)
        if (lv->rooms[i]->id == id) return lv->rooms[i];
    return NULL;
}

void level_copy(glevel *dst, const glevel *src) {
    if (dst != src) *dst = *src;
    for (int i = 0; i < src->nrooms; ++i) {
        dst->own_rooms[i] = *src->rooms[i];
        dst->rooms[i] = &dst->own_rooms[i];
    }
}

int level_tile(const glevel *lv, int pos) {
    if (pos < 0) return T_WALL;
    const groom *r = level_room(lv, pos_room(pos));
    return r ? r->tiles[pos % 30] & 31 : T_WALL;
}

int level_adjacent(const glevel *lv, int pos, int dr, int dc) {
    int id = pos_room(pos), row = pos_row(pos) + dr, col = pos_col(pos) + dc;
    const groom *room = level_room(lv, id);
    if (!room) return -1;
    if (col < 0 || col > 9) {
        id = room->links[col < 0 ? SIDE_LEFT : SIDE_RIGHT];
        if (!id) return -1;
        room = level_room(lv, id);
        if (!room) return -1;
        col = ((col % 10) + 10) % 10;
    }
    if (row < 0 || row > 2) {
        id = room->links[row < 0 ? SIDE_UP : SIDE_DOWN];
        if (!id) return -1;
        row = ((row % 3) + 3) % 3;
    }
    return pos_index(id, row, col);
}

static unsigned level_moves(const glevel *lv) { return lv->moves ? lv->moves : BASE_MOVES; }

static int feather_any(const glevel *lv) {
    for (int i = 0; i < lv->nrooms; ++i)
        for (int k = 0; k < 30; ++k)
            if ((lv->rooms[i]->tiles[k] & 31) == T_POTION && lv->rooms[i]->mods[k] == SLOW_FALL) return 1;
    return 0;
}

/* --- the movement graph -------------------------------------------------------------------------------------------- */

typedef struct gctx {
    const glevel *lv;
    int tiles[GEN_ROOMS + 1][30];
    int links[GEN_ROOMS + 1][SIDES];
    int present[GEN_ROOMS + 1];
    ggraph *g;
    unsigned moves;
} gctx;

static int near(const gctx *c, int pos, int dr, int dc) {
    if (pos < 0) return -1;
    int id = pos_room(pos), row = pos_row(pos) + dr, col = pos_col(pos) + dc;
    if (col < 0 || col > 9) {
        id = c->links[id][col < 0 ? SIDE_LEFT : SIDE_RIGHT];
        if (!id) return -1;
        col = ((col % 10) + 10) % 10;
    }
    if (row < 0 || row > 2) {
        id = c->links[id][row < 0 ? SIDE_UP : SIDE_DOWN];
        if (!id) return -1;
        row = ((row % 3) + 3) % 3;
    }
    return pos_index(id, row, col);
}

static int kind(const gctx *c, int pos) {
    if (pos < 0 || !c->present[pos_room(pos)]) return T_WALL;
    return c->tiles[pos_room(pos)][pos % 30];
}

static int is_node(const gctx *c, int pos) { return pos >= 0 && c->g->node[pos]; }

static int walled(const gctx *c, int pos, int target, int direction) {
    const int from = kind(c, pos);
    const int to = target >= 0 ? kind(c, target) : -1;
    if (direction > 0) return from == 7 || from == 12 || (target >= 0 && to == 13);
    return from == 13 || (target >= 0 && (to == 7 || to == 12));
}

static int open_above(const gctx *c, int q) {
    const int above = q < 0 ? -1 : near(c, q, -1, 0);
    return above < 0 || kind(c, above) == 0;
}

static void add(gctx *c, int pos, int target, int name) {
    if (!(c->moves & MOVE(name)) && name != MV_HOP && name != MV_FEATHER) return;
    if (kind(c, pos) == T_LOOSE && name != MV_WALK && name != MV_DROP && name != MV_LOOSE_FALL) return;
    ggraph *g = c->g;
    for (int i = 0; i < g->count[pos]; ++i)
        if (g->target[pos][i] == target) {
            if (MOVE_FRAMES[name] < MOVE_FRAMES[g->kind[pos][i]]) g->kind[pos][i] = (uint8_t)name;
            return;
        }
    if (g->count[pos] >= GRAPH_EDGES) return;
    g->target[pos][g->count[pos]] = (int16_t)target;
    g->kind[pos][g->count[pos]++] = (uint8_t)name;
}

static int runway(const gctx *c, int pos, int direction) {
    int count = 0, cur = pos;
    while (count < 3) {
        const int back = near(c, cur, 0, -direction);
        if (back < 0 || !is_node(c, back) || !in_jump_landings(kind(c, back)) || walled(c, back, cur, direction)) break;
        ++count;
        cur = back;
    }
    return count;
}

static int slide(const gctx *c, int pos, int direction, int dr, int first, int last) {
    for (int n = first; n <= last; ++n) {
        const int q = near(c, pos, dr, direction * n);
        if (q < 0 || kind(c, q) == 20 || kind(c, q) == 4) return 1;
        if (!in_safe(kind(c, q))) return 0;
    }
    return 1;
}

static int fall_depth(const gctx *c, int pos, int *depth) {
    int cur = pos;
    *depth = 0;
    while (*depth < 9) {
        const int below = near(c, cur, 1, 0);
        ++*depth;
        if (below < 0) return -1;
        if (is_node(c, below)) return below;
        if (kind(c, below) != 0) return -1;
        cur = below;
    }
    return -1;
}

static int drift_clear(const gctx *c, int side, int direction, int depth) {
    int cur = near(c, side, 0, direction);
    for (int n = 0; n <= depth; ++n) {
        if (n) cur = cur < 0 ? -1 : near(c, cur, 1, 0);
        if (kind(c, cur) == 20) return 1;
        if (n == depth) return in_safe(kind(c, cur));
        if (n && kind(c, cur) != 0) return 0;
    }
    return 1;
}

void movement_graph(ggraph *g, const glevel *lv, const gset *open_gates, const uint8_t *blocked_rooms, unsigned moves,
                    int runup, const gset *avoid, int feather) {
    gctx *c = calloc(1, sizeof *c);
    if (!c) { memset(g, 0, sizeof *g); return; }
    c->lv = lv;
    c->g = g;
    c->moves = moves ? moves : level_moves(lv);
    if (feather < 0) feather = feather_any(lv);
    int hops = 0;
    if (avoid)
        for (int p = 0; p < GEN_POSITIONS && !hops; ++p) hops = avoid->in[p];
    for (int i = 0; i < lv->nrooms; ++i) {
        const groom *r = lv->rooms[i];
        c->present[r->id] = 1;
        for (int k = 0; k < 30; ++k) c->tiles[r->id][k] = r->tiles[k] & 31;
        for (int s = 0; s < SIDES; ++s) c->links[r->id][s] = r->links[s];
    }
    memset(g->node, 0, sizeof g->node);
    memset(g->count, 0, sizeof g->count);
    for (int i = 0; i < lv->nrooms; ++i) {
        const int id = lv->rooms[i]->id;
        if (blocked_rooms && blocked_rooms[id]) continue;
        for (int k = 0; k < 30; ++k) {
            const int p = pos_index(id, k / 10, k % 10), t = c->tiles[id][k];
            if (in_floors(t) && (t != 4 || (open_gates && open_gates->in[p])) && !(avoid && avoid->in[p])) g->node[p] = 1;
        }
    }
    for (int pos = 0; pos < GEN_POSITIONS; ++pos) {
        if (!g->node[pos]) continue;
        for (int direction = -1; direction <= 1; direction += 2) {
            const int side = near(c, pos, 0, direction);
            if (is_node(c, side) && !walled(c, pos, side, direction)) add(c, pos, side, MV_WALK);
            if (kind(c, side) == 0 && !walled(c, pos, -1, direction)) {
                int landing = near(c, pos, 1, direction);
                if (is_node(c, landing) && in_safe(kind(c, landing))) add(c, pos, landing, MV_DROP);
                else if (feather) {
                    int depth;
                    const int deep = fall_depth(c, side, &depth);
                    if (deep >= 0 && depth >= 2 && in_safe(kind(c, deep)) && drift_clear(c, side, direction, depth))
                        add(c, pos, deep, MV_FEATHER);
                }
                const int lower = near(c, side, 1, 0);
                if (kind(c, lower) == 0 && kind(c, near(c, pos, 1, 0)) == 0) {
                    landing = near(c, lower, 1, 0);
                    const int under = near(c, pos, 2, 0);
                    if (is_node(c, landing) && in_safe(kind(c, landing)) && is_node(c, under) && in_safe(kind(c, under)))
                        add(c, pos, landing, MV_HANGDROP);
                }
                if (kind(c, lower) == 0 && kind(c, near(c, pos, 1, 0)) == 20) {
                    landing = near(c, lower, 1, 0);
                    if (is_node(c, landing) && in_safe(kind(c, landing))) add(c, pos, landing, MV_HANGDROP);
                    else if (kind(c, landing) == 0 && landing >= 0) {
                        const int ledge = near(c, pos, 2, 0);
                        if (is_node(c, ledge) && in_safe(kind(c, ledge))) add(c, pos, ledge, MV_HANGGRAB);
                    }
                }
                for (int distance = 2; distance <= 4; ++distance) {
                    int between[4], all_empty = 1, all_open = 1;
                    for (int n = 1; n < distance; ++n) {
                        between[n - 1] = near(c, pos, 0, direction * n);
                        if (kind(c, between[n - 1]) != 0) all_empty = 0;
                    }
                    if (!all_empty) break;
                    for (int n = 1; n < distance; ++n)
                        if (!open_above(c, between[n - 1])) all_open = 0;
                    if (!all_open) continue;
                    landing = near(c, pos, 0, direction * distance);
                    if (is_node(c, landing) && in_jump_landings(kind(c, landing)) && !walled(c, between[distance - 2], landing, direction)) {
                        if (distance == 2 && slide(c, pos, direction, 0, 3, 3)) add(c, pos, landing, MV_JUMP);
                        else if (distance == 3) add(c, pos, landing, MV_JUMP);
                        else if (distance == 4) {
                            if (runway(c, pos, direction) >= runup && slide(c, pos, direction, 0, 5, 5)) add(c, pos, landing, MV_JUMP3);
                            if (kind(c, landing) != T_LOOSE) add(c, pos, landing, MV_GRAB3);
                        }
                        break;
                    }
                }
                for (int width = 1; width <= 4; ++width) {
                    int gap[4], ok = 1, none = 0;
                    for (int n = 1; n <= width; ++n) {
                        gap[n - 1] = near(c, pos, 0, direction * n);
                        if (gap[n - 1] < 0) none = 1;
                        else if (kind(c, gap[n - 1]) != 0 || kind(c, near(c, gap[n - 1], 1, 0)) != 0) ok = 0;
                    }
                    if (!ok || none) break;
                    for (int n = 0; n < width; ++n)
                        if (!open_above(c, gap[n])) ok = 0;
                    if (!ok) break;
                    const int beyond = near(c, pos, 0, direction * (width + 1));
                    landing = near(c, pos, 1, direction * (width + 1));
                    if (kind(c, beyond) != 0 || !is_node(c, landing) || !in_safe(kind(c, landing))) continue;
                    if (width <= 2 && slide(c, pos, direction, 1, width + 2, 4)) add(c, pos, landing, MV_JUMPDOWN);
                    else if (width > 2 && runway(c, pos, direction) >= 2 && slide(c, pos, direction, 1, width + 2, 5))
                        add(c, pos, landing, MV_JUMPDOWN);
                    if (width == 3 && kind(c, landing) != T_LOOSE) add(c, pos, landing, MV_GRABDOWN);
                    break;
                }
            } else if (hops && side >= 0 && avoid->in[side]) {
                for (int distance = 2; distance <= 3; ++distance) {
                    int between[2], bad = 0;
                    for (int n = 1; n < distance; ++n) {
                        between[n - 1] = near(c, pos, 0, direction * n);
                        if (between[n - 1] < 0) bad = 1;
                    }
                    const int landing = near(c, pos, 0, direction * distance);
                    if (!bad)
                        for (int n = 0; n < distance - 1; ++n)
                            if (!open_above(c, between[n]) || kind(c, between[n]) == 20) bad = 1;
                    if (bad) break;
                    if (is_node(c, landing) && in_jump_landings(kind(c, landing)) && (distance == 3 || slide(c, pos, direction, 0, 3, 3))) {
                        add(c, pos, landing, MV_HOP);
                        break;
                    }
                }
            }
            const int above = near(c, pos, -1, 0), higher = near(c, pos, -1, direction);
            if (kind(c, above) == 0 && is_node(c, higher) && in_safe(kind(c, higher))) add(c, pos, higher, MV_CLIMB);
            const int under = near(c, pos, 0, direction), past = near(c, pos, 0, 2 * direction);
            const int loose = under < 0 ? -1 : near(c, under, -1, 0);
            if (kind(c, loose) == T_LOOSE && in_knock(kind(c, pos)) && is_node(c, under) && is_node(c, past) &&
                in_knock(kind(c, under)) && in_knock(kind(c, past)) && !walled(c, pos, under, direction) &&
                !walled(c, under, past, direction))
                for (int s = -1; s <= 1; s += 2) {
                    const int ledge = near(c, loose, 0, s);
                    if (is_node(c, ledge) && in_safe(kind(c, ledge))) add(c, pos, ledge, MV_KNOCK);
                }
        }
        if (kind(c, pos) == T_LOOSE) {
            const int below = near(c, pos, 1, 0);
            if (is_node(c, below) && in_safe(kind(c, below))) add(c, pos, below, MV_LOOSE_FALL);
        }
    }
    free(c);
}

/* --- searches ------------------------------------------------------------------------------------------------------- */

typedef struct hitem { int frames, pos, moving; } hitem;

static int hless(const hitem *a, const hitem *b) {
    if (a->frames != b->frames) return a->frames < b->frames;
    if (a->pos != b->pos) return a->pos < b->pos;
    return a->moving < b->moving;
}

static void hpush(hitem *h, int *n, hitem v) {
    int i = (*n)++;
    h[i] = v;
    while (i > 0) {
        const int p = (i - 1) / 2;
        if (!hless(&h[i], &h[p])) break;
        const hitem t = h[i]; h[i] = h[p]; h[p] = t;
        i = p;
    }
}

static hitem hpop(hitem *h, int *n) {
    const hitem top = h[0];
    h[0] = h[--*n];
    int i = 0;
    for (;;) {
        const int l = 2 * i + 1, r = l + 1;
        int m = i;
        if (l < *n && hless(&h[l], &h[m])) m = l;
        if (r < *n && hless(&h[r], &h[m])) m = r;
        if (m == i) break;
        const hitem t = h[i]; h[i] = h[m]; h[m] = t;
        i = m;
    }
    return top;
}

#define INF (1 << 30)

int quickest(const ggraph *g, int start, int goal, const gset *chompers, int *steps, int *nsteps) {
    static int best[GEN_POSITIONS][2], prev_state[GEN_POSITIONS][2], prev_kind[GEN_POSITIONS][2];
    static hitem heap[GEN_POSITIONS * GRAPH_EDGES * 2 + 16];
    for (int p = 0; p < GEN_POSITIONS; ++p) best[p][0] = best[p][1] = INF, prev_state[p][0] = prev_state[p][1] = -1;
    int n = 0;
    if (nsteps) *nsteps = 0;
    best[start][0] = 0;
    hpush(heap, &n, (hitem){0, start, 0});
    while (n) {
        const hitem it = hpop(heap, &n);
        if (it.pos == goal) {
            if (steps && nsteps) {
                int chain[GEN_POSITIONS * 2], k = 0, state = it.pos * 2 + it.moving;
                while (prev_state[state / 2][state % 2] >= 0 && k < GEN_POSITIONS * 2) {
                    chain[k++] = state;
                    state = prev_state[state / 2][state % 2];
                }
                /* steps: (from, to, kind) from the start */
                int before = state;
                for (int i = k - 1; i >= 0; --i) {
                    const int s = chain[i];
                    steps[*nsteps * 3] = before / 2;
                    steps[*nsteps * 3 + 1] = s / 2;
                    steps[*nsteps * 3 + 2] = prev_kind[s / 2][s % 2];
                    ++*nsteps;
                    before = s;
                }
            }
            return it.frames;
        }
        if (it.frames > best[it.pos][it.moving]) continue;
        if (!g->node[it.pos]) continue;
        for (int e = 0; e < g->count[it.pos]; ++e) {
            const int target = g->target[it.pos][e], name = g->kind[it.pos][e];
            const int running = name == MV_WALK;
            const int total = it.frames + MOVE_FRAMES[name] + (running && !it.moving ? WALK_START : 0) +
                              (chompers && chompers->in[target] ? CHOMPER_WAIT : 0);
            if (total < best[target][running]) {
                best[target][running] = total;
                prev_state[target][running] = it.pos * 2 + it.moving;
                prev_kind[target][running] = name;
                hpush(heap, &n, (hitem){total, target, running});
            }
        }
    }
    return INF;
}

int travel_frames(const glevel *lv, const ggraph *g, int start, int goal) {
    gset chompers;
    memset(&chompers, 0, sizeof chompers);
    for (int i = 0; i < lv->nrooms; ++i)
        for (int k = 0; k < 30; ++k)
            if ((lv->rooms[i]->tiles[k] & 31) == T_CHOMPER) chompers.in[pos_index(lv->rooms[i]->id, k / 10, k % 10)] = 1;
    return quickest(g, start, goal, &chompers, NULL, NULL);
}

void reachable(const ggraph *g, int start, gset *out) {
    static int queue[GEN_POSITIONS];
    memset(out, 0, sizeof *out);
    if (start < 0 || !g->node[start]) return;
    int head = 0, tail = 0;
    out->in[start] = 1;
    queue[tail++] = start;
    while (head < tail) {
        const int p = queue[head++];
        for (int e = 0; e < g->count[p]; ++e) {
            const int t = g->target[p][e];
            if (!out->in[t]) { out->in[t] = 1; queue[tail++] = t; }
        }
    }
}

/* --- events --------------------------------------------------------------------------------------------------------- */

static int point_pos(gpoint p) { return pos_index(p.room, p.row, p.col); }
static int starts_with(const char *s, const char *prefix) { return !strncmp(s, prefix, strlen(prefix)); }

/* jam_tiles: for each opener with a loose floor right above it, that floor's position (-1: none). */
static void jam_tiles(const glevel *lv, int *jam) {
    for (int i = 0; i < lv->nevents; ++i) {
        jam[i] = -1;
        if (lv->events[i].close) continue;
        const int above = level_adjacent(lv, point_pos(lv->events[i].button), -1, 0);
        if (above >= 0 && level_tile(lv, above) == T_LOOSE) jam[i] = above;
    }
}

static void feather_potions(const glevel *lv, gset *out) {
    memset(out, 0, sizeof *out);
    for (int i = 0; i < lv->nrooms; ++i)
        for (int k = 0; k < 30; ++k)
            if ((lv->rooms[i]->tiles[k] & 31) == T_POTION && lv->rooms[i]->mods[k] == SLOW_FALL)
                out->in[pos_index(lv->rooms[i]->id, k / 10, k % 10)] = 1;
}

static int event_index(const glevel *lv, const char *id) {
    for (int i = 0; i < lv->nevents; ++i)
        if (!strcmp(lv->events[i].id, id)) return i;
    return -1;
}

/* _play: every opener reachable from start pressed, again and again; reach, open tiles and the events pressed. */
static void play(const glevel *lv, int start, unsigned moves, const gset *opened_in, const gset *sealed, gset *reached,
                 gset *opened, uint8_t *activated) {
    ggraph *g = malloc(sizeof *g);
    int jam[GEN_EVENTS];
    gset potions;
    jam_tiles(lv, jam);
    feather_potions(lv, &potions);
    if (opened_in) *opened = *opened_in;
    else memset(opened, 0, sizeof *opened);
    memset(activated, 0, GEN_EVENTS);
    const int runup = lv->min_runup ? lv->min_runup : 2;
    int feather = 0;
    for (;;) {
        movement_graph(g, lv, opened, NULL, moves, runup, NULL, feather);
        reachable(g, start, reached);
        uint8_t fresh[GEN_EVENTS] = {0};
        int any = 0;
        const int exit_open = event_index(lv, "open_exit");
        for (int i = 0; i < lv->nevents; ++i) {
            const gevent *e = &lv->events[i];
            if (e->close || activated[i]) continue;
            int pressed = reached->in[point_pos(e->button)] || (jam[i] >= 0 && reached->in[jam[i]]);
            if (!pressed && starts_with(e->id, "mouse_") && exit_open >= 0 && activated[exit_open])
                for (int p = 0; p < GEN_POSITIONS && !pressed; ++p) pressed = reached->in[p] && pos_room(p) == e->button.room;
            if (pressed) { fresh[i] = 1; any = 1; }
        }
        int potion = 0;
        for (int p = 0; p < GEN_POSITIONS && !potion; ++p) potion = potions.in[p] && reached->in[p];
        if (potion && !feather) { feather = 1; continue; }
        if (!any) break;
        for (int i = 0; i < lv->nevents; ++i) {
            if (!fresh[i]) continue;
            activated[i] = 1;
            for (int t = 0; t < lv->events[i].ntargets; ++t) {
                const int p = point_pos(lv->events[i].targets[t]);
                if (!sealed || !sealed->in[p]) opened->in[p] = 1;
            }
        }
    }
    free(g);
}

static int exit_reached(const glevel *lv, const gset *reached, const gset *opened) {
    for (int p = 0; p < GEN_POSITIONS; ++p)
        if (reached->in[p] && opened->in[p] && level_tile(lv, p) == T_EXIT_LEFT) return 1;
    return 0;
}

static void mouse_gates(const glevel *lv, gset *out) {
    memset(out, 0, sizeof *out);
    for (int i = 0; i < lv->nevents; ++i)
        if (starts_with(lv->events[i].id, "mouse_"))
            for (int t = 0; t < lv->events[i].ntargets; ++t) out->in[point_pos(lv->events[i].targets[t])] = 1;
}

static void all_open_targets(const glevel *lv, gset *out) {
    memset(out, 0, sizeof *out);
    for (int i = 0; i < lv->nevents; ++i)
        if (!lv->events[i].close)
            for (int t = 0; t < lv->events[i].ntargets; ++t) out->in[point_pos(lv->events[i].targets[t])] = 1;
}

/* gate_runs, with the event and gate of each run kept for validate_route. */
typedef struct grun_full { int event, gate, frames, jammed; } grun_full;

static int gate_runs_full(const glevel *lv, grun_full *out, int max) {
    gset opened, closers;
    int jam[GEN_EVENTS], n = 0;
    all_open_targets(lv, &opened);
    jam_tiles(lv, jam);
    const int runup = lv->min_runup ? lv->min_runup : 2;
    ggraph *g = malloc(sizeof *g);
    for (int i = 0; i < lv->nevents; ++i) {
        const gevent *e = &lv->events[i];
        if (e->close || starts_with(e->id, "mouse_")) continue;
        const int button = point_pos(e->button);
        for (int t = 0; t < e->ntargets; ++t) {
            const int gate = point_pos(e->targets[t]);
            if (level_tile(lv, gate) != T_GATE) continue;
            memset(&closers, 0, sizeof closers);
            for (int j = 0; j < lv->nevents; ++j) {
                if (!lv->events[j].close) continue;
                for (int u = 0; u < lv->events[j].ntargets; ++u)
                    if (point_pos(lv->events[j].targets[u]) == gate) closers.in[point_pos(lv->events[j].button)] = 1;
            }
            movement_graph(g, lv, &opened, NULL, 0, runup, &closers, -1);
            int frames = travel_frames(lv, g, button, gate);
            if (frames < GATE_OPENS) frames = GATE_OPENS;
            if (n < max) out[n] = (grun_full){i, gate, frames, jam[i] >= 0};
            ++n;
        }
    }
    free(g);
    return n < max ? n : max;
}

int gate_runs(const glevel *lv, grun *out, int max) {
    grun_full runs[128];
    const int n = gate_runs_full(lv, runs, 128);
    int k = 0;
    for (int i = 0; i < n && k < max; ++i) out[k++] = (grun){runs[i].frames, runs[i].jammed};
    return k;
}

/* --- validation.py ------------------------------------------------------------------------------------------------- */

#define FAIL(...) do { snprintf(err, n, __VA_ARGS__); return 0; } while (0)

static int fake_wall(const glevel *lv, int pos) {
    if (pos < 0) return 0;
    const groom *r = level_room(lv, pos_room(pos));
    const int i = pos % 30;
    const int m = r->mods[i];
    return (r->tiles[i] & 31) == 1 && (m == 5 || m == 13 || m == 50 || m == 51 || m == 52 || m == 53);
}

static const int DX[SIDES] = {-1, 1, 0, 0}, DY[SIDES] = {0, 0, -1, 1}, OPPOSITE[SIDES] = {SIDE_RIGHT, SIDE_LEFT, SIDE_DOWN, SIDE_UP};
static const char *const SIDE_NAMES[SIDES] = {"left", "right", "up", "down"};

static int rtile(const groom *r, int row, int col) { return r->tiles[row * 10 + col] & 31; }

int validate_structure(const glevel *lv, char *err, size_t n) {
    for (int i = 0; i < lv->nrooms; ++i)
        for (int j = i + 1; j < lv->nrooms; ++j)
            if (lv->rooms[i]->map_x == lv->rooms[j]->map_x && lv->rooms[i]->map_y == lv->rooms[j]->map_y)
                FAIL("two rooms occupy the same map position");
    int exits = 0, exit_room = 0;
    for (int i = 0; i < lv->nrooms; ++i) {
        const groom *room = lv->rooms[i];
        for (int s = 0; s < SIDES; ++s) {
            const int target = room->links[s];
            if (target) {
                const groom *other = level_room(lv, target);
                if (!other) FAIL("room %d links to missing room %d", room->id, target);
                if (other->links[OPPOSITE[s]] != room->id) FAIL("room %d has a non-reciprocal %s link", room->id, SIDE_NAMES[s]);
                if (other->map_x != room->map_x + DX[s] || other->map_y != room->map_y + DY[s])
                    FAIL("room %d has an inconsistent %s map link", room->id, SIDE_NAMES[s]);
            } else if (s == SIDE_LEFT || s == SIDE_RIGHT) {
                const int col = s == SIDE_LEFT ? 0 : 9;
                const int mouse = s == SIDE_RIGHT && lv->mouse_room == room->id;
                for (int row = mouse ? 1 : 0; row < 3; ++row)
                    if (rtile(room, row, col) != 20) FAIL("room %d has an unsealed %s outer edge", room->id, SIDE_NAMES[s]);
            }
        }
        for (int index = 0; index < 30; ++index) {
            const int row = index / 10, col = index % 10, k = room->tiles[index] & 31;
            const int pos = pos_index(room->id, row, col);
            if (k == 20 && row == 0 && room->links[SIDE_UP]) {
                const groom *up = level_room(lv, room->links[SIDE_UP]);
                if (up && rtile(up, 2, col) == 0) FAIL("room %d wall blocks the drop shaft above column %d", room->id, col);
            }
            if (k == 0 && room->mods[index] != 0) FAIL("room %d has decorated or fake empty space at %d,%d", room->id, row, col);
            if (k == 19 && level_tile(lv, level_adjacent(lv, pos, 0, 1)) == 20)
                FAIL("room %d torch at %d,%d is hidden by the wall to its right", room->id, row, col);
            if (k == 19 && fake_wall(lv, level_adjacent(lv, pos, 0, 1)))
                FAIL("room %d torch at %d,%d is hidden by a fake wall", room->id, row, col);
            if (k == 10 && room->mods[index] == 0) FAIL("room %d potion at %d,%d is an empty flask", room->id, row, col);
            if (k == 18) {
                if (row != 1 || rtile(room, 0, col) != 20 || rtile(room, 2, col) != 20)
                    FAIL("room %d chomper at %d,%d lacks solid anchors", room->id, row, col);
                for (int cc = col - 1; cc <= col + 1; cc += 2)
                    if (cc >= 0 && cc < 10 && !in_safe(rtile(room, row, cc)))
                        FAIL("room %d chomper needs a safe waiting tile on both sides", room->id);
            }
            if (k == 20 && row == 2 && rtile(room, 1, col) == 0) FAIL("room %d has an isolated wall below a gap at column %d", room->id, col);
            if (k == 16) {
                ++exits;
                exit_room = room->id;
                if (col > 7 || rtile(room, row, col + 1) != 17) FAIL("room %d exit halves are malformed", room->id);
                if (col < 1 || !in_safe(rtile(room, row, col - 1)) || !in_safe(rtile(room, row, col + 2)))
                    FAIL("room %d exit lacks approach space", room->id);
            }
            if (k == 17 && (col == 0 || rtile(room, row, col - 1) != 16)) FAIL("room %d contains an orphan exit half", room->id);
        }
        if (room->has_guard && !in_safe(rtile(room, room->guard.row, room->guard.col)))
            FAIL("room %d guard has no safe standing tile", room->id);
    }
    if (exits != 1) FAIL("generated level must contain exactly one exit");
    const groom *start_room = level_room(lv, lv->start.room);
    if (!start_room || !in_safe(rtile(start_room, lv->start.row, lv->start.col))) FAIL("start position is not a safe standing tile");
    if (exit_room == lv->start.room) FAIL("the exit cannot be used in the start room");
    gset buttons, targets;
    memset(&buttons, 0, sizeof buttons);
    memset(&targets, 0, sizeof targets);
    for (int i = 0; i < lv->nevents; ++i) {
        const gevent *e = &lv->events[i];
        const int b = point_pos(e->button);
        for (int j = 0; j < i; ++j)
            if (!strcmp(lv->events[j].id, e->id)) FAIL("duplicate event ID or pressure plate");
        if (buttons.in[b]) FAIL("duplicate event ID or pressure plate");
        buttons.in[b] = 1;
        if (level_tile(lv, b) != (e->close ? 6 : 15) || !e->ntargets) FAIL("event %s has a missing or mismatched pressure plate", e->id);
        for (int t = 0; t < e->ntargets; ++t) {
            const int p = point_pos(e->targets[t]);
            if (level_tile(lv, p) != 4 && level_tile(lv, p) != 16) FAIL("event %s targets a non-gate tile", e->id);
            if (!e->close) targets.in[p] = 1;
        }
    }
    for (int i = 0; i < lv->nrooms; ++i)
        for (int index = 0; index < 30; ++index) {
            const int k = lv->rooms[i]->tiles[index] & 31, p = pos_index(lv->rooms[i]->id, index / 10, index % 10);
            if ((k == 6 || k == 15) && !buttons.in[p]) FAIL("room %d contains an unbound pressure plate", lv->rooms[i]->id);
            if ((k == 4 || k == 16) && !targets.in[p]) FAIL("room %d contains a gate without an opener", lv->rooms[i]->id);
        }
    return 1;
}

static int start_pos(const glevel *lv) { return pos_index(lv->start.room, lv->start.row, lv->start.col); }

int validate_route(const glevel *lv, char *err, size_t n) {
    /* Every main-route room separates the start from the exit, whatever the tiles. */
    for (int r = 1; r + 1 < lv->nmain; ++r) {
        const int required = lv->main_route[r];
        uint8_t seen[GEN_ROOMS + 1] = {0};
        int pending[256], np = 0;
        pending[np++] = lv->start.room;
        while (np) {
            const int id = pending[--np];
            if (id == required || seen[id]) continue;
            seen[id] = 1;
            const groom *room = level_room(lv, id);
            for (int s = 0; s < SIDES && room; ++s)
                if (room->links[s] && np < 256) pending[np++] = room->links[s];
        }
        if (seen[lv->main_route[lv->nmain - 1]]) FAIL("shortcut bypasses main-route room %d", required);
    }
    const int start = start_pos(lv);
    gset reached, opened;
    uint8_t activated[GEN_EVENTS];
    play(lv, start, 0, NULL, NULL, &reached, &opened, activated);
    if (!exit_reached(lv, &reached, &opened)) FAIL("exit has no route using jumps, climbs and one-row safe drops");
    for (int i = 0; i < lv->nevents; ++i)
        if (!lv->events[i].close && !activated[i]) FAIL("an opener is unreachable or depends on its own locked gate");
    uint8_t rooms_reached[GEN_ROOMS + 1] = {0};
    for (int p = 0; p < GEN_POSITIONS; ++p)
        if (reached.in[p]) rooms_reached[pos_room(p)] = 1;
    for (int i = 0; i < lv->nrooms; ++i)
        if (!rooms_reached[lv->rooms[i]->id]) FAIL("a generated room is unreachable on the safe movement graph");
    for (int id = 1; id <= GEN_ROOMS; ++id)
        if (rooms_reached[id] && !level_room(lv, id)) FAIL("a generated room is unreachable on the safe movement graph");
    int jam[GEN_EVENTS];
    jam_tiles(lv, jam);
    const int limit = lv->gate_frames ? lv->gate_frames : GATE_FRAMES;
    grun_full runs[128];
    const int nruns = gate_runs_full(lv, runs, 128);
    gset mouse;
    mouse_gates(lv, &mouse);
    ggraph *graph = malloc(sizeof *graph), *other = malloc(sizeof *other);
    int ok = 1;
    for (int gate = 0; gate < GEN_POSITIONS && ok; ++gate) {
        if (!opened.in[gate] || level_tile(lv, gate) != 4) continue;
        int events[GEN_EVENTS], ne = 0, return_gate = 0;
        for (int i = 0; i < lv->nevents; ++i) {
            if (lv->events[i].close) continue;
            for (int t = 0; t < lv->events[i].ntargets; ++t)
                if (point_pos(lv->events[i].targets[t]) == gate) { events[ne++] = i; break; }
        }
        for (int i = 0; i < ne; ++i) return_gate |= starts_with(lv->events[events[i]].id, "return_gate_");
        movement_graph(graph, lv, &opened, NULL, 0, 2, NULL, -1);
        gset without_gates = opened, without;
        without_gates.in[gate] = 0;
        movement_graph(other, lv, &without_gates, NULL, 0, 2, NULL, -1);
        reachable(other, start, &without);
        int exit_without = 0;
        for (int p = 0; p < GEN_POSITIONS && !exit_without; ++p) exit_without = without.in[p] && level_tile(lv, p) == 16;
        if (exit_without && !return_gate) {
            gset sealed, shut_reach, shut_open;
            uint8_t act[GEN_EVENTS];
            memset(&sealed, 0, sizeof sealed);
            sealed.in[gate] = 1;
            play(lv, start, 0, NULL, &sealed, &shut_reach, &shut_open, act);
            int bypass = 0;
            for (int p = 0; p < GEN_POSITIONS && !bypass; ++p) bypass = shut_reach.in[p] && shut_open.in[p] && level_tile(lv, p) == 16;
            if (bypass) { snprintf(err, n, "gate in room %d can be bypassed on the route to the exit", pos_room(gate)); ok = 0; break; }
        }
        if (mouse.in[gate]) continue;
        int usable = 0;
        for (int i = 0; i < ne && ok; ++i) {
            const gevent *e = &lv->events[events[i]];
            gset after;
            reachable(graph, point_pos(e->button), &after);
            int exit_after = 0;
            for (int p = 0; p < GEN_POSITIONS && !exit_after; ++p) exit_after = after.in[p] && level_tile(lv, p) == 16;
            if (!after.in[gate] || !exit_after) {
                snprintf(err, n, "gate in room %d cannot be reached again after its switch", pos_room(gate));
                ok = 0;
                break;
            }
            int frames = INF;
            for (int r = 0; r < nruns; ++r)
                if (runs[r].event == events[i] && runs[r].gate == gate) frames = runs[r].frames;
            if (!starts_with(e->id, "reopen_") && (jam[events[i]] >= 0 || frames <= limit)) usable = 1;
        }
        if (!ok) break;
        if (!usable) {
            snprintf(err, n, "gate in room %d is too far from its switch in room %d", pos_room(gate), ne ? lv->events[events[0]].button.room : 0);
            ok = 0;
            break;
        }
        gset near_set;
        reachable(other, start, &near_set);
        for (int direction = -1; direction <= 1 && ok; direction += 2) {
            const int beyond = level_adjacent(lv, gate, 0, direction);
            if (beyond < 0 || near_set.in[beyond] || !graph->node[beyond]) continue;
            gset far_reached, far_opened;
            uint8_t act[GEN_EVENTS];
            play(lv, beyond, 0, NULL, NULL, &far_reached, &far_opened, act);
            if (!exit_reached(lv, &far_reached, &far_opened)) {
                snprintf(err, n, "passing the gate in room %d before other switches locks the player out of the exit", pos_room(gate));
                ok = 0;
            }
        }
    }
    if (ok && !lv->starts_with_sword) {
        uint8_t guarded[GEN_ROOMS + 1] = {0};
        for (int i = 0; i < lv->nrooms; ++i) guarded[lv->rooms[i]->id] = (uint8_t)lv->rooms[i]->has_guard;
        gset none, before;
        memset(&none, 0, sizeof none);
        movement_graph(graph, lv, &none, guarded, 0, 2, NULL, -1);
        reachable(graph, start, &before);
        int found = 0;
        for (int p = 0; p < GEN_POSITIONS && !found; ++p) {
            if (!before.in[p] || level_tile(lv, p) != 22) continue;
            for (int d = -1; d <= 1 && !found; d += 2) {
                const int q = level_adjacent(lv, p, 0, d);
                found = q >= 0 && before.in[q];
            }
        }
        if (!found) { snprintf(err, n, "no pickable sword is reachable before an enemy encounter"); ok = 0; }
    }
    free(graph);
    free(other);
    return ok;
}

/* collapsed: the level after every loose floor has fallen, and the gates jammed open for good by it. */
static void collapsed(const glevel *lv, glevel *after, gset *open_for_good) {
    level_copy(after, lv);
    gset jammed;
    memset(&jammed, 0, sizeof jammed);
    memset(open_for_good, 0, sizeof *open_for_good);
    for (int i = 0; i < after->nrooms; ++i) {
        groom *room = after->rooms[i];
        for (int index = 0; index < 30; ++index) {
            if ((room->tiles[index] & 31) != T_LOOSE) continue;
            room->tiles[index] = 0;
            room->mods[index] = 0;
            int pos = pos_index(room->id, index / 10, index % 10);
            while ((pos = level_adjacent(after, pos, 1, 0)) >= 0) {
                groom *below = level_room(after, pos_room(pos));
                const int at = pos % 30, k = below->tiles[at] & 31;
                if (k == 0 || k == T_LOOSE) continue;
                if (k == T_OPENER || k == T_CLOSER) jammed.in[pos] = 1;
                if (k == 1 || k == 2 || k == 10 || k == T_OPENER || k == T_CLOSER) {
                    below->tiles[at] = T_DEBRIS;
                    below->mods[at] = 0;
                } else if (k == 19) below->tiles[at] = 30;
                break;
            }
        }
    }
    int kept = 0;
    for (int i = 0; i < after->nevents; ++i) {
        const gevent *e = &after->events[i];
        if (!jammed.in[point_pos(e->button)]) after->events[kept++] = *e;
        else if (!e->close)
            for (int t = 0; t < e->ntargets; ++t) open_for_good->in[point_pos(e->targets[t])] = 1;
    }
    after->nevents = kept;
}

int validate_loose_collapse(const glevel *lv, char *err, size_t n) {
    int any = 0;
    for (int i = 0; i < lv->nrooms && !any; ++i)
        for (int k = 0; k < 30 && !any; ++k) any = (lv->rooms[i]->tiles[k] & 31) == T_LOOSE;
    if (!any) return 1;
    glevel *after = malloc(sizeof *after);
    gset preset, reached, opened;
    uint8_t act[GEN_EVENTS];
    collapsed(lv, after, &preset);
    play(after, start_pos(after), 0, &preset, NULL, &reached, &opened, act);
    int ok = 0;
    for (int p = 0; p < GEN_POSITIONS && !ok; ++p) ok = reached.in[p] && opened.in[p] && level_tile(after, p) == 16;
    free(after);
    if (!ok) FAIL("the exit cannot be reached once the loose floors have fallen");
    return 1;
}

/* Strongly connected components (Tarjan, iterative). */
static void components(const ggraph *g, int *comp) {
    static int index[GEN_POSITIONS], low[GEN_POSITIONS], stack[GEN_POSITIONS], work[GEN_POSITIONS], edge[GEN_POSITIONS];
    static uint8_t on[GEN_POSITIONS];
    int counter = 0, sp = 0;
    for (int p = 0; p < GEN_POSITIONS; ++p) index[p] = -1, comp[p] = -1, on[p] = 0;
    for (int root = 0; root < GEN_POSITIONS; ++root) {
        if (!g->node[root] || index[root] >= 0) continue;
        int wp = 0;
        work[wp] = root;
        edge[wp++] = 0;
        index[root] = low[root] = counter++;
        stack[sp++] = root;
        on[root] = 1;
        while (wp) {
            const int node = work[wp - 1];
            int advanced = 0;
            while (edge[wp - 1] < g->count[node]) {
                const int child = g->target[node][edge[wp - 1]++];
                if (!g->node[child]) continue;
                if (index[child] < 0) {
                    index[child] = low[child] = counter++;
                    stack[sp++] = child;
                    on[child] = 1;
                    work[wp] = child;
                    edge[wp++] = 0;
                    advanced = 1;
                    break;
                }
                if (on[child] && index[child] < low[node]) low[node] = index[child];
            }
            if (advanced) continue;
            --wp;
            if (wp && low[node] < low[work[wp - 1]]) low[work[wp - 1]] = low[node];
            if (low[node] == index[node]) {
                int member;
                do {
                    member = stack[--sp];
                    on[member] = 0;
                    comp[member] = index[node];
                } while (member != node);
            }
        }
    }
}

int validate_no_softlock(const glevel *lv, char *err, size_t n) {
    const int start = start_pos(lv);
    gset reached, opened;
    uint8_t act[GEN_EVENTS];
    play(lv, start, 0, NULL, NULL, &reached, &opened, act);
    ggraph *g = malloc(sizeof *g);
    movement_graph(g, lv, &opened, NULL, 0, 2, NULL, -1);
    static int comp[GEN_POSITIONS];
    components(g, comp);
    static uint8_t checked[GEN_POSITIONS];
    memset(checked, 0, sizeof checked);
    int ok = 1;
    for (int pos = 0; pos < GEN_POSITIONS && ok; ++pos) {
        if (!reached.in[pos] || !g->node[pos]) continue;
        for (int e = 0; e < g->count[pos] && ok; ++e) {
            const int target = g->target[pos][e];
            if (g->kind[pos][e] == MV_LOOSE_FALL || comp[target] == comp[pos] || checked[comp[target]]) continue;
            checked[comp[target]] = 1;
            gset fr, fo;
            uint8_t a2[GEN_EVENTS];
            play(lv, target, 0, NULL, NULL, &fr, &fo, a2);
            if (!exit_reached(lv, &fr, &fo)) {
                snprintf(err, n, "a one-way move into room %d leaves the player unable to reach the exit", pos_room(target));
                ok = 0;
            }
        }
    }
    free(g);
    return ok;
}

/* --- generate.py's rules ------------------------------------------------------------------------------------------- */

static int validate_useful_gates(const glevel *lv, char *err, size_t n) {
    for (int i = 0; i < lv->nevents; ++i) {
        const gevent *e = &lv->events[i];
        int gates = 0;
        for (int t = 0; t < e->ntargets; ++t) {
            const groom *room = level_room(lv, e->targets[t].room);
            if (!room || rtile(room, e->targets[t].row, e->targets[t].col) != T_GATE) continue;
            ++gates;
            for (int row = 0; row < e->targets[t].row; ++row)
                if (rtile(room, row, e->targets[t].col) != T_WALL)
                    FAIL("room %d violates the useful-gate rule: gate can be bypassed from above", room->id);
            if (e->close || starts_with(e->id, "reopen_") || starts_with(e->id, "mouse_")) continue;
            const groom *button_room = level_room(lv, e->button.room);
            if (button_room->id == room->id) FAIL("room %d violates the useful-gate rule: opener is beside its gate", room->id);
            if (rtile(button_room, e->button.row, e->button.col) != T_OPENER) FAIL("event %s does not originate at an opener plate", e->id);
            int links = 0, to_gate = 0;
            for (int s = 0; s < SIDES; ++s) {
                links += button_room->links[s] != 0;
                to_gate |= button_room->links[s] == room->id;
            }
            if (links != 1 && !to_gate) FAIL("room %d violates the useful-gate rule: opener must occupy a dead-end side branch", room->id);
        }
        if (starts_with(e->id, "open_gate_") && !gates) FAIL("event %s does not target a gate", e->id);
    }
    return 1;
}

static int validate_exit_clearance(const glevel *lv, char *err, size_t n) {
    for (int i = 0; i < lv->nrooms; ++i) {
        const groom *room = lv->rooms[i];
        for (int row = 0; row < 3; ++row)
            for (int col = 0; col < 10; ++col) {
                if (rtile(room, row, col) != T_EXIT_LEFT) continue;
                if (col >= 9 || rtile(room, row, col + 1) != T_EXIT_RIGHT) FAIL("room %d has malformed exit door halves", room->id);
                if (!room->links[SIDE_LEFT] && col < 2) FAIL("room %d exit is too close to the left outer wall", room->id);
                if (!room->links[SIDE_RIGHT] && col + 1 > 7) FAIL("room %d exit is too close to the right outer wall", room->id);
                int above[2] = {T_EMPTY, T_EMPTY};
                if (row) above[0] = rtile(room, row - 1, col), above[1] = rtile(room, row - 1, col + 1);
                else if (room->links[SIDE_UP]) {
                    const groom *up = level_room(lv, room->links[SIDE_UP]);
                    above[0] = rtile(up, 2, col);
                    above[1] = rtile(up, 2, col + 1);
                }
                if (above[0] != T_EMPTY || above[1] != T_EMPTY) FAIL("room %d exit door is covered from above", room->id);
            }
    }
    return 1;
}

static int validate_sword_before_guards(const glevel *lv, char *err, size_t n) {
    if (lv->starts_with_sword) return 1;
    uint8_t guarded[GEN_ROOMS + 1] = {0};
    int any = 0;
    for (int i = 0; i < lv->nrooms; ++i)
        if (lv->rooms[i]->has_guard) guarded[lv->rooms[i]->id] = 1, any = 1;
    if (!any) return 1;
    if (guarded[lv->start.room]) FAIL("unarmed player starts in a room containing an enemy");
    uint8_t reach[GEN_ROOMS + 1] = {0};
    int pending[256], np = 0;
    pending[np++] = lv->start.room;
    while (np) {
        const int id = pending[--np];
        if (reach[id] || guarded[id]) continue;
        reach[id] = 1;
        const groom *room = level_room(lv, id);
        for (int s = 0; s < SIDES && room; ++s)
            if (room->links[s] && np < 256) pending[np++] = room->links[s];
    }
    for (int id = 1; id <= GEN_ROOMS; ++id) {
        if (!reach[id]) continue;
        const groom *room = level_room(lv, id);
        for (int k = 0; k < 30; ++k) {
            if ((room->tiles[k] & 31) != T_SWORD) continue;
            const int row = k / 10, col = k % 10;
            for (int c = col - 1; c <= col + 1; c += 2)
                if (c >= 0 && c <= 9 && rtile(room, row, c) == T_FLOOR) return 1;
        }
    }
    FAIL("unarmed route has no pickable sword before the first enemy encounter");
}

static int validate_jump_gap_clearance(const glevel *lv, char *err, size_t n) {
    for (int i = 0; i < lv->nrooms; ++i) {
        const groom *room = lv->rooms[i];
        for (int row = 1; row <= 2; ++row) {
            int col = 0;
            while (col < 10) {
                if (rtile(room, row, col) != T_EMPTY) { ++col; continue; }
                const int start = col;
                while (col < 10 && rtile(room, row, col) == T_EMPTY) ++col;
                const int end = col - 1;
                const int bounded = start > 0 && end < 9 && in_floors(rtile(room, row, start - 1)) && in_floors(rtile(room, row, end + 1));
                if (bounded && end - start < 3)
                    for (int c = start; c <= end; ++c)
                        if (rtile(room, row - 1, c) != T_EMPTY)
                            FAIL("room %d jump gap %d-%d has apparent ceiling tiles above it", room->id, start, end);
            }
        }
    }
    return 1;
}

static int validate_drop_landings(const glevel *lv, char *err, size_t n) {
    gset opened;
    all_open_targets(lv, &opened);
    ggraph *g = malloc(sizeof *g);
    movement_graph(g, lv, &opened, NULL, 0, 2, NULL, -1);
    int ok = 1;
    for (int pos = 0; pos < GEN_POSITIONS && ok; ++pos) {
        if (!g->node[pos]) continue;
        for (int e = 0; e < g->count[pos] && ok; ++e) {
            if (g->kind[pos][e] != MV_DROP) continue;
            const int target = g->target[pos][e];
            const groom *tr = level_room(lv, pos_room(target)), *pr = level_room(lv, pos_room(pos));
            const int step = tr->map_x * 10 + pos_col(target) > pr->map_x * 10 + pos_col(pos) ? 1 : -1;
            const int beyond = level_adjacent(lv, target, 0, step);
            const int k = level_tile(lv, beyond);
            if (beyond < 0 || in_safe(k) || k == T_WALL || k == T_GATE || k == 3) continue;
            if ((k == T_EMPTY || k == T_LOOSE) && in_safe(level_tile(lv, level_adjacent(lv, beyond, 1, 0)))) continue;
            snprintf(err, n, "room %d drop lands beside a hazard at column %d", pos_room(target), pos_col(beyond));
            ok = 0;
        }
    }
    free(g);
    return ok;
}

static int validate_guard_grounds(const glevel *lv, char *err, size_t n) {
    for (int i = 0; i < lv->nrooms; ++i) {
        const groom *room = lv->rooms[i];
        if (!room->has_guard) continue;
        const int start = pos_index(room->id, room->guard.row, room->guard.col);
        for (int step = -1; step <= 1; step += 2) {
            int pos = start, beyond = -1;
            for (int k = 0; k < 40; ++k) {
                beyond = level_adjacent(lv, pos, 0, step);
                if (beyond < 0 || !in_floors(level_tile(lv, beyond)) || level_tile(lv, beyond) == 4) break;
                pos = beyond;
            }
            if (beyond < 0 || level_tile(lv, beyond) != T_EMPTY) continue;
            const int below = level_adjacent(lv, beyond, 1, 0);
            if (below >= 0 && in_floors(level_tile(lv, below)))
                FAIL("room %d guard's floor ends in a one-row ledge at room %d column %d", room->id, pos_room(beyond), pos_col(beyond));
        }
    }
    return 1;
}

static int validate_explorable(const glevel *lv, char *err, size_t n) {
    const int start = start_pos(lv);
    gset reached, opened, mouse;
    uint8_t act[GEN_EVENTS];
    play(lv, start, 0, NULL, NULL, &reached, &opened, act);
    mouse_gates(lv, &mouse);
    ggraph *g = malloc(sizeof *g), *h = malloc(sizeof *h);
    int any_mouse = 0;
    for (int p = 0; p < GEN_POSITIONS && !any_mouse; ++p) any_mouse = mouse.in[p];
    if (any_mouse) {
        gset without = opened, r2;
        for (int p = 0; p < GEN_POSITIONS; ++p)
            if (mouse.in[p]) without.in[p] = 0;
        movement_graph(g, lv, &without, NULL, 0, 2, NULL, -1);
        reachable(g, start, &r2);
        for (int p = 0; p < GEN_POSITIONS; ++p) reached.in[p] = reached.in[p] && r2.in[p];
    }
    glevel *after = malloc(sizeof *after);
    gset preset, both;
    collapsed(lv, after, &preset);
    movement_graph(g, lv, &opened, NULL, 0, 2, NULL, -1);
    both = opened;
    for (int p = 0; p < GEN_POSITIONS; ++p) both.in[p] |= preset.in[p];
    movement_graph(h, after, &both, NULL, 0, 2, NULL, -1);
    /* The union of both graphs: every position of either, with the moves of both. */
    for (int p = 0; p < GEN_POSITIONS; ++p) {
        if (!h->node[p]) continue;
        if (!g->node[p]) { g->node[p] = 1; g->count[p] = 0; }
        for (int e = 0; e < h->count[p]; ++e) {
            int found = 0;
            for (int f = 0; f < g->count[p] && !found; ++f) found = g->target[p][f] == h->target[p][e];
            if (!found && g->count[p] < GRAPH_EDGES) {
                g->target[p][g->count[p]] = h->target[p][e];
                g->kind[p][g->count[p]++] = h->kind[p][e];
            }
        }
    }
    /* Targets of the union are all positions of it. */
    static int comp[GEN_POSITIONS];
    components(g, comp);
    const int home = g->node[start] ? comp[start] : -1;
    int ok = 1;
    for (int p = 0; p < GEN_POSITIONS && ok; ++p)
        if (reached.in[p] && (!g->node[p] || comp[p] != home)) {
            snprintf(err, n, "rooms [%d] cannot be left back towards the start", pos_room(p));
            ok = 0;
        }
    free(after);
    free(g);
    free(h);
    return ok;
}

static int validate_link_crossings(const glevel *lv, char *err, size_t n) {
    gset opened;
    all_open_targets(lv, &opened);
    const int feather = feather_any(lv);
    static uint8_t crossing[GEN_ROOMS + 1][GEN_ROOMS + 1];
    memset(crossing, 0, sizeof crossing);
    ggraph *g = malloc(sizeof *g);
    glevel *after = malloc(sizeof *after);
    gset unused;
    for (int pass = 0; pass < 2; ++pass) {
        if (pass) collapsed(lv, after, &unused);
        movement_graph(g, pass ? after : lv, &opened, NULL, 0, 2, NULL, feather);
        for (int p = 0; p < GEN_POSITIONS; ++p)
            if (g->node[p])
                for (int e = 0; e < g->count[p]; ++e)
                    if (pos_room(p) != pos_room(g->target[p][e])) crossing[pos_room(p)][pos_room(g->target[p][e])] = 1;
    }
    free(g);
    free(after);
    for (int i = 0; i < lv->nrooms; ++i) {
        const groom *room = lv->rooms[i];
        for (int s = 0; s < SIDES; ++s) {
            const int other = room->links[s];
            if (!other || crossing[room->id][other]) continue;
            int one_way = 0;
            for (int k = 0; k < lv->none_way && !one_way; ++k) one_way = lv->one_way[k][0] == other && lv->one_way[k][1] == room->id;
            if (one_way) continue;
            FAIL("room %d %s link to room %d has no safe crossing", room->id, SIDE_NAMES[s], other);
        }
    }
    return 1;
}

int validate_generation_rules(const glevel *lv, char *err, size_t n) {
    return validate_structure(lv, err, n) && validate_useful_gates(lv, err, n) && validate_exit_clearance(lv, err, n) &&
           validate_sword_before_guards(lv, err, n) && validate_jump_gap_clearance(lv, err, n) &&
           validate_drop_landings(lv, err, n) && validate_guard_grounds(lv, err, n) && validate_explorable(lv, err, n) &&
           validate_route(lv, err, n) && validate_link_crossings(lv, err, n) && validate_loose_collapse(lv, err, n) &&
           validate_no_softlock(lv, err, n);
}

/* --- native.py ------------------------------------------------------------------------------------------------------ */

int level_encode(const glevel *lv, const uint8_t *base, uint8_t out[LEVEL_SIZE]) {
    memcpy(out, base, LEVEL_SIZE);
    uint8_t one[256] = {0}, two[256] = {0};
    uint8_t mods[GEN_ROOMS + 1][30];
    int next = 0;
    for (int i = 0; i < lv->nrooms; ++i) memcpy(mods[lv->rooms[i]->id], lv->rooms[i]->mods, 30);
    uint8_t tiles[GEN_ROOMS + 1][30];
    for (int i = 0; i < lv->nrooms; ++i) memcpy(tiles[lv->rooms[i]->id], lv->rooms[i]->tiles, 30);
    /* Event compilation sets the plates' modifiers to their first index in the tables. */
    for (int i = 0; i < lv->nevents; ++i) {
        const gevent *e = &lv->events[i];
        if (!e->ntargets || next + e->ntargets > 256) return 0;
        const int b = e->button.row * 10 + e->button.col;
        tiles[e->button.room][b] = (uint8_t)((tiles[e->button.room][b] & 0xE0) | (e->close ? 6 : 15));
        mods[e->button.room][b] = (uint8_t)next;
        for (int t = 0; t < e->ntargets; ++t) {
            const int room = e->targets[t].room, pos = e->targets[t].row * 10 + e->targets[t].col;
            one[next] = (uint8_t)((pos & 31) | ((room & 3) << 5) | (t == e->ntargets - 1 ? 0x80 : 0));
            two[next] = (uint8_t)((room & 0x1C) << 3);
            ++next;
        }
    }
    int highest = 0;
    uint8_t active[GEN_ROOMS + 1] = {0};
    for (int i = 0; i < lv->nrooms; ++i) {
        const groom *room = lv->rooms[i];
        const int k = room->id - 1;
        active[room->id] = 1;
        if (room->id > highest) highest = room->id;
        uint8_t m[30];
        memcpy(m, mods[room->id], 30);
        for (int x = 0; x < 30; ++x)
            if ((tiles[room->id][x] & 31) == 10 && m[x] >= 8 && m[x] % 8 == 0) m[x] >>= 3;
        memcpy(out + 30 * k, tiles[room->id], 30);
        memcpy(out + 720 + 30 * k, m, 30);
        for (int s = 0; s < SIDES; ++s) out[1952 + 4 * k + s] = (uint8_t)room->links[s];
        out[2049 + k] = (uint8_t)room->map_x;
        out[2073 + k] = (uint8_t)room->map_y;
        if (room->has_guard) {
            const gguard *g = &room->guard;
            out[2119 + k] = (uint8_t)(g->row * 10 + g->col);
            out[2143 + k] = g->left ? 255 : 0;
            out[2167 + k] = (uint8_t)(58 + g->col * 14);
            out[2191 + k] = 0;
            out[2215 + k] = (uint8_t)g->skill;
            out[2239 + k] = 0;
            out[2263 + k] = (uint8_t)g->colour;
        } else {
            out[2119 + k] = 255;
            out[2143 + k] = out[2167 + k] = out[2191 + k] = out[2215 + k] = out[2239 + k] = out[2263 + k] = 0;
        }
    }
    for (int id = 1; id <= GEN_ROOMS; ++id) {
        if (active[id]) continue;
        const int k = id - 1;
        memset(out + 30 * k, 0, 30);
        memset(out + 720 + 30 * k, 0, 30);
        memset(out + 1952 + 4 * k, 0, 4);
        out[2049 + k] = out[2073 + k] = 0;
        out[2119 + k] = 255;
        out[2143 + k] = out[2167 + k] = out[2191 + k] = out[2215 + k] = out[2239 + k] = out[2263 + k] = 0;
    }
    out[2048] = (uint8_t)highest;
    out[2112] = (uint8_t)lv->start.room;
    out[2113] = (uint8_t)(lv->start.row * 10 + lv->start.col);
    out[2114] = lv->start_left ? 255 : 0;
    memcpy(out + 1440, one, 256);
    memcpy(out + 1696, two, 256);
    return 1;
}

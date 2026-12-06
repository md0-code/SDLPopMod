/* generate.py in C, the level made from the plan: the exit door, the rooms carved, gates and their switches solved
 * against the route checks, closers, nested gates, reopening plates, rewards, guards, the sword, potions, dressing,
 * the scripted features, and the candidates compared by their difficulty report (generate()). */
#include "internal.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ATTEMPTS 300
#define CANDIDATES 5
#define MORE_CANDIDATES 10
#define MOUSE_PLATE 8

typedef struct bstate {
    gen *g;
    int ids[MAX_CELLS];                  /* node index -> room number */
    int order[MAX_CELLS];
    int is_gate[MAX_CELLS];
    gpoint start;
    int start_left;
    gevent provisional;
    gevent gate_events[GEN_EVENTS];
    int ngate;
    gevent closer_events[GEN_EVENTS];
    int ncloser;
    unsigned moves;
    int min_runup, gate_frames, starts_with_sword;
    int main_route[GEN_ROOMS], nmain;
    int one_way[GEN_ROOMS][2], none_way;
    glevel scratch;
} bstate;

static void tile_set(groom *room, int row, int col, int tile, int mod) {
    room->tiles[row * 10 + col] = (uint8_t)tile;
    room->mods[row * 10 + col] = (uint8_t)mod;
}

/* _level: the rooms in walking order with the events given. */
static void make_level(bstate *s, glevel *lv, const gevent *extra, int nextra, int with_provisional) {
    gen *g = s->g;
    lv->nrooms = g->nnodes;
    for (int i = 0; i < g->nnodes; ++i) lv->rooms[i] = &g->nodes[s->order[i]].room;
    lv->start = s->start;
    lv->start_left = s->start_left;
    lv->nevents = 0;
    if (with_provisional) lv->events[lv->nevents++] = s->provisional;
    for (int i = 0; i < s->ngate; ++i) lv->events[lv->nevents++] = s->gate_events[i];
    for (int i = 0; i < s->ncloser; ++i) lv->events[lv->nevents++] = s->closer_events[i];
    for (int i = 0; i < nextra; ++i) lv->events[lv->nevents++] = extra[i];
    lv->moves = s->moves;
    lv->min_runup = s->min_runup;
    lv->gate_frames = s->gate_frames;
    lv->starts_with_sword = s->starts_with_sword;
    memcpy(lv->main_route, s->main_route, sizeof s->main_route);
    lv->nmain = s->nmain;
    memcpy(lv->one_way, s->one_way, sizeof s->one_way);
    lv->none_way = s->none_way;
    lv->mouse_room = 0;
}

static void sync(bstate *s) {
    gen *g = s->g;
    for (int i = 0; i < g->nnodes; ++i) {
        cell *n = &g->nodes[i];
        for (int row = 0; row < 3; ++row)
            for (int col = 0; col < 10; ++col) {
                const int raw = n->grid[row][col];
                const int dflt = raw == T_POTION ? n->room.mods[row * 10 + col] : 0;
                tile_set(&n->room, row, col, raw, n->mods[row][col] >= 0 ? n->mods[row][col] : dflt);
            }
    }
}

static int row_get(const cell *n, int col, int dflt) { return col >= 0 && col <= 9 && n->rows[col] >= 0 ? n->rows[col] : dflt; }

/* _plain: floor columns with `level` tiles of level ground on each side. */
static int plain(const cell *n, int level, int drop_safe, int *out) {
    colset edges = 0;
    if (link_get(n, SIDE_LEFT) >= 0) edges |= cbit(1);
    if (link_get(n, SIDE_RIGHT) >= 0) edges |= cbit(8);
    const int landing = n->ports[SIDE_UP];
    const colset ports = port_cols(n);
    int k = 0;
    for (int col = 0; col < 10; ++col) {
        const int row = n->rows[col];
        if (row < 0) continue;
        if (!(1 <= col && col <= 8) || cin(ports, col) || n->grid[row][col] != T_FLOOR) continue;
        if (cin(n->used, col - 1) || cin(n->used, col) || cin(n->used, col + 1)) continue;
        int level_ok = 1;
        for (int c = col - level; c <= col + level; ++c)
            if (c >= 0 && c <= 9 && row_get(n, c, row) != row) level_ok = 0;
        if (!level_ok) continue;
        const int reach = level > (drop_safe ? 2 : 1) ? level : (drop_safe ? 2 : 1);
        int near_gap = 0;
        for (int c = col - reach; c <= col + reach; ++c) near_gap |= cin(n->gaps, c) || cin(n->holes, c);
        if (near_gap) continue;
        if (drop_safe) {
            if (cin(edges, col) || (landing >= 0 && abs(col - landing) <= 2)) continue;
            if (row_get(n, col - 2, 3) < row || row_get(n, col + 2, 3) < row) continue;
        }
        out[k++] = col;
    }
    return k;
}

static void route_span(const cell *n, int *lo, int *hi) {
    int points[32], np = 0;
    for (int i = 0; i < n->nlinks; ++i) points[np++] = port_col(n, n->link_target[i]);
    np += pyset_list(&n->waypoints, points + np);
    if (np == 1) points[np++] = port_col(n, n->link_target[0]);
    *lo = *hi = points[0];
    for (int i = 1; i < np; ++i) {
        if (points[i] < *lo) *lo = points[i];
        if (points[i] > *hi) *hi = points[i];
    }
}

static void room_order(gen *g, int *order) {
    int no = 0;
    uint32_t placed = 0;
    for (int i = 0; i < g->main_count; ++i) {
        order[no++] = i;
        placed |= 1u << i;
        int pending[MAX_CELLS], np = 0;
        for (int k = g->main_count; k < g->nnodes; ++k)
            if (g->nodes[k].attach == i) pending[np++] = k;
        while (np) {
            int best = 0;
            for (int k = 1; k < np; ++k)
                if (pending[k] < pending[best]) best = k;
            const int other = pending[best];
            memmove(&pending[best], &pending[best + 1], sizeof(int) * (size_t)(np - best - 1));
            --np;
            order[no++] = other;
            placed |= 1u << other;
            for (int k = g->main_count; k < g->nnodes; ++k)
                if (g->nodes[k].attach == other && !(placed & (1u << k))) pending[np++] = k;
        }
    }
}

static int far_col(gen *g, cell *n, int near) {
    if (n->objective_col >= 0 && n->objective_col <= 9 && n->switch_col < 0 && n->grid[row_get(n, n->objective_col, 0)][n->objective_col] == T_FLOOR &&
        !cin(n->used, n->objective_col))
        return n->objective_col;
    const int entry = entry_col(n);
    int cols[10], options[10], no = 0;
    const int nc = plain(n, 1, 0, cols);
    for (int i = 0; i < nc; ++i)
        if (abs(cols[i] - entry) >= 3 && !cin(n->hall, cols[i])) options[no++] = cols[i];
    if (!no) {
        const colset ports = port_cols(n);
        for (int col = 0; col < 10; ++col) {
            const int row = n->rows[col];
            if (row < 0) continue;
            if (n->grid[row][col] == T_FLOOR && !cin(ports, col) && !cin(n->used, col) && !cin(n->hall, col)) options[no++] = col;
        }
    }
    if (!no) gen_fail(g, "room %d has no free floor for its objective", n->index);
    int best = options[0];
    for (int i = 1; i < no; ++i)
        if (near ? abs(options[i] - entry) < abs(best - entry) : abs(options[i] - entry) > abs(best - entry)) best = options[i];
    return best;
}

static gpoint switch_at(bstate *s, cell *n, int col) {
    gen *g = s->g;
    if (col < 0 && n->switch_col >= 0 && n->switch_col <= 9 && n->grid[row_get(n, n->switch_col, 0)][n->switch_col] == T_FLOOR) col = n->switch_col;
    if (col < 0) col = far_col(g, n, g->prof.timing[1] < 0.8);
    const int row = n->rows[col];
    n->grid[row][col] = T_OPENER;
    n->used |= crange(col - 1, col + 2);
    pyset_add(&n->waypoints, col);
    return (gpoint){s->ids[n->index], row, col};
}

typedef struct gspot { int node, col; } gspot;

static int gate_spots(bstate *s, const int *candidates, int ncand, gspot *out) {
    gen *g = s->g;
    int k = 0;
    for (int ci = 0; ci < ncand; ++ci) {
        const cell *n = &g->nodes[candidates[ci]];
        int cols[10];
        const int nc = plain(n, 1, 0, cols);
        pyrand_shuffle(&g->rng, cols, nc, sizeof(int));
        int on;
        if (n->is_main && link_side_of(n, n->index + 1) >= 0) on = n->index + 1;
        else {
            int list[SIDES];
            const int nl = onward(g, n, list);
            on = nl ? list[nl - 1] : -1;
        }
        int a = entry_col(n), b = on >= 0 ? port_col(n, on) : 9;
        if (a > b) { const int t = a; a = b; b = t; }
        for (int pass = 0; pass < 2; ++pass)
            for (int i = 0; i < nc; ++i) {
                const int between = a < cols[i] && cols[i] < b;
                if (between == !pass) out[k++] = (gspot){candidates[ci], cols[i]};
            }
    }
    return k;
}

typedef struct ranked { int k0; double k1; int order, node, col; } ranked;

static int ranked_less(const ranked *a, const ranked *b) {
    if (a->k0 != b->k0) return a->k0 < b->k0;
    if (a->k1 != b->k1) return a->k1 < b->k1;
    return a->order < b->order;
}

/* The level with the gate at `pos` targeted (or without it, pos < 0), for _place_gate. */
typedef void (*build_fn)(bstate *s, int pos, glevel *out, void *ctx);

/* _place_gate: the gate on the spot whose switch run best matches the band; 0 when none blocks the route. */
static int place_gate(bstate *s, const gspot *spots, int nspots, gpoint button, build_fn build, void *ctx, double low,
                      double high, int limit, int far, int slot_first, int *out_node, int *out_row, int *out_col) {
    gen *g = s->g;
    glevel *probe = &s->scratch;
    build(s, -1, probe, ctx);
    gset opened;
    memset(&opened, 0, sizeof opened);
    for (int i = 0; i < probe->nevents; ++i)
        if (!probe->events[i].close)
            for (int t = 0; t < probe->events[i].ntargets; ++t)
                opened.in[pos_index(probe->events[i].targets[t].room, probe->events[i].targets[t].row, probe->events[i].targets[t].col)] = 1;
    ggraph *graph = malloc(sizeof *graph);
    if (!graph) gen_fail(g, "out of memory");
    movement_graph(graph, probe, &opened, NULL, 0, probe->min_runup ? probe->min_runup : 2, NULL, -1);
    ranked list[64];
    int nr = 0;
    const int from = pos_index(button.room, button.row, button.col);
    for (int order = 0; order < nspots && nr < 64; ++order) {
        const cell *n = &g->nodes[spots[order].node];
        const int col = spots[order].col;
        const int frames = travel_frames(probe, graph, from, pos_index(n->room.id, n->rows[col], col));
        if (frames >= 1 << 29) continue;
        const double share = frames / (double)GATE_WINDOW;
        ranked r = {0, 0.0, order, spots[order].node, col};
        if (far) {
            if (frames <= GATE_WINDOW + 8) continue;
            r.k0 = 0;
            r.k1 = order;
        } else if (frames > limit) continue;
        else if (slot_first && order == 0) { r.k0 = -1; r.k1 = 0; }
        else if (low <= share && share <= high) { r.k0 = 0; r.k1 = fabs(share - (low + high) / 2); }
        else if (share < low) { r.k0 = 1; r.k1 = -share; }
        else { r.k0 = 2; r.k1 = share; }
        list[nr++] = r;
    }
    free(graph);
    for (int i = 1; i < nr; ++i) {
        const ranked v = list[i];
        int j = i - 1;
        while (j >= 0 && ranked_less(&v, &list[j])) { list[j + 1] = list[j]; --j; }
        list[j + 1] = v;
    }
    char err[256];
    for (int i = 0; i < nr; ++i) {
        cell *n = &g->nodes[list[i].node];
        const int col = list[i].col, row = n->rows[col];
        groom *room = &n->room;
        uint8_t saved_t[3], saved_m[3];
        for (int r = 0; r <= row; ++r) saved_t[r] = room->tiles[r * 10 + col], saved_m[r] = room->mods[r * 10 + col];
        for (int r = 0; r < row; ++r) tile_set(room, r, col, T_WALL, 0);
        tile_set(room, row, col, T_GATE, 0);
        build(s, pos_index(room->id, row, col), probe, ctx);
        if (!validate_route(probe, err, sizeof err)) {
            for (int r = 0; r <= row; ++r) room->tiles[r * 10 + col] = saved_t[r], room->mods[r * 10 + col] = saved_m[r];
            continue;
        }
        n->used |= cbit(col);
        for (int r = 0; r < row; ++r) n->grid[r][col] = T_WALL;
        n->grid[row][col] = T_GATE;
        *out_node = list[i].node;
        *out_row = row;
        *out_col = col;
        return 1;
    }
    return 0;
}

/* with_gate: the level with the puzzle's event aimed at the gate. */
typedef struct gate_ctx { gevent event; } gate_ctx;

static void with_gate(bstate *s, int pos, glevel *out, void *ctx) {
    gate_ctx *c = ctx;
    if (pos < 0) { make_level(s, out, NULL, 0, 1); return; }
    gevent trial = c->event;
    trial.ntargets = 1;
    trial.targets[0] = (gpoint){pos_room(pos), pos_row(pos), pos_col(pos)};
    make_level(s, out, &trial, 1, 1);
}

static int jam_ledge(gen *g, cell *n) {
    const int row = n->jam_row, col = n->jam_col, step = n->jam_step;
    const int run[4] = {col - 2 * step, col - step, col, col + step};
    for (int k = 0; k < 4; ++k) {
        const int c = run[k];
        if (row_get(n, c, -1) != row || n->grid[row][c] != T_FLOOR || n->grid[row - 1][c] != T_EMPTY)
            gen_fail(g, "switch room has no space for a jam ledge");
    }
    n->grid[row - 1][col - step] = T_FLOOR;
    n->grid[row - 1][col] = T_LOOSE;
    for (int k = 0; k < 4; ++k) n->used |= cbit(run[k]);
    return col;
}

static void reopen_gates(bstate *s) {
    gen *g = s->g;
    int gates[GEN_EVENTS], ng = 0;
    for (int i = 0; i < s->ngate; ++i)
        if (!s->gate_events[i].close)
            for (int t = 0; t < s->gate_events[i].ntargets; ++t) {
                const gpoint p = s->gate_events[i].targets[t];
                const int v = pos_index(p.room, p.row, p.col);
                int dup = 0;
                for (int k = 0; k < ng; ++k) dup |= gates[k] == v;
                if (!dup) gates[ng++] = v;
            }
    for (int i = 1; i < ng; ++i) {
        const int v = gates[i];
        int j = i - 1;
        while (j >= 0 && gates[j] > v) { gates[j + 1] = gates[j]; --j; }
        gates[j + 1] = v;
    }
    ggraph *graph = malloc(sizeof *graph);
    if (!graph) gen_fail(g, "out of memory");
    for (int gi = 0; gi < ng; ++gi) {
        const int room_id = pos_room(gates[gi]), row = pos_row(gates[gi]), col = pos_col(gates[gi]);
        glevel *probe = &s->scratch;
        make_level(s, probe, NULL, 0, 1);
        gset opened, near;
        memset(&opened, 0, sizeof opened);
        for (int i = 0; i < probe->nevents; ++i)
            if (!probe->events[i].close)
                for (int t = 0; t < probe->events[i].ntargets; ++t)
                    opened.in[pos_index(probe->events[i].targets[t].room, probe->events[i].targets[t].row, probe->events[i].targets[t].col)] = 1;
        opened.in[gates[gi]] = 0;
        movement_graph(graph, probe, &opened, NULL, 0, 2, NULL, -1);
        reachable(graph, pos_index(s->start.room, s->start.row, s->start.col), &near);
        cell *n = NULL;
        for (int k = 0; k < g->nnodes; ++k)
            if (s->ids[k] == room_id) n = &g->nodes[k];
        for (int side = -1; side <= 1; side += 2) {
            if (col + side >= 0 && col + side <= 9 && near.in[pos_index(room_id, row, col + side)]) continue;
            static const int DIST[3] = {2, 1, 3};
            for (int di = 0; di < 3; ++di) {
                const int c = col + side * DIST[di];
                if (!(1 <= c && c <= 8) || cin(n->used, c) || n->grid[row][c] != T_FLOOR) continue;
                int bad = 0;
                for (int x = c - 1; x <= c + 1 && !bad; ++x)
                    if (row_get(n, x, -1) != row || n->grid[row][x] == T_EMPTY || n->grid[row][x] == T_LOOSE) bad = 1;
                if (bad) continue;
                const int a = col < c ? col : c, b = col > c ? col : c;
                for (int x = a + 1; x < b && !bad; ++x)
                    if (row_get(n, x, -1) != row) bad = 1;
                if (bad) continue;
                n->grid[row][c] = T_OPENER;
                tile_set(&n->room, row, c, T_OPENER, 0);
                n->used |= cbit(c);
                gevent *e = &s->gate_events[s->ngate++];
                memset(e, 0, sizeof *e);
                snprintf(e->id, sizeof e->id, "reopen_%d_%d_%d", room_id, row, col);
                e->button = (gpoint){room_id, row, c};
                e->ntargets = 1;
                e->targets[0] = (gpoint){room_id, row, col};
                break;
            }
        }
    }
    free(graph);
}

static int place_closer(bstate *s, cell *gate_node, int row, int col, int gate_event) {
    gen *g = s->g;
    glevel *probe = &s->scratch;
    make_level(s, probe, NULL, 0, 1);
    gset opened, near;
    memset(&opened, 0, sizeof opened);
    for (int i = 0; i < probe->nevents; ++i)
        if (!probe->events[i].close)
            for (int t = 0; t < probe->events[i].ntargets; ++t)
                opened.in[pos_index(probe->events[i].targets[t].room, probe->events[i].targets[t].row, probe->events[i].targets[t].col)] = 1;
    const int gate_room = s->ids[gate_node->index];
    opened.in[pos_index(gate_room, row, col)] = 0;
    ggraph *graph = malloc(sizeof *graph);
    if (!graph) gen_fail(g, "out of memory");
    movement_graph(graph, probe, &opened, NULL, 0, 2, NULL, -1);
    reachable(graph, pos_index(s->start.room, s->start.row, s->start.col), &near);
    free(graph);
    (void)gate_event;
    int side = 0;
    for (int d = -1; d <= 1 && !side; d += 2)
        if (col + d >= 0 && col + d <= 9 && near.in[pos_index(gate_room, row, col + d)]) side = d;
    if (!side) return 0;
    groom *room = &gate_node->room;
    char err[256];
    for (int distance = 2; distance <= 4; ++distance) {
        const int c = col + side * distance;
        if (!(1 <= c && c <= 8) || cin(gate_node->used, c) || cin(gate_node->gaps, c)) continue;
        int bad = 0;
        for (int x = c - 1; x <= c + 1 && !bad; ++x)
            if (row_get(gate_node, x, -1) != row || gate_node->grid[row][x] != T_FLOOR) bad = 1;
        if (bad) continue;
        if (row > 0 && gate_node->grid[row - 1][c] != T_EMPTY) continue;
        gevent closer;
        memset(&closer, 0, sizeof closer);
        snprintf(closer.id, sizeof closer.id, "close_trap_%d", gate_room);
        closer.button = (gpoint){gate_room, row, c};
        closer.close = 1;
        closer.ntargets = 1;
        closer.targets[0] = (gpoint){gate_room, row, col};
        tile_set(room, row, c, T_CLOSER, 0);
        tile_set(room, row, col, T_GATE, 1);
        make_level(s, probe, &closer, 1, 1);
        if (!validate_route(probe, err, sizeof err)) {
            tile_set(room, row, c, T_FLOOR, 0);
            tile_set(room, row, col, T_GATE, 0);
            continue;
        }
        gate_node->grid[row][c] = T_CLOSER;
        gate_node->used |= crange(c - 1, c + 2);
        gate_node->mods[row][col] = 1;
        s->closer_events[s->ncloser++] = closer;
        return 1;
    }
    return 0;
}

/* _nest's with_inner: the route gate's event aimed at the inner gate too, and the inner switch's own event. */
typedef struct nest_ctx { int event; gevent inner; } nest_ctx;

static void with_inner(bstate *s, int pos, glevel *out, void *ctx) {
    nest_ctx *c = ctx;
    if (pos < 0) { make_level(s, out, NULL, 0, 1); return; }
    const gpoint target = {pos_room(pos), pos_row(pos), pos_col(pos)};
    /* [open_exit] + kept + [outer, opening] + the closers */
    make_level(s, out, NULL, 0, 1);
    int n = 1;
    for (int i = 0; i < s->ngate; ++i)
        if (i != c->event) out->events[n++] = s->gate_events[i];
    gevent outer = s->gate_events[c->event];
    outer.targets[outer.ntargets++] = target;
    out->events[n++] = outer;
    gevent opening = c->inner;
    opening.ntargets = 1;
    opening.targets[0] = target;
    out->events[n++] = opening;
    for (int i = 0; i < s->ncloser; ++i) out->events[n++] = s->closer_events[i];
    out->nevents = n;
}

static void nest(bstate *s, int bi, int event) {
    gen *g = s->g;
    branch *b = &g->branches[bi];
    cell *first = &g->nodes[b->cells[0]], *side_room = &g->nodes[b->switch_cell];
    const gpoint button = switch_at(s, side_room, -1);
    sync(s);
    nest_ctx ctx;
    memset(&ctx, 0, sizeof ctx);
    ctx.event = event;
    snprintf(ctx.inner.id, sizeof ctx.inner.id, "open_gate_%d", s->ids[side_room->index]);
    ctx.inner.button = button;
    const int on = b->cells[1];
    int a = entry_col(first), c2 = port_col(first, on);
    if (a > c2) { const int t = a; a = c2; c2 = t; }
    int cols[10];
    const int nc = plain(first, 1, 0, cols);
    gspot spots[16];
    int ns = 0;
    for (int i = 0; i < nc; ++i)
        if (a < cols[i] && cols[i] < c2) spots[ns++] = (gspot){first->index, cols[i]};
    pyrand_shuffle(&g->rng, spots, ns, sizeof(gspot));
    if (b->inner_slot >= 0) {
        gspot reordered[17];
        int k = 0;
        reordered[k++] = (gspot){first->index, b->inner_slot};
        for (int i = 0; i < ns; ++i)
            if (spots[i].col != b->inner_slot) reordered[k++] = spots[i];
        memcpy(spots, reordered, sizeof(gspot) * (size_t)k);
        ns = k;
    }
    int node, row, col;
    if (!place_gate(s, spots, ns, button, with_inner, &ctx, 0.0, 1.0, profile_gate_frames(&g->prof), 0, 0, &node, &row, &col))
        gen_fail(g, "no gate position blocks the route near its switch");
    const gpoint target = {s->ids[node], row, col};
    s->gate_events[event].targets[s->gate_events[event].ntargets++] = target;
    gevent inner = ctx.inner;
    inner.ntargets = 1;
    inner.targets[0] = target;
    s->gate_events[s->ngate++] = inner;
}

static void disguise(bstate *s, cell *n) {
    gen *g = s->g;
    cell *parent = &g->nodes[n->attach];
    const int side = link_side_of(parent, n->index);
    const int col = side == SIDE_RIGHT ? 9 : 0, row = parent->ports[side];
    parent->grid[row][col] = T_FLOOR;
    parent->mods[row][col] = FAKE_WALL;
    for (int r = 0; r < row; ++r) parent->grid[r][col] = T_WALL;
    parent->used |= cbit(col);
}

static int is_floor(int t) {
    static const int FLOORS[] = {1, 2, 3, 4, 5, 6, 7, 8, 10, 11, 13, 14, 15, 16, 17, 18, 19, 21, 22, 23, 24, 25, 30};
    for (size_t i = 0; i < sizeof FLOORS / sizeof FLOORS[0]; ++i)
        if (FLOORS[i] == t) return 1;
    return 0;
}

static int ledge_end(const cell *n, int row, int col, int step) {
    while (0 <= col + step && col + step <= 9 && is_floor(n->grid[row][col + step])) col += step;
    const int beyond = col + step;
    if (!(0 <= beyond && beyond <= 9) || n->grid[row][beyond] != T_EMPTY) return 0;
    if (row < 2) return is_floor(n->grid[row + 1][beyond]);
    return cin(n->holes, beyond);
}

static int guard_cols(const cell *n, int *out) {
    int lo, hi;
    route_span(n, &lo, &hi);
    const int entry = entry_col(n);
    int cols[10], k = 0;
    const int nc = plain(n, 2, 1, cols);
    for (int i = 0; i < nc; ++i) {
        const int col = cols[i];
        const int near = col + (entry > col ? 3 : -3);
        if (!(lo < col && col < hi) || abs(col - entry) < 3) continue;
        if (cin(n->gaps, near) || row_get(n, near, n->rows[col]) != n->rows[col]) continue;
        if (ledge_end(n, n->rows[col], col, -1) || ledge_end(n, n->rows[col], col, 1)) continue;
        out[k++] = col;
    }
    return k;
}

static void decorate(gen *g, cell *n) {
    typedef struct rc { int row, col; } rc;
    rc floors[30];
    int nf = 0;
    const colset ports = port_cols(n);
    for (int row = 0; row < 3; ++row)
        for (int col = 1; col < 9; ++col)
            if (n->grid[row][col] == T_FLOOR && !cin(n->used, col) && !cin(ports, col)) floors[nf++] = (rc){row, col};
    pyrand_shuffle(&g->rng, floors, nf, sizeof(rc));
    static const int CHOICES[4] = {0, 1, 1, 2};
    const int take = CHOICES[pyrand_below(&g->rng, 4)];
    for (int i = 0; i < nf && i < take; ++i) n->grid[floors[i].row][floors[i].col] = T_TORCH;
}

static int flat_runs(const cell *n, int out[10][3]) {
    int cols[10], nc = 0, k = 0;
    for (int c = 0; c < 10; ++c)
        if (n->rows[c] >= 0) cols[nc++] = c;
    if (!nc) return 0;
    int start = cols[0];
    for (int i = 0; i < nc; ++i) {
        const int prev = cols[i];
        const int has_next = i + 1 < nc;
        const int col = has_next ? cols[i + 1] : 0;
        if (!has_next || col != prev + 1 || n->rows[col] != n->rows[prev]) {
            out[k][0] = n->rows[prev];
            out[k][1] = start;
            out[k][2] = prev;
            ++k;
            start = col;
        }
    }
    return k;
}

static int add_ledges(gen *g, cell *n, double loose_share) {
    int loose = 0, runs[10][3];
    const int nr = flat_runs(n, runs);
    for (int ri = 0; ri < nr; ++ri) {
        const int row = runs[ri][0], first = runs[ri][1], last = runs[ri][2];
        if (row != 2 || last - first < 3 || pyrand_random(&g->rng) < 0.5) continue;
        const int length = pyrand_randint(&g->rng, 2, 4 < last - first ? 4 : last - first);
        const int start = pyrand_randint(&g->rng, first, last - length + 1);
        int cols[4], nc = 0;
        for (int col = start; col < start + length; ++col)
            if (!cin(n->holes, col)) cols[nc++] = col;
        int bad = 0;
        for (int i = 0; i < nc && !bad; ++i)
            for (int c = cols[i] - 1; c <= cols[i] + 1 && !bad; ++c) bad = cin(n->gaps, c) || cin(n->used, c);
        if (bad) continue;
        for (int i = 0; i < nc && !bad; ++i) bad = n->grid[0][cols[i]] != T_EMPTY;
        if (bad) continue;
        for (int i = 0; i < nc; ++i) n->grid[0][cols[i]] = T_FLOOR;
        for (int i = 0; i < nc; ++i)
            if (pyrand_random(&g->rng) < loose_share && n->grid[2][cols[i]] == T_FLOOR && n->grid[1][cols[i]] == T_EMPTY) {
                n->grid[0][cols[i]] = T_LOOSE;
                ++loose;
            }
    }
    return loose;
}

static void dress(bstate *s, const uint8_t timed[MAX_CELLS][10]) {
    gen *g = s->g;
    const profile *p = &g->prof;
    const int rooms = g->nnodes;
    int spikes = 0, loose = 0;
    for (int i = 0; i < g->nnodes; ++i)
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 10; ++c) {
                spikes += g->nodes[i].grid[r][c] == T_SPIKES;
                loose += g->nodes[i].grid[r][c] == T_LOOSE;
            }
    long want_spikes = py_round_int(p->spikes * rooms) - spikes, want_loose = py_round_int(p->loose * rooms) - loose;
    if (p->difficulty == DIFF_EASY && want_loose > 1) want_loose = 1;
    int order[MAX_CELLS], no = 0;
    for (int i = 0; i < g->nnodes; ++i)
        if (i != 0 && !g->nodes[i].deep_hole) order[no++] = i;
    pyrand_shuffle(&g->rng, order, no, sizeof(int));
    for (int oi = 0; oi < no; ++oi) {
        if (want_spikes <= 0 && want_loose <= 0) break;
        cell *n = &g->nodes[order[oi]];
        int lo, hi;
        route_span(n, &lo, &hi);
        int cols[10], spots[10], ns = 0;
        const int nc = plain(n, 1, 1, cols);
        for (int i = 0; i < nc; ++i)
            if (lo < cols[i] && cols[i] < hi && !cin(n->hall, cols[i])) spots[ns++] = cols[i];
        pyrand_shuffle(&g->rng, spots, ns, sizeof(int));
        for (int si = 0; si < ns && si < 2; ++si) {
            const int col = spots[si], row = n->rows[col];
            if (cin(n->used, col) || cin(n->used, col - 1) || cin(n->used, col + 1)) continue;
            int on_run = timed[n->index][col];
            for (int k = 0; k < n->nspans && !on_run; ++k) on_run = n->spans[k][0] <= col && col <= n->spans[k][1];
            if (want_spikes > 0 && !on_run && pyrand_random(&g->rng) < 0.6) {
                n->grid[row][col] = T_SPIKES;
                --want_spikes;
            } else if (want_loose > 0 && row <= 1) {
                n->grid[row][col] = T_LOOSE;
                n->grid[row + 1][col] = T_FLOOR;
                --want_loose;
            } else if (want_loose > 0 && row == 2 && n->grid[1][col] == T_EMPTY && n->grid[0][col] == T_EMPTY && p->difficulty != DIFF_EASY) {
                n->grid[1][col] = T_LOOSE;
                --want_loose;
            } else continue;
            n->used |= crange(col - 1, col + 2);
        }
    }
}

static void clear_hidden_torches(bstate *s) {
    gen *g = s->g;
    for (int oi = 0; oi < g->nnodes; ++oi) {
        groom *room = &g->nodes[s->order[oi]].room;
        for (int row = 0; row < 3; ++row)
            for (int col = 0; col < 10; ++col) {
                if ((room->tiles[row * 10 + col] & 31) != T_TORCH) continue;
                groom *right = room;
                if (col == 9) {
                    right = NULL;
                    for (int k = 0; k < g->nnodes; ++k)
                        if (g->nodes[k].room.id == room->links[SIDE_RIGHT]) right = &g->nodes[k].room;
                }
                if (!right) { tile_set(room, row, col, T_FLOOR, 0); continue; }
                const int index = row * 10 + (col + 1) % 10;
                if ((right->tiles[index] & 31) == T_WALL || ((right->tiles[index] & 31) == T_FLOOR && right->mods[index] == FAKE_WALL))
                    tile_set(room, row, col, T_FLOOR, 0);
            }
    }
}

static const bstate *g_current_build;
static int is_gate_index(int index) { return g_current_build && g_current_build->is_gate[index]; }

static void place_sword(gen *g, int start_col) {
    int first = g->main_count;
    for (int i = 0; i < g->nnodes; ++i) {
        const cell *n = &g->nodes[i];
        if (!n->has_guard) continue;
        const int v = n->is_main ? n->index : g->branches[n->branch].attach;
        if (v < first) first = v;
    }
    int rooms[MAX_CELLS], nr = 0;
    for (int i = 1; i < first; ++i) rooms[nr++] = i;
    int kept = 0;
    for (int i = 0; i < nr; ++i)
        if (!is_gate_index(rooms[i]) && !g->nodes[rooms[i]].deep_hole) rooms[kept++] = rooms[i];
    nr = kept;
    pyrand_shuffle(&g->rng, rooms, nr, sizeof(int));
    rooms[nr++] = 0;
    for (int ri = 0; ri < nr; ++ri) {
        cell *n = &g->nodes[rooms[ri]];
        int cols[10], options[10], no = 0;
        const int nc = plain(n, 1, 0, cols);
        const colset ports = port_cols(n);
        for (int i = 0; i < nc; ++i) {
            const int col = cols[i];
            if (cin(n->hall, col) || cin(ports, col) || cin(n->used, col) || n->grid[n->rows[col]][col] != T_FLOOR) continue;
            if (n->index == 0 && col == start_col) continue;
            options[no++] = col;
        }
        if (no) {
            const int col = options[pyrand_below(&g->rng, (uint32_t)no)];
            n->grid[n->rows[col]][col] = T_SWORD;
            n->used |= cbit(col);
            return;
        }
    }
    gen_fail(g, "no floor on the route for the sword");
}

/* --- the report ---------------------------------------------------------------------------------------------------- */

typedef struct placed_t {
    int nested, jams, trap_gates, hidden_routes, secrets, exit_detour, slow_fall_drop, hidden_ceilings, double_drops, loops;
} placed_t;

static double report_score(const glevel *lv, const placed_t *pl, const profile *p, int *missing_any) {
    int counts[3] = {0, 0, 0};   /* loose, spikes, chompers */
    for (int i = 0; i < lv->nrooms; ++i)
        for (int k = 0; k < 30; ++k) {
            const int t = lv->rooms[i]->tiles[k] & 31;
            if (t == T_LOOSE) counts[0]++;
            if (t == T_SPIKES) counts[1]++;
            if (t == T_CHOMPER) counts[2]++;
        }
    const int rooms = lv->nrooms;
    const double profile_value[3] = {p->loose, p->spikes, p->chompers};
    double shortfall_sum = 0;
    int any_shortfall = 0;
    for (int k = 0; k < 3; ++k) {
        const double density = py_round((double)counts[k] / rooms, 2), target = py_round(profile_value[k], 2);
        if (density < 0.7 * target) {
            shortfall_sum += py_round(target - density, 2);
            any_shortfall = 1;
        }
    }
    const int expected[10][2] = {
        {pl->nested, p->nested.lo}, {pl->jams, p->jams.lo}, {pl->trap_gates, p->trap_gates.lo},
        {pl->hidden_routes, p->hidden_routes.lo}, {pl->secrets, p->secrets.lo}, {pl->exit_detour, p->exit_detour.lo},
        {pl->slow_fall_drop, p->feather}, {pl->hidden_ceilings, p->hidden_mandatory},
        {pl->double_drops, p->double_drops.lo}, {pl->loops, p->loops.lo}};
    double missing = 0;
    int any_missing = 0;
    for (int k = 0; k < 10; ++k)
        if (expected[k][0] < expected[k][1]) {
            missing += k == 9 ? 2.0 : 1.0;
            any_missing = 1;
        }
    grun runs[64];
    const int nruns = gate_runs(lv, runs, 64);
    double tightest = -1;
    for (int i = 0; i < nruns; ++i) {
        if (runs[i].jammed) continue;
        const double share = py_round(runs[i].frames / (double)GATE_WINDOW, 2);
        if (share > tightest) tightest = share;
    }
    const int timing = tightest >= 0 && p->timing[0] != 0.0 && tightest < p->timing[0];
    double total = 0.0;
    if (any_shortfall) total += shortfall_sum;
    if (any_missing) total += missing;
    if (timing) total += 0.5;
    *missing_any = any_missing;
    return py_round(total, 3);
}

/* --- _generate ------------------------------------------------------------------------------------------------------- */

static void mouse_event(bstate *s, cell *n, int room_id, int gate, int row, gevent *e) {
    (void)s;
    const int lo = gate == 4 ? 5 : gate - 4, hi = gate == 4 ? 9 : gate;
    for (int r = 0; r < row; ++r) {
        n->grid[r][gate] = T_WALL;
        for (int col = lo; col < hi; ++col) n->grid[r][col] = T_EMPTY;
    }
    n->grid[row][gate] = T_GATE;
    n->grid[0][6] = T_WALL;
    n->grid[0][7] = n->grid[0][9] = T_FLOOR;
    n->grid[0][MOUSE_PLATE] = T_OPENER;
    n->grid[1][9] = n->grid[2][9] = T_WALL;
    memset(e, 0, sizeof *e);
    snprintf(e->id, sizeof e->id, "mouse_gate");
    e->button = (gpoint){room_id, 0, MOUSE_PLATE};
    e->ntargets = 1;
    e->targets[0] = (gpoint){room_id, row, gate};
}

static void generate_once(gen *g, uint64_t seed, int attempt, int room_count, int starts_with_sword, uint32_t skip,
                          unsigned features, gen_result *out, placed_t *pl) {
    char label[32];
    snprintf(label, sizeof label, "level:%d", attempt);
    pyrand_seed_label(&g->rng, seed, label);
    topology(g, room_count);
    const int main_count = g->main_count;
    cell *exit_node = &g->nodes[main_count - 1], *start_node = &g->nodes[0];
    int hidden_routes, hidden_ceilings, slow_fall_drop;
    mark_rooms(g, &hidden_routes, &hidden_ceilings, &slow_fall_drop);
    prefer_ports(g);
    assign_ports(g);

    /* The exit door: four columns of level floor away from the entry. */
    const int entry = entry_col(exit_node);
    int door_rows[3], ndr = 0;
    if (link_get(exit_node, SIDE_UP) >= 0) { door_rows[ndr++] = 1; door_rows[ndr++] = 2; }
    else { door_rows[ndr++] = 0; door_rows[ndr++] = 1; door_rows[ndr++] = 2; }
    const colset ports = port_cols(exit_node);
    int pmin = 100, pmax = -100;
    for (int c = -8; c <= 23; ++c)
        if (cin(ports, c)) { if (c < pmin) pmin = c; if (c > pmax) pmax = c; }
    typedef struct zone { int first, row, width; } zone;
    zone zones[32];
    int nz = 0;
    if (features & FEAT_MIRROR) {
        for (int first = 0; first <= 1; ++first)
            for (int r = 0; r < ndr; ++r)
                if (pmin > first + 7) zones[nz++] = (zone){first, door_rows[r], 8};
    } else if (features & FEAT_MOUSE) {
        const int up = exit_node->ports[SIDE_UP];
        if (link_get(exit_node, SIDE_RIGHT) < 0 && !(up >= 6 && up <= 9)) {
            if (pmax < 3) zones[nz++] = (zone){3, 2, 6};
            for (int first = 1; first <= 2; ++first)
                for (int r = 0; r < ndr; ++r)
                    if (door_rows[r] > 0 && pmin > first + 5) zones[nz++] = (zone){first, door_rows[r], 6};
        }
    } else {
        for (int first = 1; first < 6; ++first)
            for (int r = 0; r < ndr; ++r) {
                if (crange(first, first + 4) & ports) continue;
                int nearest = 100;
                for (int c = first; c < first + 4; ++c)
                    if (abs(entry - c) < nearest) nearest = abs(entry - c);
                if (nearest >= 2) zones[nz++] = (zone){first, door_rows[r], 4};
            }
    }
    pyrand_shuffle(&g->rng, zones, nz, sizeof(zone));
    int zi = -1;
    for (int i = 0; i < nz; ++i) {
        for (int c = 0; c < 10; ++c) exit_node->fixed[c] = -1;
        for (int c = zones[i].first; c < zones[i].first + zones[i].width; ++c) exit_node->fixed[c] = zones[i].row;
        int dummy[10];
        if (terrain(g, exit_node, 0, dummy)) { zi = i; break; }
    }
    if (zi < 0) gen_fail(g, "exit room has no space for the door");
    const int first = zones[zi].first, width = zones[zi].width;
    const int door_col = (features & FEAT_MOUSE) && first == 3 ? 6 : first + 1;
    const int mouse_gate = (features & FEAT_MOUSE) ? (first == 3 ? 4 : first + 4) : -1;
    const colset zone_cols = crange(first, first + width);
    exit_node->reserved |= zone_cols;
    const int skeleton_node = (features & FEAT_SKELETON) ? reserve_skeleton(g) : -1;
    pyset_add(&exit_node->waypoints, door_col);

    for (int i = 0; i < g->nnodes; ++i) reserve_ports(&g->nodes[i]);
    for (int i = 0; i < g->nnodes; ++i) {
        cell *n = &g->nodes[i];
        if (n->plug) {
            const int hole = n->ports[SIDE_DOWN];
            cell *room = n->plug_up ? &g->nodes[link_get(n, SIDE_DOWN)] : n;
            const int row = n->plug_up ? 0 : 2;
            int found = 0;
            const int cands[2] = {hole + 2, hole - 2};
            for (int k = 0; k < 2 && !found; ++k) {
                const int col = cands[k];
                if (1 <= col && col <= 8 && !cin(room->reserved, col) && fix_run(g, room, &col, 1, row)) {
                    room->reserved |= cbit(col);
                    n->hint_col = col;
                    found = 1;
                }
            }
            if (!found) {
                n->plug = 0;
                hidden_routes -= 1;
                hidden_ceilings -= n->plug_up;
            }
        }
        if (n->deep_hole) {
            const int hole = n->ports[SIDE_DOWN], e = entry_col(n);
            const int step = e > hole ? 1 : -1;
            const colset landing = n->ports[SIDE_UP] >= 0 ? crange(n->ports[SIDE_UP] - 1, n->ports[SIDE_UP] + 2) : 0;
            int spot = -100, found = 0;
            for (spot = hole + 2 * step; step > 0 ? spot < e + step : spot > e + step; spot += step)
                if (0 <= spot && spot <= 9 && !cin(n->reserved & ~landing, spot) && fix_run(g, n, &spot, 1, 0)) { found = 1; break; }
            if (!found) gen_fail(g, "no floor for the slow-fall potion before its drop");
            n->reserved |= cbit(spot);
            n->potion_col = spot;
        }
    }
    reserve_jams(g);
    reserve_return(g);
    for (int i = main_count; i < g->nnodes; ++i) {
        cell *n = &g->nodes[i];
        const int kind = g->branches[n->branch].kind;
        if (kind == B_SECRET) {
            const int side = link_side_of(n, n->attach);
            int lo, hi, cols[10], nc = 0;
            span_of(n, &lo, &hi);
            for (int c = lo; c <= hi; ++c) cols[nc++] = c;
            fix_run(g, n, cols, nc, n->ports[side]);
        }
        int on[SIDES];
        if (!onward(g, n, on) && (kind == B_EXIT || kind == B_TREASURE || kind == B_HIDDEN || kind == B_SECRET)) reserve_objective(n);
    }
    plan_gates(g);
    settle_timing(g);
    /* One set of guard pictures per level (seg000.c load_lev_spr): beside a waking skeleton every guard is a skeleton. */
    const int skeletons = (features & (FEAT_SKELETON | FEAT_SKELETON_GUARDS)) != 0;
    plan_guards(g, skeletons);
    int kinds_placed[CHALLENGE_KINDS] = {0}, jumps[CHALLENGE_KINDS] = {0};
    const int ddrops = claim_double_drops(g);
    claim_jumps(g, jumps);
    plan_challenges(g, kinds_placed);
    for (int i = 0; i < g->nnodes; ++i) {
        cell *n = &g->nodes[i];
        int rows[10];
        if (!terrain(g, n, 1, rows)) gen_fail(g, "room %d terrain is infeasible", n->index);
        memcpy(n->rows, rows, sizeof rows);
        if (n->ports[SIDE_DOWN] >= 0) n->holes = cbit(n->ports[SIDE_DOWN]);
        carve(n);
        apply_challenges(n);
        if (n->pit_col >= 0 || n->skeleton_col >= 0) {
            const int pit = n->pit_col >= 0 ? n->pit_col : n->skeleton_col + 1;
            n->grid[2][pit] = T_EMPTY;
            n->gaps |= cbit(pit);
            n->used |= cbit(pit);
        }
        if (n->skeleton_col >= 0) n->used |= crange(n->skeleton_col - 3, n->skeleton_col + 3);
    }
    exit_node->used |= crange(door_col - 1, door_col + 3);
    exit_node->used |= zone_cols;
    exit_node->grid[exit_node->rows[door_col]][door_col] = T_EXIT_LEFT;
    exit_node->grid[exit_node->rows[door_col]][door_col + 1] = T_EXIT_RIGHT;

    const int start_exit = port_col(start_node, g->nodes[1].index);
    int start_col = -1;
    for (int c = 0; c < 10; ++c)
        if (start_node->rows[c] >= 0 && (start_col < 0 || abs(c - start_exit) > abs(start_col - start_exit))) start_col = c;
    if (start_col < 1) start_col = 1;
    if (start_col > 8) start_col = 8;
    start_node->used |= crange(start_col - 1, start_col + 2);
    pyset_add(&start_node->waypoints, start_col);

    if (slow_fall_drop) {
        cell *upper = NULL;
        for (int i = 0; i < g->nnodes && !upper; ++i)
            if (g->nodes[i].deep_hole) upper = &g->nodes[i];
        const int col = upper->potion_col;
        if (col < 0 || upper->grid[row_get(upper, col, 0)][col] != T_FLOOR) gen_fail(g, "no floor for the slow-fall potion before its drop");
        upper->grid[upper->rows[col]][col] = T_POTION;
        upper->mods[upper->rows[col]][col] = SLOW_FALL;
        upper->used |= cbit(col);
    }
    for (int i = 0; i < g->nnodes; ++i) {
        cell *n = &g->nodes[i];
        if (!n->plug) continue;
        n->grid[2][n->ports[SIDE_DOWN]] = T_LOOSE;
        cell *room = n->plug_up ? &g->nodes[link_get(n, SIDE_DOWN)] : n;
        const int row = n->plug_up ? 0 : 2;
        if (room->grid[row][n->hint_col] != T_FLOOR) gen_fail(g, "no floor beside a hidden shaft for its hint");
        room->grid[row][n->hint_col] = T_DEBRIS;
        room->used |= cbit(n->hint_col);
    }

    static bstate state;
    bstate *s = &state;
    memset(s, 0, sizeof *s);
    s->g = g;
    g_current_build = s;
    room_order(g, s->order);
    int numbers[GEN_ROOMS], nn = 0;
    for (int n = 1; n <= GEN_ROOMS; ++n)
        if (!(skip & (1u << n))) numbers[nn++] = n;
    for (int k = 0; k < g->nnodes; ++k) s->ids[s->order[k]] = numbers[k];
    for (int k = 0; k < g->nnodes; ++k) {
        cell *n = &g->nodes[s->order[k]];
        memset(&n->room, 0, sizeof n->room);
        n->room.id = s->ids[n->index];
        for (int i = 0; i < n->nlinks; ++i) n->room.links[n->link_side[i]] = s->ids[n->link_target[i]];
    }
    int min_x = 1 << 30, min_y = 1 << 30;
    for (int i = 0; i < g->nnodes; ++i) {
        if (g->nodes[i].x < min_x) min_x = g->nodes[i].x;
        if (g->nodes[i].y < min_y) min_y = g->nodes[i].y;
    }
    for (int i = 0; i < g->nnodes; ++i) {
        g->nodes[i].room.map_x = g->nodes[i].x - min_x;
        g->nodes[i].room.map_y = g->nodes[i].y - min_y;
    }
    sync(s);
    const int start_row = start_node->rows[start_col];
    int left = !(start_exit > start_col);
    const int ahead = start_col + (left ? -1 : 1), behind = start_col - (left ? -1 : 1);
#define BLOCKED(c) (!((c) >= 0 && (c) <= 9) || start_node->grid[start_row][(c)] == T_WALL)
    if (BLOCKED(ahead) && !BLOCKED(behind)) left = !left;
#undef BLOCKED
    s->start = (gpoint){s->ids[start_node->index], start_row, start_col};
    s->start_left = left;
    for (int i = 0; i < g->nnodes; ++i)
        if (g->nodes[i].deep_hole) {
            s->one_way[s->none_way][0] = s->ids[i];
            s->one_way[s->none_way++][1] = s->ids[link_get(&g->nodes[i], SIDE_DOWN)];
        }
    for (int i = 0; i < g->nnodes; ++i)
        if (g->nodes[i].loop_landing) {
            s->one_way[s->none_way][0] = s->ids[link_get(&g->nodes[i], SIDE_UP)];
            s->one_way[s->none_way++][1] = s->ids[i];
        }
    s->moves = profile_moves(&g->prof);
    s->min_runup = g->prof.min_runup ? g->prof.min_runup : 2;
    s->gate_frames = profile_gate_frames(&g->prof);
    s->starts_with_sword = starts_with_sword;
    for (int i = 0; i < main_count; ++i) s->main_route[s->nmain++] = s->ids[i];

    const int exit_room_id = s->ids[exit_node->index];
    const gpoint door = {exit_room_id, exit_node->rows[door_col], door_col};
    memset(&s->provisional, 0, sizeof s->provisional);
    snprintf(s->provisional.id, sizeof s->provisional.id, "open_exit");
    s->provisional.button = (gpoint){exit_room_id, door.row, door_col - 1};
    s->provisional.ntargets = 1;
    s->provisional.targets[0] = door;

    memset(pl, 0, sizeof *pl);
    pl->hidden_routes = hidden_routes;
    pl->hidden_ceilings = hidden_ceilings;
    pl->slow_fall_drop = slow_fall_drop;
    pl->double_drops = ddrops + jumps[C_DDROP] + kinds_placed[C_DDROP];
    int gate_rooms[MAX_BRANCHES], ngr = 0;
    for (int bi = 0; bi < g->nbranches; ++bi) {
        branch *b = &g->branches[bi];
        if (!is_puzzle(b->kind)) continue;
        cell *end = &g->nodes[b->cells[b->ncells - 1]];
        gpoint button = b->kind == B_JAM ? switch_at(s, end, jam_ledge(g, end)) : switch_at(s, end, -1);
        sync(s);
        const int last = b->attach + GATE_REACH[b->kind] < main_count - 1 ? b->attach + GATE_REACH[b->kind] : main_count - 1;
        const int first_gate = b->attach + (b->kind == B_JAM ? 2 : 0);
        int candidates[MAX_CELLS], ncand = 0;
        for (int i = first_gate; i <= last; ++i) candidates[ncand++] = i;
        gate_ctx ctx;
        memset(&ctx, 0, sizeof ctx);
        snprintf(ctx.event.id, sizeof ctx.event.id, "open_gate_%d", s->ids[end->index]);
        ctx.event.button = button;
        gspot spots[64];
        int ns = gate_spots(s, candidates, ncand, spots);
        if (b->has_gate_slot) {
            const gspot slot = {b->slot_node, b->slot_col};
            gspot reordered[65];
            int k = 0;
            reordered[k++] = slot;
            for (int i = 0; i < ns; ++i)
                if (!(spots[i].node == slot.node && spots[i].col == slot.col)) reordered[k++] = spots[i];
            memcpy(spots, reordered, sizeof(gspot) * (size_t)k);
            ns = k;
        }
        double low = g->prof.timing[0], high = g->prof.timing[1];
        if (b->kind == B_TRAP) {
            low = g->prof.timing[0] - 0.15 > 0.0 ? g->prof.timing[0] - 0.15 : 0.0;
            high = g->prof.timing[1] - 0.15;
        }
        int node, row, col;
        if (!place_gate(s, spots, ns, button, with_gate, &ctx, low, high, s->gate_frames, b->kind == B_JAM,
                        (b->kind == B_TRAP || b->kind == B_LOOP) && b->has_gate_slot, &node, &row, &col)) {
            end->grid[button.row][button.col] = T_FLOOR;
            sync(s);
            continue;
        }
        gevent *event = &s->gate_events[s->ngate++];
        *event = ctx.event;
        event->ntargets = 1;
        event->targets[0] = (gpoint){s->ids[node], row, col};
        const int event_index = s->ngate - 1;
        gate_rooms[ngr++] = node;
        s->is_gate[node] = 1;
        int kind = b->kind;
        if (kind == B_JAM) pl->jams += 1;
        if (kind == B_TRAP) {
            if (place_closer(s, &g->nodes[node], row, col, event_index)) pl->trap_gates += 1;
            else kind = B_SWITCH;
        }
        pl->loops += kind == B_LOOP;
        if (b->kind == B_NESTED) {
            nest(s, bi, event_index);
            pl->nested += 1;
        }
        sync(s);
    }

    reopen_gates(s);
    for (int bi = 0; bi < g->nbranches; ++bi) {
        const branch *back = &g->branches[bi];
        if (back->kind != B_RETURN || !back->ncells) continue;
        cell *top = &g->nodes[back->slot_node], *low = &g->nodes[back->switch_cell];
        const int col = jam_ledge(g, low);
        const int row = low->rows[col];
        low->grid[row][col] = T_OPENER;
        const int gate_col = back->slot_col, gate_row = top->rows[gate_col];
        for (int r = 0; r < gate_row; ++r) top->grid[r][gate_col] = T_WALL;
        top->grid[gate_row][gate_col] = T_GATE;
        top->used |= cbit(gate_col);
        s->is_gate[top->index] = 1;
        gevent *e = &s->gate_events[s->ngate++];
        memset(e, 0, sizeof *e);
        snprintf(e->id, sizeof e->id, "return_gate_%d", s->ids[top->index]);
        e->button = (gpoint){s->ids[low->index], row, col};
        e->ntargets = 1;
        e->targets[0] = (gpoint){s->ids[top->index], gate_row, gate_col};
        sync(s);
        break;
    }

    /* The exit switch lies beyond every gate. */
    int exit_branch = -1;
    for (int bi = 0; bi < g->nbranches && exit_branch < 0; ++bi)
        if (g->branches[bi].kind == B_EXIT) exit_branch = bi;
    int treasure[MAX_BRANCHES], nt = 0;
    for (int bi = 0; bi < g->nbranches; ++bi) {
        const int k = g->branches[bi].kind;
        if (k == B_TREASURE || k == B_HIDDEN || k == B_SECRET) treasure[nt++] = g->branches[bi].cells[g->branches[bi].ncells - 1];
    }
    int last_gate = 0;
    for (int i = 0; i < ngr; ++i)
        if (gate_rooms[i] > last_gate) last_gate = gate_rooms[i];
    cell *button_node;
    int button_col;
    if (exit_branch >= 0) {
        const branch *eb = &g->branches[exit_branch];
        button_node = &g->nodes[eb->cells[eb->ncells - 1]];
        button_col = far_col(g, button_node, 0);
        pl->exit_detour = eb->ncells;
    } else {
        const int from = last_gate + 1 > main_count / 2 ? last_gate + 1 : main_count / 2;
        int late[MAX_CELLS], nl = 0;
        for (int i = from; i < main_count - 1; ++i) late[nl++] = i;
        late[nl++] = exit_node->index;
        gspot spots[128];
        int ns = 0;
        for (int li = 0; li < nl; ++li) {
            cell *n = &g->nodes[late[li]];
            int a = entry_col(n), b = n == exit_node ? door_col : port_col(n, n->index + 1);
            if (a > b) { const int t = a; a = b; b = t; }
            int cols[10];
            const int nc = plain(n, 1, 0, cols);
            for (int i = 0; i < nc; ++i)
                if (a < cols[i] && cols[i] < b && !cin(n->hall, cols[i])) spots[ns++] = (gspot){n->index, cols[i]};
        }
        if (!ns) gen_fail(g, "no floor for the exit switch");
        const gspot pickd = spots[pyrand_below(&g->rng, (uint32_t)ns)];
        button_node = &g->nodes[pickd.node];
        button_col = pickd.col;
    }
    button_node->grid[button_node->rows[button_col]][button_col] = T_OPENER;
    button_node->used |= crange(button_col - 1, button_col + 2);
    pyset_add(&button_node->waypoints, button_col);

    /* Rewards: the extra life where the profile keeps it, healing elsewhere. */
    int life_placed = 0;
    for (int ti = 0; ti < nt; ++ti) {
        cell *n = &g->nodes[treasure[ti]];
        const int col = far_col(g, n, 0);
        n->grid[n->rows[col]][col] = T_POTION;
        n->used |= cbit(col);
        pyset_add(&n->waypoints, col);
        const int kind = g->branches[n->branch].kind;
        const int wants_life = (g->prof.life == LIFE_TREASURE && kind != B_SECRET && !life_placed) || (g->prof.life == LIFE_SECRET && kind == B_SECRET);
        n->mods[n->rows[col]][col] = wants_life ? LIFE : HEAL;
        life_placed |= wants_life;
        if (kind == B_SECRET) {
            disguise(s, n);
            pl->secrets += 1;
        }
    }
    sync(s);
    gevent events[GEN_EVENTS];
    int nevents = 0;
    memset(&events[0], 0, sizeof events[0]);
    snprintf(events[0].id, sizeof events[0].id, "open_exit");
    events[0].button = (gpoint){s->ids[button_node->index], button_node->rows[button_col], button_col};
    events[0].ntargets = 1;
    events[0].targets[0] = door;
    nevents = 1;
    for (int i = 0; i < s->ngate; ++i) events[nevents++] = s->gate_events[i];
    for (int i = 0; i < s->ncloser; ++i) events[nevents++] = s->closer_events[i];

    /* Guards stand in the halls kept for them; the last one on the route is the strongest. */
    int boss = -1;
    for (int i = 0; i < g->nnodes; ++i)
        if (g->nodes[i].guard_room && g->nodes[i].is_main && i > boss) boss = i;
    for (int i = 0; i < g->nnodes; ++i) {
        cell *n = &g->nodes[i];
        if (!n->guard_room) continue;
        int cols[10];
        const int nc = guard_cols(n, cols);
        if (!nc) continue;
        const int col = cols[pyrand_below(&g->rng, (uint32_t)nc)];
        const profile *p = &g->prof;
        const int skill = i == boss ? p->boss_skills[pyrand_below(&g->rng, (uint32_t)p->nboss_skills)]
                                    : p->guard_skills[pyrand_below(&g->rng, (uint32_t)p->nguard_skills)];
        const int colour = pyrand_randrange(&g->rng, 1, 7);
        n->has_guard = 1;
        n->guard = (gguard){n->rows[col], col, entry_col(n) < col, skill, colour};
        n->used |= crange(col - 1, col + 2);
        n->room.has_guard = 1;
        n->room.guard = n->guard;
    }
    if (features & FEAT_SKELETON_GUARDS) {
        int any = 0;
        for (int i = 0; i < g->nnodes; ++i) any |= g->nodes[i].has_guard;
        if (!any) gen_fail(g, "no hall with a pit for a skeleton guard");
    }
    if (!starts_with_sword) place_sword(g, start_col);

    /* Healing on the route, a life potion there on the easiest levels, and decoys. */
    int healing[MAX_CELLS], nh = 0;
    for (int i = 1; i < main_count - 1; ++i)
        if (!s->is_gate[i] && !g->nodes[i].deep_hole) healing[nh++] = i;
    pyrand_shuffle(&g->rng, healing, nh, sizeof(int));
    const long heal_total = py_round_int(g->nnodes / 6.0 * g->prof.heal_per_6);
    const long heal_route = heal_total - nt > 0 ? heal_total - nt : 0;
    typedef struct pot { int node, col; } pot;
    pot potions[MAX_CELLS];
    int np = 0;
    for (int hi = 0; hi < nh; ++hi) {
        if (np >= heal_route + (g->prof.life == LIFE_ROUTE ? 1 : 0)) break;
        cell *n = &g->nodes[healing[hi]];
        int cols[10], options[10], no = 0;
        const int nc = plain(n, 1, 0, cols);
        for (int i = 0; i < nc; ++i)
            if (!cin(n->hall, cols[i])) options[no++] = cols[i];
        if (no) potions[np++] = (pot){n->index, options[pyrand_below(&g->rng, (uint32_t)no)]};
    }
    for (int k = 0; k < np; ++k) {
        cell *n = &g->nodes[potions[k].node];
        const int col = potions[k].col;
        n->grid[n->rows[col]][col] = T_POTION;
        n->used |= cbit(col);
        n->mods[n->rows[col]][col] = g->prof.life == LIFE_ROUTE && k == 0 ? LIFE : HEAL;
    }
    const int decoys = pick(g, g->prof.hurt_decoys);
    for (int k = 0; k < np && k < decoys; ++k) {
        cell *n = &g->nodes[potions[k].node];
        const int col = potions[k].col, row = n->rows[col];
        const colset decoy_ports = port_cols(n);
        const int cands[2] = {col - 1, col + 1};
        for (int ci = 0; ci < 2; ++ci) {
            const int c = cands[ci];
            if (1 <= c && c <= 8 && row_get(n, c, -1) == row && n->grid[row][c] == T_FLOOR && !cin(n->gaps, c) && !cin(decoy_ports, c) &&
                !cin(n->hall, c)) {
                n->grid[n->rows[c]][c] = T_POTION;
                n->used |= cbit(c);
                n->mods[n->rows[c]][c] = HURT;
                break;
            }
        }
    }
    sync(s);
    /* The tiles each switch-to-gate run crosses, wherever its gate ended up: no spikes there. */
    glevel *built = &s->scratch;
    make_level(s, built, NULL, 0, 1);
    gset opened;
    memset(&opened, 0, sizeof opened);
    for (int i = 0; i < built->nevents; ++i)
        if (!built->events[i].close)
            for (int t = 0; t < built->events[i].ntargets; ++t)
                opened.in[pos_index(built->events[i].targets[t].room, built->events[i].targets[t].row, built->events[i].targets[t].col)] = 1;
    static uint8_t timed[MAX_CELLS][10];
    memset(timed, 0, sizeof timed);
    int index_of[GEN_ROOMS + 1];
    for (int i = 0; i <= GEN_ROOMS; ++i) index_of[i] = -1;
    for (int i = 0; i < g->nnodes; ++i) index_of[s->ids[i]] = i;
    ggraph *graph = malloc(sizeof *graph);
    if (!graph) gen_fail(g, "out of memory");
    static int steps[GEN_POSITIONS * 6];
    for (int ei = 0; ei < s->ngate; ++ei) {
        const gevent *e = &s->gate_events[ei];
        gset closers;
        memset(&closers, 0, sizeof closers);
        for (int ci = 0; ci < s->ncloser; ++ci) {
            int hit = 0;
            for (int t = 0; t < s->closer_events[ci].ntargets && !hit; ++t)
                for (int u = 0; u < e->ntargets && !hit; ++u)
                    hit = s->closer_events[ci].targets[t].room == e->targets[u].room && s->closer_events[ci].targets[t].row == e->targets[u].row &&
                          s->closer_events[ci].targets[t].col == e->targets[u].col;
            if (hit) closers.in[pos_index(s->closer_events[ci].button.room, s->closer_events[ci].button.row, s->closer_events[ci].button.col)] = 1;
        }
        movement_graph(graph, built, &opened, NULL, 0, g->prof.min_runup ? g->prof.min_runup : 2, &closers, -1);
        for (int t = 0; t < e->ntargets; ++t) {
            int nsteps = 0;
            quickest(graph, pos_index(e->button.room, e->button.row, e->button.col),
                     pos_index(e->targets[t].room, e->targets[t].row, e->targets[t].col), NULL, steps, &nsteps);
            for (int k = 0; k < nsteps; ++k)
                for (int j = 0; j < 2; ++j) {
                    const int p = steps[k * 3 + j];
                    if (index_of[pos_room(p)] >= 0) timed[index_of[pos_room(p)]][pos_col(p)] = 1;
                }
        }
    }
    free(graph);
    dress(s, (const uint8_t(*)[10])timed);
    const double loose_share = g->prof.difficulty != DIFF_EASY ? (0.5 < g->prof.loose / 3 ? 0.5 : g->prof.loose / 3) : 0.0;
    for (int i = 0; i < g->nnodes; ++i) {
        add_ledges(g, &g->nodes[i], loose_share);
        decorate(g, &g->nodes[i]);
    }
    memset(out, 0, sizeof *out);
    if (skeleton_node >= 0) {
        cell *n = &g->nodes[skeleton_node];
        const int col = n->skeleton_col;
        n->grid[2][col] = T_SKELETON;
        out->has_skeleton = 1;
        out->skel_room = s->ids[skeleton_node];
        out->skel_row = 2;
        out->skel_col = col;
        out->skel_trig1 = col - 3;
        out->skel_trig2 = col - 2;
        out->skel_skill = g->prof.guard_skills[pyrand_below(&g->rng, (uint32_t)g->prof.nguard_skills)];
    }
    if (skeletons) out->skeleton_guards = 1;
    if (features & FEAT_MIRROR) {
        out->has_mirror = 1;
        out->mirror_room = exit_room_id;
        out->mirror_row = exit_node->rows[door_col];
        out->mirror_col = door_col + 3;
    }
    if (features & FEAT_MOUSE) {
        mouse_event(s, exit_node, exit_room_id, mouse_gate, exit_node->rows[door_col], &events[nevents++]);
        out->has_mouse = 1;
        out->mouse_room = exit_room_id;
    }
    sync(s);
    clear_hidden_torches(s);
    glevel *lv = &out->level;
    make_level(s, lv, NULL, 0, 0);
    memcpy(lv->events, events, sizeof events[0] * (size_t)nevents);
    lv->nevents = nevents;
    lv->mouse_room = out->has_mouse ? out->mouse_room : 0;
    char err[256];
    if (!validate_generation_rules(lv, err, sizeof err)) gen_fail(g, "%s", err);
    out->guard_hp = g->prof.guard_hp;
    level_copy(lv, lv);
    for (int i = 0; i < lv->nrooms; ++i)
        for (int k = 0; k < 30; ++k)
            if ((lv->rooms[i]->tiles[k] & 31) == T_POTION && lv->rooms[i]->mods[k] == SLOW_FALL) out->slow_fall = 1;
    g_current_build = NULL;
}

/* One attempt: 1 with the level, else 0 with the reason in g->error. */
static int try_generate(gen *g, uint64_t seed, int attempt, int room_count, int starts_with_sword, uint32_t skip,
                        unsigned features, gen_result *out, placed_t *pl) {
    gtry t;
    if (!GEN_TRY(g, t)) {
        GEN_END(g, t);
        return 0;
    }
    generate_once(g, seed, attempt, room_count, starts_with_sword, skip, features, out, pl);
    GEN_END(g, t);
    return 1;
}

int gen_level(uint64_t seed, int difficulty, int starts_with_sword, uint32_t skip, unsigned features, gen_result *out,
              char *err, size_t errlen) {
    if ((features & FEAT_MIRROR) && (features & FEAT_MOUSE)) {
        snprintf(err, errlen, "the mirror and the mouse both need the exit room: use one per level");
        return 0;
    }
    gen *g = calloc(1, sizeof *g);
    gen_result *candidate = malloc(sizeof *candidate);
    if (!g || !candidate) { free(g); free(candidate); snprintf(err, errlen, "out of memory"); return 0; }
    make_profile(&g->prof, difficulty, seed);
    int skipped = 0;
    for (int n = 1; n <= GEN_ROOMS; ++n) skipped += (skip >> n) & 1u;
    pyrand rooms_rng;
    pyrand_seed_label(&rooms_rng, seed, "rooms");
    int room_count = pyrand_randint(&rooms_rng, g->prof.rooms.lo, g->prof.rooms.hi);
    if (room_count > 24 - skipped) room_count = 24 - skipped;
    char error[256] = "";
    double best_points = -1;
    int best_complete = 0, valid = 0, have = 0;
    for (int attempt = 0; attempt < ATTEMPTS; ++attempt) {
        placed_t pl;
        if (!try_generate(g, seed, attempt, room_count, starts_with_sword, skip, features, candidate, &pl)) {
            snprintf(error, sizeof error, "%s", g->error);
            continue;
        }
        ++valid;
        int missing;
        const double points = report_score(&candidate->level, &pl, &g->prof, &missing);
        if (points == 0) {
            *out = *candidate;
            level_copy(&out->level, &out->level);
            free(g);
            free(candidate);
            return 1;
        }
        if (!have || points < best_points) {
            best_points = points;
            best_complete = !missing;
            *out = *candidate;
            level_copy(&out->level, &out->level);
            have = 1;
        }
        if (valid >= CANDIDATES && (best_complete || valid >= CANDIDATES + MORE_CANDIDATES)) break;
    }
    free(g);
    free(candidate);
    if (have) return 1;
    snprintf(err, errlen, "seed %llu produced no valid level: %s", (unsigned long long)seed, error);
    return 0;
}

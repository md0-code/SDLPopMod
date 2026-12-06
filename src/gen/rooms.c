/* generate.py in C, continued: marks on rooms, ports, terrain, challenges, and the gates, switches and guards
 * planned in each room. */
#include "internal.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* --- marks on rooms --------------------------------------------------------------------------------------------------- */

static int popcount(colset s) {
    int n = 0;
    while (s) { s &= s - 1; ++n; }
    return n;
}

/* _drop_rooms: rooms that may hold a double drop, inside loops; those entered from above first. */
static int drop_rooms(gen *g, int *out) {
    int n = 0;
    for (int i = 0; i < g->nnodes; ++i) {
        const cell *c = &g->nodes[i];
        if (c->forward_only && !c->deep_hole && !c->deep_landing) out[n++] = i;
    }
    pyrand_shuffle(&g->rng, out, n, sizeof(int));
    int keys[MAX_CELLS];
    for (int i = 0; i < n; ++i) {
        const cell *c = &g->nodes[out[i]];
        keys[i] = (!c->drop_room) * 2 + (link_get(c, SIDE_UP) != c->attach);
    }
    for (int i = 1; i < n; ++i) {
        const int v = out[i], k = keys[i];
        int j = i - 1;
        while (j >= 0 && keys[j] > k) { out[j + 1] = out[j]; keys[j + 1] = keys[j]; --j; }
        out[j + 1] = v;
        keys[j + 1] = k;
    }
    return n;
}

void mark_rooms(gen *g, int *hidden_routes, int *hidden_ceilings, int *slow_fall_drop) {
    const int main_count = g->main_count;
    for (int bi = 0; bi < g->nbranches; ++bi) {
        branch *b = &g->branches[bi];
        if (!is_puzzle(b->kind) || b->kind == B_JAM) continue;
        if (b->kind == B_LOOP) {
            cell *pair[2] = {&g->nodes[b->cells[b->ncells - 1]], &g->nodes[b->attach + 1]};
            for (int k = 0; k < 2; ++k) { pair[k]->timed = 1; pair[k]->timed_by |= 1u << bi; }
            continue;
        }
        int timed[MAX_CELLS * 2], nt = 0;
        for (int i = 0; i < b->ncells; ++i) timed[nt++] = b->cells[i];
        const int last = b->attach + 1 < main_count - 1 ? b->attach + 1 : main_count - 1;
        for (int i = b->attach; i <= last; ++i) timed[nt++] = i;
        if (b->switch_cell >= 0) timed[nt++] = b->switch_cell;
        for (int i = 0; i < nt; ++i) { g->nodes[timed[i]].timed = 1; g->nodes[timed[i]].timed_by |= 1u << bi; }
    }
    for (int bi = 0; bi < g->nbranches; ++bi) {
        branch *b = &g->branches[bi];
        if (b->kind == B_LOOP)
            for (int i = 0; i + 1 < b->ncells; ++i) g->nodes[b->cells[i]].forward_only = 1;
    }
    *hidden_routes = *hidden_ceilings = *slow_fall_drop = 0;
    if (g->prof.feather) {
        for (int bi = 0; bi < g->nbranches; ++bi) {
            const branch *b = &g->branches[bi];
            if (b->kind != B_RETURN) continue;
            if (b->ncells) {
                cell *lower = &g->nodes[b->attach];
                cell *upper = &g->nodes[link_get(lower, SIDE_UP)];
                upper->deep_hole = 1;
                lower->deep_landing = 1;
                *slow_fall_drop = 1;
            }
            break;
        }
    }
    if (g->prof.hidden_mandatory) {
        int climbs[MAX_CELLS], drops[MAX_CELLS], nc = 0, nd = 0;
        for (int i = 0; i + 1 < main_count; ++i) {
            const cell *lower = &g->nodes[i], *upper = &g->nodes[i + 1];
            if (link_get(lower, SIDE_UP) == upper->index && !upper->timed && !lower->timed) climbs[nc++] = upper->index;
        }
        for (int i = 0; i + 1 < main_count; ++i) {
            const cell *upper = &g->nodes[i], *lower = &g->nodes[i + 1];
            if (link_get(upper, SIDE_DOWN) == lower->index && !upper->timed && !lower->timed && upper->index > 0 && !upper->deep_hole)
                drops[nd++] = upper->index;
        }
        pyrand_shuffle(&g->rng, climbs, nc, sizeof(int));
        pyrand_shuffle(&g->rng, drops, nd, sizeof(int));
        int list[MAX_CELLS * 2], ups[MAX_CELLS * 2], nl = 0;
        for (int i = 0; i < nc; ++i) list[nl] = climbs[i], ups[nl++] = 1;
        for (int i = 0; i < nd; ++i) list[nl] = drops[i], ups[nl++] = 0;
        const int take = pick(g, g->prof.hidden_routes);
        for (int i = 0; i < nl && i < take; ++i) {
            g->nodes[list[i]].plug = 1;
            g->nodes[list[i]].plug_up = ups[i];
            *hidden_routes += 1;
            *hidden_ceilings += ups[i];
        }
    }
    for (int bi = 0; bi < g->nbranches; ++bi) {
        const branch *b = &g->branches[bi];
        if (b->kind != B_HIDDEN) continue;
        cell *room = &g->nodes[b->cells[0]], *attach = &g->nodes[b->attach];
        if (link_get(attach, SIDE_UP) == room->index) {
            room->plug = room->plug_up = 1;
            *hidden_ceilings += 1;
        } else if (!attach->deep_hole) attach->plug = 1;
        else continue;
        *hidden_routes += 1;
    }
    if (g->prof.double_drops.hi) {
        int rooms[MAX_CELLS];
        const int n = drop_rooms(g, rooms);
        const int take = pick(g, g->prof.double_drops) + 1;
        for (int i = 0; i < n && i < take; ++i) g->nodes[rooms[i]].drop_room = 1;
    }
}

static void set_pref(cell *n, int side, const int *values, int count) {
    n->has_pref[side] = 1;
    n->npref[side] = count;
    for (int i = 0; i < count; ++i) n->pref[side][i] = values[i];
}

void prefer_ports(gen *g) {
    for (int i = 0; i < g->nnodes; ++i) {
        cell *n = &g->nodes[i];
        if (n->deep_hole) {
            const int entry = link_side_of(n, n->index - 1);
            static const int L[3] = {6, 7, 5}, R[3] = {3, 2, 4};
            if (entry == SIDE_LEFT) set_pref(n, SIDE_DOWN, L, 3);
            else if (entry == SIDE_RIGHT) set_pref(n, SIDE_DOWN, R, 3);
        }
        if (n->drop_room && !n->deep_hole && !n->deep_landing) {
            const int before = n->is_main ? n->index - 1 : n->attach;
            int after = -1;
            for (int k = 0; k < n->nlinks; ++k) {
                const int o = n->link_target[k];
                if (o != before && (g->nodes[o].attach == n->index || o == n->index + 1)) { after = o; break; }
            }
            for (int k = 0; k < n->nlinks; ++k) {
                const int side = n->link_side[k], other = n->link_target[k];
                if ((side == SIDE_LEFT || side == SIDE_RIGHT) && (other == before || other == after) &&
                    !g->nodes[other].deep_hole && !g->nodes[other].deep_landing && !n->has_pref[side]) {
                    const int v = other == before ? 0 : 2;
                    set_pref(n, side, &v, 1);
                }
            }
        }
    }
    for (int bi = 0; bi < g->nbranches; ++bi) {
        const branch *b = &g->branches[bi];
        if (b->kind == B_LOOP) {
            cell *gate_room = &g->nodes[b->attach + 1];
            const int entry = link_side_of(gate_room, b->attach);
            static const int L[2] = {2, 3}, R[2] = {7, 6};
            if (entry == SIDE_LEFT) set_pref(gate_room, SIDE_UP, L, 2);
            else if (entry == SIDE_RIGHT) set_pref(gate_room, SIDE_UP, R, 2);
            else set_pref(gate_room, SIDE_UP, NULL, 0);
            continue;
        }
        if (!is_puzzle(b->kind) || b->kind == B_JAM) continue;
        cell *attach = &g->nodes[b->attach], *first = &g->nodes[b->cells[0]];
        const int side = link_side_of(attach, first->index);
        static const int LOWV[2] = {2, 3}, HIGHV[2] = {7, 6};
        if (side == SIDE_UP || side == SIDE_DOWN) {
            const int entry = entry_col(attach);
            set_pref(attach, side, entry < 5 ? LOWV : HIGHV, 2);
            const int on = link_side_of(attach, b->attach + 1);
            if (on == SIDE_LEFT || on == SIDE_RIGHT) {
                const int v = side == SIDE_UP ? 0 : 2;
                set_pref(attach, on, &v, 1);
            }
        }
        if (b->kind == B_NESTED) {
            const int row = side == SIDE_UP ? 2 : 0;
            const int others[2] = {b->cells[1], b->switch_cell};
            for (int k = 0; k < 2; ++k) {
                const int inner_side = link_side_of(first, others[k]);
                if (inner_side == SIDE_LEFT || inner_side == SIDE_RIGHT) set_pref(first, inner_side, &row, 1);
            }
            const int far_side = link_side_of(first, b->cells[1]);
            if ((side == SIDE_UP || side == SIDE_DOWN) && (far_side == SIDE_LEFT || far_side == SIDE_RIGHT))
                set_pref(attach, side, far_side == SIDE_RIGHT ? LOWV : HIGHV, 2);
        }
    }
}

/* --- terrain --------------------------------------------------------------------------------------------------------- */

/* _constraints: the columns the ports fix, and the shaft hole; 0 when they clash. */
static int constraints(const cell *n, int fixed[10], colset *holes) {
    memcpy(fixed, n->fixed, sizeof n->fixed);
    *holes = n->ports[SIDE_DOWN] >= 0 ? cbit(n->ports[SIDE_DOWN]) : 0;
    static const int SIDE_COLS[2][2] = {{SIDE_LEFT, 0}, {SIDE_RIGHT, 9}};
    for (int k = 0; k < 2; ++k) {
        const int side = SIDE_COLS[k][0], col = SIDE_COLS[k][1];
        if (n->ports[side] < 0) continue;
        if (fixed[col] >= 0 && fixed[col] != n->ports[side]) return 0;
        fixed[col] = n->ports[side];
    }
    if (n->ports[SIDE_UP] >= 0) {
        const int row = n->deep_landing ? 2 : n->loop_landing ? 1 : 0;
        for (int col = n->ports[SIDE_UP] - 1; col < n->ports[SIDE_UP] + 2; ++col) {
            if (fixed[col] >= 0 && fixed[col] != row) return 0;
            fixed[col] = row;
        }
    }
    for (int c = 0; c < 10; ++c)
        if (cin(*holes, c) && fixed[c] >= 0) return 0;
    return 1;
}

typedef struct tstate { int row, delta; } tstate;

static int tmoves(const cell *n, const unsigned allowed[10], colset holes, int col, int row, int delta, tstate *out) {
    int k = 0;
    for (int following = 0; following < 3; ++following) {
        if (!(allowed[col + 1] & (1u << following))) continue;
        const int step = following - row;
        if (abs(step) > (cin(n->cliffs, col) ? 2 : 1) || (step && step == delta)) continue;
        if ((cin(holes, col) || cin(holes, col + 1)) && step) continue;
        out[k++] = (tstate){following, step};
    }
    return k;
}

int terrain(gen *g, cell *n, int sample, int rows_out[10]) {
    int fixed[10];
    colset holes;
    if (!constraints(n, fixed, &holes)) return 0;
    int lo, hi;
    span_of(n, &lo, &hi);
    const int hole_row = n->deep_hole ? 0 : 2;
    unsigned allowed[10] = {0};
    for (int col = lo; col <= hi; ++col)
        allowed[col] = cin(holes, col) ? 1u << hole_row : fixed[col] >= 0 ? 1u << fixed[col] : 7u;
    /* feasible[col]: bit row * 5 + delta + 2 */
    uint16_t feasible[10] = {0};
    for (int row = 0; row < 3; ++row)
        if (allowed[hi] & (1u << row))
            for (int d = -2; d <= 2; ++d) feasible[hi] |= (uint16_t)(1u << (row * 5 + d + 2));
    for (int col = hi - 1; col >= lo; --col)
        for (int row = 0; row < 3; ++row) {
            if (!(allowed[col] & (1u << row))) continue;
            for (int d = -2; d <= 2; ++d) {
                tstate m[3];
                const int k = tmoves(n, allowed, holes, col, row, d, m);
                for (int i = 0; i < k; ++i)
                    if (feasible[col + 1] & (1u << (m[i].row * 5 + m[i].delta + 2))) {
                        feasible[col] |= (uint16_t)(1u << (row * 5 + d + 2));
                        break;
                    }
            }
        }
    tstate starts[3];
    int ns = 0;
    for (int row = 0; row < 3; ++row)
        if ((allowed[lo] & (1u << row)) && (feasible[lo] & (1u << (row * 5 + 2)))) starts[ns++] = (tstate){row, 0};
    if (!ns) return 0;
    if (!sample) return 1;
    const tstate s = starts[pyrand_below(&g->rng, (uint32_t)ns)];
    int rows[10];
    for (int c = 0; c < 10; ++c) rows[c] = -1;
    int row = s.row, delta = s.delta;
    rows[lo] = row;
    for (int col = lo; col < hi; ++col) {
        tstate m[3], opt[3];
        const int k = tmoves(n, allowed, holes, col, row, delta, m);
        int no = 0;
        double w[3];
        for (int i = 0; i < k; ++i)
            if (feasible[col + 1] & (1u << (m[i].row * 5 + m[i].delta + 2))) {
                opt[no] = m[i];
                w[no++] = m[i].delta == 0 ? 8.0 : 1.0;
            }
        const tstate c = opt[pyrand_choices(&g->rng, w, no)];
        row = c.row;
        delta = c.delta;
        rows[col + 1] = row;
    }
    for (int c = 0; c < 10; ++c) rows_out[c] = cin(holes, c) ? -1 : rows[c];
    return 1;
}

static int shaft_cols(const cell *n, int col_up, int col_down) {
    if (col_up < 0 || col_down < 0) return 1;
    const int landing = n->deep_landing ? 2 : n->loop_landing ? 1 : 0;
    const int hole = n->deep_hole ? 0 : 2;
    return abs(col_up - col_down) >= (abs(landing - hole) > 1 ? 5 : 3);
}

void assign_ports(gen *g) {
    typedef struct plink { int node, side, other; } plink;
    plink links[MAX_CELLS * 2];
    int nl = 0;
    for (int i = 0; i < g->nnodes; ++i) {
        const cell *n = &g->nodes[i];
        /* sorted by side name: down, left, right, up */
        static const int ORDER[2] = {SIDE_DOWN, SIDE_RIGHT};
        for (int k = 0; k < 2; ++k) {
            const int other = link_get(n, ORDER[k]);
            if (other >= 0) links[nl++] = (plink){i, ORDER[k], other};
        }
    }
    for (int attempt = 0; attempt < 40; ++attempt) {
        for (int i = 0; i < g->nnodes; ++i)
            for (int s = 0; s < SIDES; ++s) g->nodes[i].ports[s] = -1;
        pyrand_shuffle(&g->rng, links, nl, sizeof(plink));
        int failed = 0;
        for (int li = 0; li < nl && !failed; ++li) {
            cell *n = &g->nodes[links[li].node], *other = &g->nodes[links[li].other];
            int values[6], nv = 0, names[2];
            if (links[li].side == SIDE_RIGHT) {
                double keys[3];
                for (int row = 0; row < 3; ++row) keys[row] = pow(pyrand_random(&g->rng), 1 / g->prof.port_rows[row]);
                int order[3] = {0, 1, 2};
                for (int i = 1; i < 3; ++i) {
                    const int v = order[i];
                    int j = i - 1;
                    while (j >= 0 && keys[order[j]] < keys[v]) { order[j + 1] = order[j]; --j; }
                    order[j + 1] = v;
                }
                for (int i = 0; i < 3; ++i) values[nv++] = order[i];
                names[0] = SIDE_RIGHT;
                names[1] = SIDE_LEFT;
            } else {
                static const int RANGE[6] = {2, 3, 4, 5, 6, 7};
                int sampled[6];
                pyrand_sample(&g->rng, RANGE, 6, 6, sizeof(int), sampled);
                for (int i = 0; i < 6; ++i)
                    if (shaft_cols(n, n->ports[SIDE_UP], sampled[i]) && shaft_cols(other, sampled[i], other->ports[SIDE_DOWN]))
                        values[nv++] = sampled[i];
                names[0] = SIDE_DOWN;
                names[1] = SIDE_UP;
            }
            int wanted[8], nw = 0;
            for (int i = 0; i < n->npref[names[0]]; ++i) wanted[nw++] = n->pref[names[0]][i];
            for (int i = 0; i < other->npref[names[1]]; ++i) wanted[nw++] = other->pref[names[1]][i];
            int sorted_values[6], ns = 0;
            for (int pass = 0; pass < 2; ++pass)
                for (int i = 0; i < nv; ++i) {
                    int in = 0;
                    for (int w = 0; w < nw; ++w) in |= wanted[w] == values[i];
                    if (in == !pass) sorted_values[ns++] = values[i];
                }
            int placed = 0;
            for (int i = 0; i < ns && !placed; ++i) {
                n->ports[names[0]] = other->ports[names[1]] = sorted_values[i];
                int dummy[10];
                if (terrain(g, n, 0, dummy) && terrain(g, other, 0, dummy)) placed = 1;
                else n->ports[names[0]] = other->ports[names[1]] = -1;
            }
            if (!placed) failed = 1;
        }
        if (!failed) return;
    }
    gen_fail(g, "room connections cannot be joined by one-row steps");
}

void carve(cell *n) {
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 10; ++c) n->grid[r][c] = T_WALL;
    for (int c = 0; c < 10; ++c) {
        if (n->rows[c] < 0) continue;
        for (int r = 0; r < n->rows[c]; ++r) n->grid[r][c] = T_EMPTY;
        n->grid[n->rows[c]][c] = T_FLOOR;
    }
    for (int c = 0; c < 10; ++c)
        if (cin(n->holes, c))
            for (int r = 0; r < 3; ++r) n->grid[r][c] = T_EMPTY;
}

/* --- challenges ------------------------------------------------------------------------------------------------------- */

static int is_low(int role) { return role == R_LOW || role == R_LOWGAP; }
static int is_hazard(int role) { return role == R_GAP || role == R_LOWGAP || role == R_SPIKE || role == R_CHOMP || role == R_LOOSE; }

int ends_of(const gen *g, const cell *n, int *a, int *b) {
    if (!n->nlinks) return 0;
    const int entry = entry_col(n);
    int on[SIDES], k = onward(g, n, on);
    if (n->is_main) {
        int kept = 0;
        for (int i = 0; i < k; ++i)
            if (on[i] == n->index + 1) on[kept++] = on[i];
        k = kept;
    }
    if (k > 1) return 0;
    *a = entry;
    if (k) { *b = port_col(n, on[0]); return 1; }
    if (n->waypoints.used) {
        int list[64];
        const int nl = pyset_list(&n->waypoints, list);
        int best = list[0];
        for (int i = 1; i < nl; ++i)
            if (abs(list[i] - entry) > abs(best - entry)) best = list[i];
        *b = best;
        return 1;
    }
    *b = entry >= 5 ? 1 : 8;
    return 1;
}

void reserve_ports(cell *n) {
    for (int side = SIDE_UP; side <= SIDE_DOWN; ++side) {
        if (n->ports[side] < 0) continue;
        const int col = n->ports[side];
        n->reserved |= crange(col - 1, col + 2);
        n->no_hazard |= crange(col - 2, col + 3);
    }
}

static int fit(gen *g, cell *n, const int *roles, int nroles, const int *rows, int nrows, int lo, int hi, int *out_row, int *out_first) {
    typedef struct spot { int row, first; } spot;
    spot spots[64];
    int ns = 0;
    for (int r = 0; r < nrows; ++r)
        for (int first = lo; first < hi - nroles + 2; ++first) spots[ns++] = (spot){rows[r], first};
    pyrand_shuffle(&g->rng, spots, ns, sizeof(spot));
    for (int si = 0; si < ns && si < 24; ++si) {
        const int row = spots[si].row, first = spots[si].first;
        int bad = 0;
        for (int i = 0; i < nroles && !bad; ++i) {
            const int c = first + i;
            if (cin(n->reserved, c) || c < 0 || c > 9) bad = 1;
        }
        for (int i = 0; i < nroles && !bad; ++i) {
            const int c = first + i;
            if (is_hazard(roles[i]) && (c < 2 || c > 7 || cin(n->no_hazard, c))) bad = 1;
        }
        if (bad) continue;
        int trial[10];
        memcpy(trial, n->fixed, sizeof trial);
        int clash = 0;
        for (int i = 0; i < nroles && !clash; ++i) {
            const int c = first + i;
            const int surface = row + (roles[i] == R_DEEP ? 2 : is_low(roles[i]) ? 1 : 0);
            if (trial[c] >= 0 && trial[c] != surface) clash = 1;
            else trial[c] = surface;
        }
        if (clash) continue;
        colset cliffs = 0;
        for (int i = 0; i + 1 < nroles; ++i)
            if ((roles[i] == R_DEEP) != (roles[i + 1] == R_DEEP)) cliffs |= cbit(first + i);
        int saved[10];
        memcpy(saved, n->fixed, sizeof saved);
        const colset saved_cliffs = n->cliffs;
        memcpy(n->fixed, trial, sizeof trial);
        n->cliffs |= cliffs;
        int dummy[10];
        if (terrain(g, n, 0, dummy)) { *out_row = row; *out_first = first; return 1; }
        memcpy(n->fixed, saved, sizeof saved);
        n->cliffs = saved_cliffs;
    }
    return 0;
}

static void push_roles(int *roles, int *n, int role, int count) {
    for (int i = 0; i < count; ++i) roles[(*n)++] = role;
}

/* _design: a challenge of this kind and the rows its runway may lie on; 0 for an unknown kind. lethal: -1 None. */
static int design(gen *g, int kind, const cell *n, double spiky, int timed, int lethal, challenge *ch, int *rows, int *nrows) {
    const profile *p = &g->prof;
    if (lethal < 0) lethal = pyrand_random(&g->rng) < p->lethal_pits;
    lethal = lethal || kind == C_CHAIN || kind == C_DOWN;
    const int open_below = link_get(n, SIDE_DOWN) < 0;
    int bottom;
    if (!lethal) bottom = BOTTOM_DIP;
    else if (!open_below || pyrand_random(&g->rng) < spiky) bottom = BOTTOM_SPIKES;
    else bottom = BOTTOM_VOID;
    const int top = link_get(n, SIDE_UP) < 0 ? 0 : 1;
    int pit_rows[3], npit = 0;
    for (int r = 0; r < 3; ++r)
        if (r >= top && (r < 2 || bottom == BOTTOM_VOID)) pit_rows[npit++] = r;
    memset(ch, 0, sizeof *ch);
    ch->kind = kind;
    ch->bottom = bottom;
    int *roles = ch->roles, *nr = &ch->nroles;
    *nrows = 0;
    switch (kind) {
    case C_PIT: {
        int width = p->gap_widths[pyrand_below(&g->rng, (uint32_t)p->ngap_widths)];
        if (timed && width > 2) width = 2;
        if (width == 3) {
            const int runway = (p->min_runup ? p->min_runup : 2) + 1;
            const int back = p->grabs || n->forward_only ? 2 : runway;
            push_roles(roles, nr, R_FLOOR, runway);
            push_roles(roles, nr, R_GAP, 3);
            push_roles(roles, nr, R_FLOOR, back);
        } else {
            const int left = 1 + (int)pyrand_below(&g->rng, 2);
            push_roles(roles, nr, R_FLOOR, left);
            push_roles(roles, nr, R_GAP, width);
            const int right = 1 + (int)pyrand_below(&g->rng, 2);
            push_roles(roles, nr, R_FLOOR, right);
        }
        memcpy(rows, pit_rows, sizeof(int) * (size_t)npit);
        *nrows = npit;
        return 1;
    }
    case C_CHAIN: {
        const int first = 1 + (int)pyrand_below(&g->rng, 2), second = 1 + (int)pyrand_below(&g->rng, 2);
        push_roles(roles, nr, R_FLOOR, 1);
        push_roles(roles, nr, R_GAP, first);
        push_roles(roles, nr, R_FLOOR, 1 + (int)pyrand_below(&g->rng, 2));
        push_roles(roles, nr, R_GAP, second);
        push_roles(roles, nr, R_FLOOR, 1);
        memcpy(rows, pit_rows, sizeof(int) * (size_t)npit);
        *nrows = npit;
        return 1;
    }
    case C_SPIKES: {
        static const int CHOICES[4] = {1, 2, 2, 3};
        push_roles(roles, nr, R_FLOOR, 1);
        push_roles(roles, nr, R_SPIKE, CHOICES[pyrand_below(&g->rng, 4)]);
        push_roles(roles, nr, R_FLOOR, 1);
        ch->bottom = BOTTOM_DIP;
        rows[0] = 0; rows[1] = 1; rows[2] = 2;
        *nrows = 3;
        return 1;
    }
    case C_CHOMPERS: {
        const int pair = p->chompers >= 0.4 && pyrand_random(&g->rng) < 0.5;
        push_roles(roles, nr, R_FLOOR, 1);
        push_roles(roles, nr, R_CHOMP, 1);
        push_roles(roles, nr, R_FLOOR, 1);
        if (pair) { push_roles(roles, nr, R_CHOMP, 1); push_roles(roles, nr, R_FLOOR, 1); }
        ch->bottom = BOTTOM_DIP;
        rows[0] = 1;
        *nrows = 1;
        return 1;
    }
    case C_BRIDGE: {
        const int length = bottom == BOTTOM_DIP ? 2 + (int)pyrand_below(&g->rng, 2) : 2;
        push_roles(roles, nr, R_FLOOR, 1);
        push_roles(roles, nr, R_LOOSE, length);
        push_roles(roles, nr, R_FLOOR, 1);
        memcpy(rows, pit_rows, sizeof(int) * (size_t)npit);
        *nrows = npit;
        return 1;
    }
    case C_TRENCH:
        push_roles(roles, nr, R_FLOOR, 1);
        push_roles(roles, nr, R_LOOSE, 1);
        push_roles(roles, nr, R_FLOOR, 1);
        ch->bottom = BOTTOM_DIP;
        for (int r = 0; r <= 1; ++r)
            if (r >= top) rows[(*nrows)++] = r;
        return 1;
    case C_DDROP:
        push_roles(roles, nr, R_FLOOR, 1);
        push_roles(roles, nr, R_DEEP, 2);
        ch->bottom = BOTTOM_DIP;
        rows[0] = 0;
        *nrows = 1;
        return 1;
    case C_DOWN: {
        const int width = pyrand_randint(&g->rng, 1, p->jump_down);
        push_roles(roles, nr, R_FLOOR, width >= 3 ? 3 : 2);
        push_roles(roles, nr, R_LOWGAP, width);
        push_roles(roles, nr, R_LOW, 2);
        for (int r = 0; r <= 1; ++r)
            if (r >= top && (r == 0 || bottom == BOTTOM_VOID)) rows[(*nrows)++] = r;
        return 1;
    }
    default: return 0;
    }
}

static int direction_of(const gen *g, const cell *n) {
    int a, b;
    if (!ends_of(g, n, &a, &b) || a == b) return 1;
    return b > a ? 1 : -1;
}

/* _plan_room: a challenge of this kind planned in the room (stretch NULL: between its ends); NULL when none fits. */
static challenge *plan_room(gen *g, cell *n, int kind, double spiky, const span2 *stretch, int timed, int lethal) {
    int a, b;
    if (!ends_of(g, n, &a, &b)) return NULL;
    challenge ch;
    int rows[3], nrows;
    if (!design(g, kind, n, spiky, timed, lethal, &ch, rows, &nrows)) return NULL;
    int roles[24], nr = 0;
    roles[nr++] = R_FLOOR;
    for (int i = 0; i < ch.nroles; ++i) roles[nr++] = ch.roles[i];
    roles[nr++] = kind == C_DDROP ? R_DEEP : R_FLOOR;
    if (direction_of(g, n) < 0)
        for (int i = 0; i < nr / 2; ++i) { const int t = roles[i]; roles[i] = roles[nr - 1 - i]; roles[nr - 1 - i] = t; }
    memcpy(ch.roles, roles, sizeof(int) * (size_t)nr);
    ch.nroles = nr;
    const int lo = stretch ? stretch->lo : (a < b ? a : b), hi = stretch ? stretch->hi : (a > b ? a : b);
    int row, first;
    if (!fit(g, n, ch.roles, ch.nroles, rows, nrows, lo, hi, &row, &first)) return NULL;
    ch.row = row;
    ch.first = first;
    if (n->nchallenges >= MAX_CHALLENGES) return NULL;
    n->challenges[n->nchallenges] = ch;
    n->reserved |= crange(first - 1, first + nr + 1);
    return &n->challenges[n->nchallenges++];
}

static void tally(const challenge *ch, int counts[3]) {   /* spikes, loose, chompers */
    counts[0] = counts[1] = counts[2] = 0;
    for (int i = 0; i < ch->nroles; ++i) {
        const int r = ch->roles[i];
        if (r == R_SPIKE) counts[0]++;
        if (r == R_LOOSE) counts[1]++;
        if (r == R_CHOMP) counts[2]++;
        if ((r == R_GAP || r == R_LOWGAP || r == R_LOOSE) && ch->bottom == BOTTOM_SPIKES) counts[0]++;
    }
}

int outside(const cell *n, int lo, int hi, span2 *out) {
    int free_cols[16], nf = 0;
    for (int c = lo; c <= hi; ++c) {
        int in_span = 0;
        for (int s = 0; s < n->nspans && !in_span; ++s) in_span = n->spans[s][0] <= c && c <= n->spans[s][1];
        if (!in_span) free_cols[nf++] = c;
    }
    int k = 0, have = 0, start = 0, previous = 0;
    for (int i = 0; i <= nf; ++i) {
        const int is_end = i == nf;
        const int c = is_end ? 0 : free_cols[i];
        if (!have) {
            if (is_end) break;
            have = 1;
            start = previous = c;
        } else if (!is_end && c == previous + 1) previous = c;
        else {
            out[k++] = (span2){start, previous};
            if (is_end) break;
            start = previous = c;
        }
    }
    return k;
}

int inside(const cell *n, int lo, int hi, span2 *out) {
    int k = 0;
    for (int s = 0; s < n->nspans; ++s) {
        const int a = n->spans[s][0] > lo ? n->spans[s][0] : lo, b = n->spans[s][1] < hi ? n->spans[s][1] : hi;
        if (a <= b) out[k++] = (span2){a, b};
    }
    return k;
}

/* Stretches sorted longest first (by a - b, stable). */
static void sort_stretches(span2 *s, int n) {
    for (int i = 1; i < n; ++i) {
        const span2 v = s[i];
        int j = i - 1;
        while (j >= 0 && (s[j].lo - s[j].hi) > (v.lo - v.hi)) { s[j + 1] = s[j]; --j; }
        s[j + 1] = v;
    }
}

void claim_jumps(gen *g, int *placed) {
    const profile *p = &g->prof;
    const int main_count = g->main_count;
    uint32_t busy = 0;
    for (int bi = 0; bi < g->nbranches; ++bi) {
        const branch *b = &g->branches[bi];
        if (!is_puzzle(b->kind)) continue;
        busy |= 1u << b->attach;
        for (int i = 0; i < b->ncells; ++i) busy |= 1u << b->cells[i];
        const int last = b->attach + GATE_REACH[b->kind] < main_count - 1 ? b->attach + GATE_REACH[b->kind] : main_count - 1;
        for (int i = b->attach + 1; i <= last && i < g->nnodes; ++i) busy |= 1u << i;
    }
    int rooms[MAX_CELLS], nr = 0;
    for (int i = 1; i < g->nnodes; ++i) {
        const cell *n = &g->nodes[i];
        if (n->index == main_count - 1 || n->deep_hole || n->deep_landing) continue;
        if (!n->is_main) {
            const int k = g->branches[n->branch].kind;
            if (k != B_EXIT && k != B_SWITCH && k != B_TRAP && k != B_NESTED && k != B_LOOP) continue;
        }
        rooms[nr++] = i;
    }
    pyrand_shuffle(&g->rng, rooms, nr, sizeof(int));
    int sorted_rooms[MAX_CELLS], ns = 0;
    for (int pass = 0; pass < 2; ++pass)
        for (int i = 0; i < nr; ++i)
            if (((busy >> rooms[i]) & 1u) == (unsigned)pass) sorted_rooms[ns++] = rooms[i];
    const long wanted = py_round_int(p->jump_rooms * g->nnodes);
    for (int ri = 0; ri < ns; ++ri) {
        long total = 0;
        for (int k = 0; k < CHALLENGE_KINDS; ++k) total += placed[k];
        if (total >= wanted) break;
        cell *n = &g->nodes[sorted_rooms[ri]];
        int a, b;
        if (!ends_of(g, n, &a, &b)) continue;
        span2 stretches[12];
        const int nst = outside(n, a < b ? a : b, a > b ? a : b, stretches);
        sort_stretches(stretches, nst);
        if (!nst || stretches[0].hi - stretches[0].lo < 2) continue;
        int options[6], no = 0;
        for (int i = 0; i < 3; ++i) options[no++] = C_PIT;
        if (p->chains) options[no++] = C_CHAIN;
        if (p->jump_down && n->forward_only) options[no++] = C_DOWN;
        int order[6];
        pyrand_sample(&g->rng, options, no, no, sizeof(int), order);
        for (int k = 0; k < no; ++k) {
            const challenge *ch = plan_room(g, n, order[k], 0.6, &stretches[0], 0, p->difficulty != DIFF_EASY);
            if (ch) { placed[ch->kind] += 1; break; }
        }
    }
}

int claim_double_drops(gen *g) {
    int rooms[MAX_CELLS];
    const int n = drop_rooms(g, rooms);
    const int wanted = pick(g, g->prof.double_drops);
    int placed = 0;
    for (int i = 0; i < n; ++i) {
        if (placed >= wanted) break;
        cell *c = &g->nodes[rooms[i]];
        int a, b;
        span2 stretches[12];
        int nst = 0;
        if (ends_of(g, c, &a, &b)) {
            nst = outside(c, a < b ? a : b, a > b ? a : b, stretches);
            sort_stretches(stretches, nst);
        }
        if (nst && plan_room(g, c, C_DDROP, 0.5, &stretches[0], 0, -1)) placed += 1;
    }
    return placed;
}

void plan_challenges(gen *g, int *placed) {
    const profile *p = &g->prof;
    const int rooms = g->nnodes, main_count = g->main_count;
    const double target[3] = {p->spikes * rooms, p->loose * rooms, p->chompers * rooms};
    int planned[3] = {0, 0, 0};
    int order[MAX_CELLS], no = 0, rest[MAX_CELLS], nrest = 0;
    for (int i = 1; i < main_count; ++i) order[no++] = i;
    pyrand_shuffle(&g->rng, order, no, sizeof(int));
    for (int i = main_count; i < g->nnodes; ++i) rest[nrest++] = i;
    pyrand_shuffle(&g->rng, rest, nrest, sizeof(int));
    for (int i = 0; i < nrest; ++i) order[no++] = rest[i];
    for (int oi = 0; oi < no; ++oi) {
        cell *n = &g->nodes[order[oi]];
        if (!n->is_main && g->branches[n->branch].kind == B_SECRET) continue;
        if (n->branch >= 0 && g->branches[n->branch].kind == B_NESTED && n->index == g->branches[n->branch].cells[0]) continue;
        int a, b;
        if (!ends_of(g, n, &a, &b)) continue;
        const int lo = a < b ? a : b, hi = a > b ? a : b;
        double need[3];
        for (int k = 0; k < 3; ++k) {
            const double d = target[k] - planned[k];
            need[k] = (d > 0.0 ? d : 0.0) / (target[k] > 1.0 ? target[k] : 1.0);
        }
        typedef struct stretch { int a, b, timed, slots; } stretch;
        stretch st[24];
        int ns = 0;
        span2 tmp[12];
        const int nout = outside(n, lo, hi, tmp);
        for (int i = 0; i < nout; ++i) {
            double sum = 0;
            sum += need[0];
            sum += need[1];
            sum += need[2];
            const double cap = 0.9 < sum * 0.6 ? 0.9 : sum * 0.6;
            st[ns++] = (stretch){tmp[i].lo, tmp[i].hi, 0, 1 + (pyrand_random(&g->rng) < cap)};
        }
        const int nin = inside(n, lo, hi, tmp);
        for (int i = 0; i < nin; ++i) st[ns++] = (stretch){tmp[i].lo, tmp[i].hi, 1, 0};
        if (n->obstacles)
            for (int i = 0; i < ns; ++i)
                if (st[i].timed) { st[i].slots = n->obstacles; break; }
        for (int si = 0; si < ns; ++si) {
            for (int slot = 0; slot < st[si].slots; ++slot) {
                for (int k = 0; k < 3; ++k) {
                    const double d = target[k] - planned[k];
                    need[k] = (d > 0.0 ? d : 0.0) / (target[k] > 1.0 ? target[k] : 1.0);
                }
                int kinds[8], nk = 0;
                double w[8];
                kinds[nk] = C_PIT; w[nk++] = 1.0;
                if (!st[si].timed) { kinds[nk] = C_SPIKES; w[nk++] = 0.3 + 3 * need[0]; }
                kinds[nk] = C_BRIDGE; w[nk++] = 0.2 + 3 * need[1];
                kinds[nk] = C_TRENCH; w[nk++] = 0.2 + 1.5 * need[1];
                if (p->chompers != 0.0) { kinds[nk] = C_CHOMPERS; w[nk++] = 0.2 + 3 * need[2]; }
                if (p->chains && !st[si].timed) { kinds[nk] = C_CHAIN; w[nk++] = 1.5; }
                if (p->jump_down && n->forward_only && !st[si].timed) { kinds[nk] = C_DOWN; w[nk++] = 1.2; }
                const int kind = kinds[pyrand_choices(&g->rng, w, nk)];
                const double lethal_share = 0.5 > p->lethal_pits ? 0.5 : p->lethal_pits;
                const int lethal = kind == C_PIT ? pyrand_random(&g->rng) < lethal_share : -1;
                const double spiky = kind == C_PIT ? 0.8 : 0.3 + 0.7 * need[0];
                const span2 stretch_ab = {st[si].a, st[si].b};
                const challenge *ch = plan_room(g, n, kind, spiky, &stretch_ab, st[si].timed, lethal);
                if (!ch) continue;
                int counts[3];
                tally(ch, counts);
                planned[0] += counts[0];
                planned[1] += counts[1];
                planned[2] += counts[2];
                placed[ch->kind] += 1;
            }
        }
    }
}

static void bottom(int grid[3][10], int row, int col, int kind) {
    if (kind == BOTTOM_DIP && row < 2) grid[row + 1][col] = T_FLOOR;
    else if (kind == BOTTOM_SPIKES && row < 2) {
        for (int r = row + 1; r < 2; ++r) grid[r][col] = T_EMPTY;
        grid[2][col] = T_SPIKES;
    } else
        for (int r = row + 1; r < 3; ++r) grid[r][col] = T_EMPTY;
}

void apply_challenges(cell *n) {
    for (int i = 0; i < n->nchallenges; ++i) {
        const challenge *ch = &n->challenges[i];
        for (int k = 0; k < ch->nroles; ++k) {
            const int role = ch->roles[k], col = ch->first + k, row = ch->row + (is_low(role) ? 1 : 0);
            if (role == R_GAP || role == R_LOWGAP || role == R_LOOSE) {
                n->grid[row][col] = role == R_LOOSE ? T_LOOSE : T_EMPTY;
                bottom(n->grid, row, col, ch->bottom);
                n->gaps |= cbit(col);
            } else if (role == R_SPIKE) n->grid[row][col] = T_SPIKES;
            else if (role == R_CHOMP) {
                n->grid[0][col] = T_WALL;
                n->grid[1][col] = T_CHOMPER;
                n->grid[2][col] = T_WALL;
            }
            n->used |= cbit(col);
        }
    }
}

/* --- halls, jams, corridors, switches, gates ----------------------------------------------------------------------- */

static int fixed_get(const cell *n, int col, int dflt) { return col >= 0 && col <= 9 && n->fixed[col] >= 0 ? n->fixed[col] : dflt; }

static int reserve_hall(gen *g, cell *n, int anywhere, int pit) {
    const int entry = entry_col(n);
    int a, b;
    if (!ends_of(g, n, &a, &b)) return 0;
    const int lo = a < b ? a : b, hi = a > b ? a : b;
    typedef struct spot { int row, first; } spot;
    spot spots[32];
    int ns = 0;
    static const int ROWS_PIT[1] = {2}, ROWS[6] = {0, 1, 1, 2, 2, 2};
    const int *rows = pit ? ROWS_PIT : ROWS, nrows = pit ? 1 : 6;
    for (int r = 0; r < nrows; ++r)
        for (int first = 1; first < 6; ++first) spots[ns++] = (spot){rows[r], first};
    if (pit && link_get(n, SIDE_DOWN) >= 0) return 0;
    pyrand_shuffle(&g->rng, spots, ns, sizeof(spot));
    const colset ports = port_cols(n);
    for (int si = 0; si < ns; ++si) {
        const int row = spots[si].row, first = spots[si].first;
        const colset cols = crange(first, first + 5);
        const int approach = entry < first ? first - 1 : first + 5;
        int far = -100;
        if (pit) {
            const int step = approach < first ? 1 : -1;
            far = step == 1 ? first + 5 : first - 1;
            if (!(1 <= far && far <= 8) || cin(n->reserved | ports, far) || !(anywhere || (lo <= far && far <= hi))) continue;
        }
        if (!(0 <= approach && approach <= 9) || (cols & n->reserved) || !(lo <= first && first + 4 <= hi)) continue;
        if (!(lo < first + 2 && first + 2 < hi)) continue;
        if (!anywhere) {
            int crossed = 0;
            for (int k = 0; k <= 5 && !crossed; ++k) {
                const int cc = k == 5 ? approach : first + k;
                for (int s = 0; s < n->nspans && !crossed; ++s) crossed = n->spans[s][0] <= cc && cc <= n->spans[s][1];
            }
            if (crossed) continue;
        }
        const colset block = cols | cbit(approach) | (pit ? cbit(far) : 0);
        int clash = 0, bmin = 100, bmax = -100;
        for (int c = -8; c <= 23; ++c) {
            if (!cin(block, c)) continue;
            if (c < bmin) bmin = c;
            if (c > bmax) bmax = c;
            if (fixed_get(n, c, row) != row) clash = 1;
        }
        if (clash) continue;
        int walls[2], nwalls = 0;
        if (row != 2) {
            const int cand[2] = {bmin - 1, bmax + 1};
            for (int k = 0; k < 2; ++k)
                if (cand[k] >= 0 && cand[k] <= 9) walls[nwalls++] = cand[k];
        }
        int bad = row == 0 && nwalls;
        for (int k = 0; k < nwalls && !bad; ++k)
            if (fixed_get(n, walls[k], row - 1) != row - 1 || cin(n->reserved, walls[k])) bad = 1;
        if (bad) continue;
        int saved[10];
        memcpy(saved, n->fixed, sizeof saved);
        for (int c = 0; c <= 9; ++c)
            if (cin(block, c)) n->fixed[c] = row;
        for (int k = 0; k < nwalls; ++k) n->fixed[walls[k]] = row - 1;
        int dummy[10];
        if (terrain(g, n, 0, dummy)) {
            n->hall = cols;
            n->reserved |= cols;
            for (int k = 0; k < nwalls; ++k) n->reserved |= cbit(walls[k]);
            if (pit) {
                n->pit_col = far;
                n->reserved |= block;
            }
            return 1;
        }
        memcpy(n->fixed, saved, sizeof saved);
    }
    return 0;
}

void doorway(const cell *n, int other, int *port, int *first, int *row) {
    const int side = link_side_of(n, other);
    if (side == SIDE_LEFT || side == SIDE_RIGHT) {
        const int col = side == SIDE_LEFT ? 0 : 9;
        *port = *first = col;
        *row = n->ports[side];
        return;
    }
    const int col = n->ports[side];
    *port = *first = col;
    *row = side == SIDE_UP ? (n->deep_landing ? 2 : n->loop_landing ? 1 : 0) : (n->deep_hole ? 0 : 2);
}

int fix_run(gen *g, cell *n, const int *cols, int ncols, int row) {
    for (int i = 0; i < ncols; ++i)
        if (cols[i] < 0 || cols[i] > 9 || fixed_get(n, cols[i], row) != row) return 0;
    int saved[10];
    memcpy(saved, n->fixed, sizeof saved);
    for (int i = 0; i < ncols; ++i) n->fixed[cols[i]] = row;
    int dummy[10];
    if (!terrain(g, n, 0, dummy)) {
        memcpy(n->fixed, saved, sizeof saved);
        return 0;
    }
    return 1;
}

int corridor_gate(gen *g, cell *n, int start, int row, int direction, const int *lengths, int nlengths, int limit) {
    for (int i = 0; i < nlengths; ++i) {
        const int length = lengths[i], gate = start + direction * length;
        int cols[16], nc = 0;
        for (int k = 0; k < length + 2; ++k) cols[nc++] = start + direction * k;
        if ((limit - (gate + direction)) * direction < 0 || (limit - gate) * direction <= 0 || !(1 <= gate && gate <= 8)) continue;
        if (cin(n->reserved, gate - 1) || cin(n->reserved, gate) || cin(n->reserved, gate + 1)) continue;
        if (fix_run(g, n, cols, nc, row)) {
            n->reserved |= crange(gate - 1, gate + 2);
            return gate;
        }
    }
    return -1;
}

/* Columns 2..8 farthest from the way in first (sorted by -abs(c - entry), stable). */
static int far_first(int entry, int *cols) {
    int nc = 0;
    for (int c = 2; c < 9; ++c) cols[nc++] = c;
    for (int i = 1; i < nc; ++i) {
        const int v = cols[i];
        int j = i - 1;
        while (j >= 0 && -abs(cols[j] - entry) > -abs(v - entry)) { cols[j + 1] = cols[j]; --j; }
        cols[j + 1] = v;
    }
    return nc;
}

static int set_jam(gen *g, cell *n, int col, int row, int step, colset shafts, int check_reserved) {
    int lo, hi;
    span_of(n, &lo, &hi);
    const int run[4] = {col - 2 * step, col - step, col, col + step};
    for (int k = 0; k < 4; ++k) {
        const int c = run[k];
        if (cin(shafts, c) || (check_reserved && cin(n->reserved, c)) || !(lo <= c && c <= hi) || fixed_get(n, c, row) != row) return 0;
    }
    int saved[10];
    memcpy(saved, n->fixed, sizeof saved);
    for (int k = 0; k < 4; ++k) n->fixed[run[k]] = row;
    int dummy[10];
    if (terrain(g, n, 0, dummy)) {
        n->has_jam = 1;
        n->jam_row = row;
        n->jam_col = col;
        n->jam_step = step;
        const int mn = run[0] < run[3] ? run[0] : run[3], mx = run[0] > run[3] ? run[0] : run[3];
        n->reserved |= crange(mn - 1, mx + 2);
        return 1;
    }
    memcpy(n->fixed, saved, sizeof saved);
    return 0;
}

static colset shafts_of(const cell *n) {
    colset s = 0;
    for (int side = SIDE_UP; side <= SIDE_DOWN; ++side)
        if (n->ports[side] >= 0) s |= crange(n->ports[side] - 1, n->ports[side] + 2);
    return s;
}

static int jam_room(gen *g, cell *low) {
    const int entry = entry_col(low), step = entry < 5 ? 1 : -1;
    int cols[7];
    const int nc = far_first(entry, cols);
    for (int ci = 0; ci < nc; ++ci)
        for (int jam_row = 2; jam_row >= 1; --jam_row)
            if (set_jam(g, low, cols[ci], jam_row, step, shafts_of(low), 1)) return 1;
    return 0;
}

void reserve_return(gen *g) {
    branch *back = NULL;
    for (int bi = 0; bi < g->nbranches && !back; ++bi)
        if (g->branches[bi].kind == B_RETURN && g->branches[bi].ncells) back = &g->branches[bi];
    if (!back) return;
    cell *lower = &g->nodes[back->attach];
    int chain[MAX_CELLS + 1], nchain = 0;
    chain[nchain++] = lower->index;
    for (int i = 0; i < back->ncells; ++i) chain[nchain++] = back->cells[i];
    const cell *last = &g->nodes[chain[nchain - 1]];
    int upper = -1;
    for (int k = 0; k < last->nlinks && upper < 0; ++k) {
        const int o = last->link_target[k];
        if (g->nodes[o].is_main && o != lower->index) upper = o;
    }
    for (int i = nchain - 1; i > 0; --i) {
        cell *top = &g->nodes[chain[i]], *low = &g->nodes[chain[i - 1]];
        const int above = i == nchain - 1 ? upper : chain[i + 1];
        int port, first, row;
        doorway(top, above, &port, &first, &row);
        const int toward = port_col(top, low->index), direction = toward > port ? 1 : -1;
        const int offset = port == top->ports[SIDE_UP] || port == top->ports[SIDE_DOWN] ? 1 : 0;
        int saved_fixed[10];
        memcpy(saved_fixed, top->fixed, sizeof saved_fixed);
        const colset saved_reserved = top->reserved;
        static const int LENGTHS[3] = {2, 3, 1};
        const int gate = corridor_gate(g, top, port + direction * offset, row, direction, LENGTHS, 3, toward);
        if (gate < 0) continue;
        if (jam_room(g, low)) {
            back->has_gate_slot = 1;
            back->slot_node = top->index;
            back->slot_col = gate;
            back->switch_cell = low->index;
            return;
        }
        memcpy(top->fixed, saved_fixed, sizeof saved_fixed);
        top->reserved = saved_reserved;
    }
    gen_fail(g, "no room for the jammed gate on the way back up");
}

void reserve_jams(gen *g) {
    for (int bi = 0; bi < g->nbranches; ++bi) {
        const branch *b = &g->branches[bi];
        if (b->kind != B_JAM) continue;
        cell *n = &g->nodes[b->cells[b->ncells - 1]];
        const int entry = entry_col(n), step = entry < 5 ? 1 : -1;
        int cols[7];
        const int nc = far_first(entry, cols);
        int done = 0;
        for (int ci = 0; ci < nc && !done; ++ci)
            for (int row = 2; row >= 1 && !done; --row) done = set_jam(g, n, cols[ci], row, step, shafts_of(n), 0);
        if (!done) gen_fail(g, "switch room has no space for a jam ledge");
    }
}

static void plan_switch(gen *g, cell *n, int far) {
    int port, first, row;
    doorway(n, n->attach, &port, &first, &row);
    const int direction = port < 5 ? 1 : -1;
    const int shaft = port == n->ports[SIDE_UP] ? n->ports[SIDE_UP] : port == n->ports[SIDE_DOWN] ? n->ports[SIDE_DOWN] : -1;
    const int begin = first + direction * (shaft >= 0 ? 2 : 0);
    int distances[4], nd;
    if (far) {
        static const int FAR[3] = {6, 5, 4};
        pyrand_sample(&g->rng, FAR, 3, 3, sizeof(int), distances);
        distances[3] = 3;
        nd = 4;
    } else {
        static const int NEAR[3] = {3, 4, 5};
        pyrand_sample(&g->rng, NEAR, 3, 3, sizeof(int), distances);
        nd = 3;
    }
    for (int i = 0; i < nd; ++i) {
        const int distance = distances[i], col = begin + direction * distance;
        if (!(1 <= col && col <= 8)) continue;
        int cols[16], nc = 0;
        for (int k = 0; k < distance + 2; ++k) {
            const int c = begin + direction * k;
            if (0 <= c && c <= 9) cols[nc++] = c;
        }
        int bad = 0;
        for (int k = 1; k < nc && !bad; ++k) bad = cin(n->reserved, cols[k]);
        if (bad) continue;
        if (fix_run(g, n, cols, nc, row)) {
            n->switch_col = col;
            n->reserved |= crange(col - 1, col + 2);
            return;
        }
    }
}

static void set_slot(branch *b, int node, int col) {
    b->has_gate_slot = 1;
    b->slot_node = node;
    b->slot_col = col;
}

void plan_gates(gen *g) {
    const profile *p = &g->prof;
    const int main_count = g->main_count;
    const int near = p->timing[1] < 0.8;
    static const int L_NEAR[4] = {2, 3, 1, 4}, L_LOOSE[5] = {4, 3, 5, 2, 1}, L_MID[4] = {3, 2, 4, 1};
    const int *lengths = near ? L_NEAR : p->timing[0] >= 0.5 ? L_LOOSE : L_MID;
    const int nlengths = near ? 4 : p->timing[0] >= 0.5 ? 5 : 4;
    static const int TRAP_NEAR[3] = {3, 4, 5}, TRAP_FAR[3] = {4, 5, 3}, L234[3] = {2, 3, 4}, L2314[4] = {2, 3, 1, 4};
    const int *trap_span = near ? TRAP_NEAR : TRAP_FAR;
    for (int bi = 0; bi < g->nbranches; ++bi) {
        branch *b = &g->branches[bi];
        if (!is_puzzle(b->kind)) continue;
        cell *end = &g->nodes[b->cells[b->ncells - 1]];
        if (b->kind != B_JAM) plan_switch(g, end, !near && b->kind != B_TRAP);
        if (b->kind == B_NESTED) {
            plan_switch(g, &g->nodes[b->switch_cell], 0);
            cell *first = &g->nodes[b->cells[0]];
            int port, f, row;
            doorway(first, b->attach, &port, &f, &row);
            const int inner_port = port_col(first, b->cells[1]);
            const int step = inner_port > port ? 1 : -1;
            const int offset = port == first->ports[SIDE_UP] || port == first->ports[SIDE_DOWN] ? 1 : 0;
            const int inner = corridor_gate(g, first, port + step * offset, row, step, L2314, 4, inner_port);
            if (inner >= 0) b->inner_slot = inner;
        }
        if (b->kind == B_JAM) {
            const int last = b->attach + GATE_REACH[B_JAM] < main_count - 1 ? b->attach + GATE_REACH[B_JAM] : main_count - 1;
            for (int index = b->attach + 2; index <= last; ++index) {
                cell *n = &g->nodes[index];
                const int on = index + 1 < main_count ? index + 1 : -1;
                int port, f, row;
                doorway(n, g->nodes[index - 1].index, &port, &f, &row);
                const int exit_col = on >= 0 ? port_col(n, on) : (port >= 5 ? 1 : 8);
                const int direction = exit_col > port ? 1 : -1;
                const int offset = port == n->ports[SIDE_UP] || port == n->ports[SIDE_DOWN] ? 1 : 0;
                const int gate = corridor_gate(g, n, port + direction * offset, row, direction, L234, 3, exit_col);
                if (gate >= 0) { set_slot(b, index, gate); break; }
            }
            continue;
        }
        if (b->kind == B_LOOP) {
            const int hole = end->ports[SIDE_DOWN];
            const int step = entry_col(end) > hole ? 1 : -1;
            for (int distance = 2; distance <= 3; ++distance) {
                const int col = hole + step * distance;
                int cols[3], nc = 0;
                for (int k = 1; k <= distance; ++k) cols[nc++] = hole + step * k;
                int overlap = 0;
                for (int k = 0; k < nc; ++k) overlap |= cin(end->reserved, cols[k]) && cols[k] != hole + step;
                if (1 <= col && col <= 8 && !overlap && fix_run(g, end, cols, nc, 2)) {
                    end->switch_col = col;
                    for (int k = 0; k < nc; ++k) end->reserved |= cbit(cols[k]);
                    break;
                }
            }
            cell *n = &g->nodes[b->attach + 1];
            int port, f, row;
            doorway(n, b->cells[b->ncells - 1], &port, &f, &row);
            const int ahead = b->attach + 2 < main_count ? port_col(n, b->attach + 2) : (port >= 5 ? 1 : 8);
            const int direction = ahead > port ? 1 : -1;
            const int gate = corridor_gate(g, n, port + direction, row, direction, L234, 3, ahead);
            if (gate >= 0) set_slot(b, b->attach + 1, gate);
            continue;
        }
        cell *attach = &g->nodes[b->attach];
        const int on = b->attach + 1;
        const int *span = b->kind == B_TRAP ? trap_span : lengths;
        const int nspan = b->kind == B_TRAP ? 3 : nlengths;
        int port, f, row;
        doorway(attach, b->cells[0], &port, &f, &row);
        const int exit_port = port_col(attach, on), entry = entry_col(attach);
        int direction = exit_port > port ? 1 : -1;
        const int between = (port - entry) * direction > 0 && (exit_port - port) * direction > 0;
        if (between) {
            const int offset = port == attach->ports[SIDE_UP] || port == attach->ports[SIDE_DOWN] ? 1 : 0;
            const int gate = corridor_gate(g, attach, port + direction * offset, row, direction, span, nspan, exit_port);
            if (gate >= 0) { set_slot(b, b->attach, gate); continue; }
        }
        if (on < main_count) {
            cell *n = &g->nodes[on];
            doorway(n, attach->index, &port, &f, &row);
            const int ahead = on + 1 < main_count ? port_col(n, on + 1) : (port >= 5 ? 1 : 8);
            direction = ahead > port ? 1 : -1;
            const int offset = port == n->ports[SIDE_UP] || port == n->ports[SIDE_DOWN] ? 1 : 0;
            const int gate = corridor_gate(g, n, port + direction * offset, row, direction, b->kind == B_TRAP ? trap_span : L234, 3, ahead);
            if (gate >= 0) set_slot(b, on, gate);
        }
    }
}

static void add_span(cell *n, int a, int b) {
    if (n->nspans < MAX_SPANS) {
        n->spans[n->nspans][0] = a;
        n->spans[n->nspans++][1] = b;
    }
}

void settle_timing(gen *g) {
    const profile *p = &g->prof;
    const int main_count = g->main_count;
    for (int i = 0; i < g->nnodes; ++i) g->nodes[i].timed_by = 0;
    for (int bi = 0; bi < g->nbranches; ++bi) {
        const branch *b = &g->branches[bi];
        if (!is_puzzle(b->kind) || b->kind == B_JAM) continue;
        if (b->kind == B_LOOP) {
            cell *end = &g->nodes[b->cells[b->ncells - 1]], *gate_room = &g->nodes[b->attach + 1];
            const int hole = end->ports[SIDE_DOWN], landing = gate_room->ports[SIDE_UP];
            const int sw = end->switch_col >= 0 ? end->switch_col : hole;
            const int gate = b->has_gate_slot ? b->slot_col : landing;
            cell *rooms[2] = {end, gate_room};
            add_span(end, hole < sw ? hole : sw, hole > sw ? hole : sw);
            end->timed_by |= 1u << bi;
            add_span(gate_room, landing < gate ? landing : gate, landing > gate ? landing : gate);
            gate_room->timed_by |= 1u << bi;
            const int k = pick(g, p->timed_obstacles);
            for (int i = 0; i < k; ++i) rooms[pyrand_below(&g->rng, 2)]->obstacles += 1;
            continue;
        }
        cell *rooms[MAX_CELLS * 2];
        int nr = 0;
        cell *end = &g->nodes[b->cells[b->ncells - 1]];
        int entry = entry_col(end);
        const int sw = end->switch_col >= 0 ? end->switch_col : (entry >= 5 ? 1 : 8);
        typedef struct sp { cell *n; int a, b; } sp;
        sp spans[MAX_CELLS + 4];
        int ns = 0;
        spans[ns++] = (sp){end, entry < sw ? entry : sw, entry > sw ? entry : sw};
        for (int i = 0; i + 1 < b->ncells; ++i) spans[ns++] = (sp){&g->nodes[b->cells[i]], 0, 9};
        if (b->switch_cell >= 0) spans[ns++] = (sp){&g->nodes[b->switch_cell], 0, 9};
        cell *attach = &g->nodes[b->attach];
        const int port = port_col(attach, b->cells[0]);
        if (b->has_gate_slot && b->slot_node == b->attach) {
            const int gate = b->slot_col;
            spans[ns++] = (sp){attach, port < gate ? port : gate, port > gate ? port : gate};
        } else if (b->attach + 1 < main_count) {
            const int on = port_col(attach, b->attach + 1);
            spans[ns++] = (sp){attach, port < on ? port : on, port > on ? port : on};
            cell *nxt = &g->nodes[b->attach + 1];
            const int gate = b->has_gate_slot ? b->slot_col : (b->attach + 2 < main_count ? port_col(nxt, b->attach + 2) : 9);
            entry = entry_col(nxt);
            spans[ns++] = (sp){nxt, entry < gate ? entry : gate, entry > gate ? entry : gate};
        }
        for (int i = 0; i < ns; ++i) {
            add_span(spans[i].n, spans[i].a, spans[i].b);
            spans[i].n->timed_by |= 1u << bi;
            rooms[nr++] = spans[i].n;
        }
        const int k = pick(g, p->timed_obstacles);
        for (int i = 0; i < k; ++i) rooms[pyrand_below(&g->rng, (uint32_t)nr)]->obstacles += 1;
    }
    for (int i = 0; i < g->nnodes; ++i) g->nodes[i].timed = g->nodes[i].timed_by != 0;
}

static int room_for_fight(const gen *g, const cell *n) {
    int a, b;
    if (!ends_of(g, n, &a, &b)) return 0;
    return abs(b - a) - popcount(n->reserved);
}

void plan_guards(gen *g, int pit) {
    const profile *p = &g->prof;
    const int main_count = g->main_count;
    long total = py_round_int(p->guards * g->nnodes);
    if (main_count >= 5 && total < 1) total = 1;
    int route[MAX_CELLS], nr = 0;
    for (int i = 1; i < main_count; ++i)
        if (g->nodes[i].skeleton_col < 0) route[nr++] = i;
    int keys[MAX_CELLS];
    for (int i = 0; i < nr; ++i) keys[i] = (room_for_fight(g, &g->nodes[route[i]]) >= 6) * 100 + route[i];
    for (int i = 1; i < nr; ++i) {
        const int v = route[i], k = keys[i];
        int j = i - 1;
        while (j >= 0 && keys[j] > k) { route[j + 1] = route[j]; keys[j + 1] = keys[j]; --j; }
        route[j + 1] = v;
        keys[j + 1] = k;
    }
    int switches[MAX_CELLS], nsw = 0;
    for (int i = main_count; i < g->nnodes; ++i) {
        const cell *n = &g->nodes[i];
        const branch *b = &g->branches[n->branch];
        int on[SIDES];
        const int k = b->kind;
        if ((k == B_SWITCH || k == B_TRAP || k == B_NESTED || k == B_EXIT || k == B_TREASURE || k == B_HIDDEN) &&
            n->index != b->switch_cell && (k == B_EXIT || !onward(g, n, on)))
            switches[nsw++] = i;
    }
    int chosen[MAX_CELLS], nch = 0;
    for (int i = nr - 1; i >= 0; --i) {
        if (nch >= total) break;
        cell *n = &g->nodes[route[i]];
        int apart = 1;
        for (int c = 0; c < nch; ++c) apart &= abs(n->index - chosen[c]) > 1;
        if (apart && reserve_hall(g, n, 0, pit)) { n->guard_room = 1; chosen[nch++] = n->index; }
    }
    if (p->difficulty != DIFF_EASY) {
        pyrand_shuffle(&g->rng, switches, nsw, sizeof(int));
        for (int i = 0; i < nsw; ++i) {
            if (nch >= total) break;
            cell *n = &g->nodes[switches[i]];
            if (reserve_hall(g, n, 1, pit)) { n->guard_room = 1; chosen[nch++] = n->index; }
        }
    }
    int paths[MAX_CELLS], np = 0;
    for (int i = main_count; i < g->nnodes; ++i) {
        const cell *n = &g->nodes[i];
        const int k = g->branches[n->branch].kind;
        if ((k == B_LOOP || k == B_RETURN) && !n->guard_room) paths[np++] = i;
    }
    pyrand_shuffle(&g->rng, paths, np, sizeof(int));
    for (int i = 0; i < np; ++i) {
        if (nch >= total) break;
        cell *n = &g->nodes[paths[i]];
        int apart = 1;
        for (int c = 0; c < nch; ++c) apart &= abs(n->index - chosen[c]) > 1;
        if (apart && reserve_hall(g, n, 0, pit)) { n->guard_room = 1; chosen[nch++] = n->index; }
    }
}

void reserve_objective(cell *n) {
    const int entry = entry_col(n);
    int lo, hi;
    span_of(n, &lo, &hi);
    int cols[10], nc = 0;
    for (int c = lo > 1 ? lo : 1; c <= (hi < 8 ? hi : 8); ++c) cols[nc++] = c;
    for (int i = 1; i < nc; ++i) {
        const int v = cols[i];
        int j = i - 1;
        while (j >= 0 && -abs(cols[j] - entry) > -abs(v - entry)) { cols[j + 1] = cols[j]; --j; }
        cols[j + 1] = v;
    }
    for (int i = 0; i < nc; ++i) {
        const int col = cols[i];
        if (abs(col - entry) >= 3 && !(crange(col - 1, col + 2) & n->reserved)) {
            n->objective_col = col;
            n->reserved |= crange(col - 1, col + 2);
            return;
        }
    }
}

int reserve_skeleton(gen *g) {
    int rooms[MAX_CELLS], nr = 0;
    for (int i = 1; i + 1 < g->main_count; ++i)
        if (link_get(&g->nodes[i], SIDE_DOWN) < 0 && !g->nodes[i].deep_hole) rooms[nr++] = i;
    pyrand_shuffle(&g->rng, rooms, nr, sizeof(int));
    for (int ri = 0; ri < nr; ++ri) {
        cell *n = &g->nodes[rooms[ri]];
        const int entry = entry_col(n), on = port_col(n, n->index + 1);
        static const int RANGE[3] = {4, 5, 6};
        int cols[3];
        pyrand_sample(&g->rng, RANGE, 3, 3, sizeof(int), cols);
        for (int k = 0; k < 3; ++k) {
            const int col = cols[k];
            int run[6];
            for (int i = 0; i < 6; ++i) run[i] = col - 3 + i;
            if (!(entry < col - 3 && col - 3 < col + 2 && col + 2 < on) || (crange(col - 3, col + 3) & (port_cols(n) | n->reserved))) continue;
            if (fix_run(g, n, run, 6, 2)) {
                n->skeleton_col = col;
                n->reserved |= crange(col - 3, col + 3);
                return n->index;
            }
        }
    }
    gen_fail(g, "no route room for the skeleton");
}

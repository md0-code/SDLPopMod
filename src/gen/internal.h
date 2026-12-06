/* The generator's working state (generate.py's _Cell, _Branch, _Challenge and Profile), shared by its two halves:
 * plan.c (topology, marks, ports, terrain, challenges, gates and guards planned) and build.c (the level made from them). */
#ifndef GEN_INTERNAL_H
#define GEN_INTERNAL_H

#include "generate.h"
#include "pyrand.h"

#include <setjmp.h>

#define MAX_CELLS 24
#define MAX_BRANCHES 24
#define MAX_CHALLENGES 8
#define MAX_SPANS 8

/* --- the profile (difficulty.py) ---------------------------------------------------------------------------------- */

enum { FLAVOR_BALANCED, FLAVOR_GAUNTLET, FLAVOR_LABYRINTH, FLAVOR_DUEL, FLAVOR_TOWER };
enum { LIFE_ROUTE, LIFE_TREASURE, LIFE_SECRET };

typedef struct span2 { int lo, hi; } span2;

typedef struct profile {
    int difficulty, flavor;
    span2 rooms, gate_puzzles, detour, exit_detour, nested;
    double timing[2];
    span2 timed_obstacles, trap_gates, jams;
    double loose, spikes, chompers;
    span2 hidden_routes;
    int hidden_mandatory;
    int gap_widths[3], ngap_widths;
    double lethal_pits;
    int min_runup;                       /* 0: None */
    int grabs, jump_down, chains;
    double guards;
    int guard_skills[4], nguard_skills, boss_skills[3], nboss_skills;
    int guard_hp;
    double heal_per_6;
    span2 hurt_decoys;
    int life;
    span2 secrets;
    int feather;
    double vertical;
    double port_rows[3];
    double jump_rooms;
    span2 double_drops, loops, loop_len;
} profile;

void make_profile(profile *p, int difficulty, uint64_t seed);
unsigned profile_moves(const profile *p);
int profile_gate_frames(const profile *p);

/* --- sets of columns -------------------------------------------------------------------------------------------- */

typedef uint32_t colset;                 /* columns -8..23 */
static inline colset cbit(int c) { return c >= -8 && c <= 23 ? 1u << (c + 8) : 0u; }
static inline int cin(colset s, int c) { return (s & cbit(c)) != 0; }
static inline colset crange(int lo, int hi_exclusive) {
    colset s = 0;
    for (int c = lo; c < hi_exclusive; ++c) s |= cbit(c);
    return s;
}

/* A set of small integers iterated as CPython iterates it (insertion with linear probing; resizes keep slot order). */
typedef struct pyset { int size, used, fill; int slot[64]; } pyset;
void pyset_clear(pyset *s);
void pyset_add(pyset *s, int v);
int pyset_has(const pyset *s, int v);
/* The values in iteration order; returns how many. */
int pyset_list(const pyset *s, int *out);

/* --- cells, branches, challenges ------------------------------------------------------------------------------------ */

enum { B_SWITCH, B_TRAP, B_JAM, B_NESTED, B_LOOP, B_EXIT, B_TREASURE, B_SECRET, B_HIDDEN, B_RETURN };
static inline int is_puzzle(int kind) { return kind <= B_LOOP; }
extern const int SPACING[5], GATE_REACH[5];

typedef struct branch {
    int kind, size, attach;
    int cells[MAX_CELLS], ncells;
    int switch_cell;
    int has_gate_slot, slot_node, slot_col;
    int inner_slot;                      /* -1: None */
    int planned, spare;
} branch;

enum { R_FLOOR, R_GAP, R_LOWGAP, R_LOW, R_SPIKE, R_CHOMP, R_LOOSE, R_DEEP };
enum { C_PIT, C_CHAIN, C_SPIKES, C_CHOMPERS, C_BRIDGE, C_TRENCH, C_DDROP, C_DOWN, CHALLENGE_KINDS };
enum { BOTTOM_DIP, BOTTOM_SPIKES, BOTTOM_VOID };

typedef struct challenge {
    int kind;
    int roles[24], nroles;
    int bottom, row, first;
} challenge;

typedef struct cell {
    int index, x, y, is_main;
    int link_side[SIDES], link_target[SIDES], nlinks;   /* links, in insertion order */
    int ports[SIDES];                    /* -1: none */
    int attach;                          /* -1: None */
    int fixed[10];                       /* -1: not fixed */
    int rows[10];                        /* -1: none */
    colset holes, cliffs, gaps, used, reserved, hall, no_hazard;
    pyset waypoints;
    groom room;
    int grid[3][10];
    int mods[3][10];                     /* -1: none */
    int has_guard;
    gguard guard;
    int timed, obstacles, forward_only, guard_room;
    int branch;                          /* -1: None */
    challenge challenges[MAX_CHALLENGES];
    int nchallenges;
    int deep_hole, deep_landing, loop_landing, plug, plug_up, drop_room;
    int has_jam, jam_row, jam_col, jam_step;
    int switch_col, potion_col, hint_col, objective_col;   /* -1: None */
    int pref[SIDES][4], npref[SIDES], has_pref[SIDES];
    uint32_t timed_by;
    int spans[MAX_SPANS][2], nspans;
    int skeleton_col, pit_col;           /* -1: None */
    int role;
} cell;

enum { ROLE_MAIN, ROLE_BRANCH, ROLE_OTHER };

typedef struct gtry { jmp_buf jb; struct gtry *prev; } gtry;

typedef struct gen {
    pyrand rng;
    profile prof;
    cell nodes[MAX_CELLS];
    int nnodes, main_count;
    branch branches[MAX_BRANCHES];
    int nbranches;
    int spare;
    gtry *try_top;
    char error[256];
} gen;

/* Raises a ValueError: back to the innermost try. */
#if defined(_MSC_VER)
__declspec(noreturn)
#else
__attribute__((noreturn))
#endif
void gen_fail(gen *g, const char *fmt, ...);
#define GEN_TRY(g, t) ((t).prev = (g)->try_top, (g)->try_top = &(t), setjmp((t).jb) == 0)
#define GEN_END(g, t) ((g)->try_top = (t).prev)

int pick(gen *g, span2 s);

/* Cell helpers. */
int link_get(const cell *n, int side);   /* the target, -1 when no link that way */
int link_side_of(const cell *n, int target);   /* the side, -1 when none */
int port_col(const cell *n, int other);
int entry_col(const cell *n);
int onward(const gen *g, const cell *n, int *out);
void span_of(const cell *n, int *lo, int *hi);
colset port_cols(const cell *n);
/* _profile(None, node) feasible, or with rng: the rows; 0 when infeasible. */
int terrain(gen *g, cell *n, int sample, int rows[10]);
int fix_run(gen *g, cell *n, const int *cols, int ncols, int row);
int ends_of(const gen *g, const cell *n, int *a, int *b);
void doorway(const cell *n, int other, int *port, int *first, int *row);
int corridor_gate(gen *g, cell *n, int start, int row, int direction, const int *lengths, int nlengths, int limit);
int outside(const cell *n, int lo, int hi, span2 *out);
int inside(const cell *n, int lo, int hi, span2 *out);

/* The stages of _generate, in order (plan.c). */
void topology(gen *g, int room_count);
void mark_rooms(gen *g, int *hidden_routes, int *hidden_ceilings, int *slow_fall_drop);
void prefer_ports(gen *g);
void assign_ports(gen *g);
void reserve_ports(cell *n);
void reserve_jams(gen *g);
void reserve_return(gen *g);
void reserve_objective(cell *n);
void plan_gates(gen *g);
void settle_timing(gen *g);
void plan_guards(gen *g, int pit);
int claim_double_drops(gen *g);
void claim_jumps(gen *g, int *placed);
void plan_challenges(gen *g, int *placed);
void carve(cell *n);
void apply_challenges(cell *n);
int reserve_skeleton(gen *g);

#endif /* GEN_INTERNAL_H */

/* The level generator's model, as popmcp's models.py and validation.py have it: rooms of 3x10 tiles linked left,
 * right, up and down, a start, button events, and the movement graph the route checks walk. Positions are
 * (room id, row, column), numbered (id - 1) * 30 + row * 10 + column so that their order is Python's tuple order. */
#ifndef GEN_MODEL_H
#define GEN_MODEL_H

#include <setjmp.h>
#include <stddef.h>
#include <stdint.h>

#define GEN_ROOMS 24
#define GEN_POSITIONS (GEN_ROOMS * 30)
#define GEN_EVENTS 48
#define GEN_TARGETS 4

enum { SIDE_LEFT, SIDE_RIGHT, SIDE_UP, SIDE_DOWN, SIDES };

/* Tiles. */
enum {
    T_EMPTY = 0, T_FLOOR = 1, T_SPIKES = 2, T_PILLAR = 3, T_GATE = 4, T_CLOSER = 6, T_POTION = 10, T_LOOSE = 11,
    T_DEBRIS = 14, T_OPENER = 15, T_EXIT_LEFT = 16, T_EXIT_RIGHT = 17, T_CHOMPER = 18, T_TORCH = 19, T_WALL = 20,
    T_SKELETON = 21, T_SWORD = 22, T_TORCH_DEBRIS = 30
};
enum { HEAL = 1, LIFE = 2, SLOW_FALL = 3, HURT = 5 };
#define FAKE_WALL 50

/* Moves (validation.py MOVE_FRAMES), in its order. */
enum { MV_WALK, MV_JUMP, MV_JUMP3, MV_GRAB3, MV_JUMPDOWN, MV_GRABDOWN, MV_DROP, MV_HANGDROP, MV_HANGGRAB, MV_CLIMB,
       MV_LOOSE_FALL, MV_KNOCK, MV_HOP, MV_FEATHER, MOVES };
#define MOVE(m) (1u << (m))
#define BASE_MOVES (MOVE(MV_WALK) | MOVE(MV_JUMP) | MOVE(MV_DROP) | MOVE(MV_HANGDROP) | MOVE(MV_CLIMB) | MOVE(MV_LOOSE_FALL) | MOVE(MV_KNOCK))
extern const int MOVE_FRAMES[MOVES];
#define WALK_START 4
#define GATE_FRAMES 105
#define GATE_OPENS 36
#define GATE_WINDOW 141
#define CHOMPER_WAIT 15

typedef struct gguard {
    int row, col, left, skill, colour;
} gguard;

typedef struct groom {
    int id, map_x, map_y;
    uint8_t tiles[30], mods[30];
    int links[SIDES];                    /* room ids, 0: none */
    int has_guard;
    gguard guard;
} groom;

typedef struct gpoint { int room, row, col; } gpoint;

typedef struct gevent {
    char id[40];
    gpoint button;
    int close;                           /* action "close" (else "open") */
    int ntargets;
    gpoint targets[GEN_TARGETS];
} gevent;

typedef struct glevel {
    groom *rooms[GEN_ROOMS];             /* Level.rooms, in order (shared with the generator's rooms, or own_rooms) */
    int nrooms;
    groom own_rooms[GEN_ROOMS];
    gpoint start;
    int start_left;
    gevent events[GEN_EVENTS];
    int nevents;
    /* options */
    unsigned moves;                      /* 0: BASE_MOVES */
    int min_runup, gate_frames, starts_with_sword;
    int main_route[GEN_ROOMS], nmain;
    int one_way[GEN_ROOMS][2], none_way;
    int mouse_room;                      /* the mouse feature's room, 0: none */
} glevel;

/* Room by id; NULL when there is none. */
groom *level_room(const glevel *lv, int id);
/* A deep copy: its rooms its own. */
void level_copy(glevel *dst, const glevel *src);

static inline int pos_index(int room, int row, int col) { return (room - 1) * 30 + row * 10 + col; }
static inline int pos_room(int p) { return p / 30 + 1; }
static inline int pos_row(int p) { return p / 10 % 3; }
static inline int pos_col(int p) { return p % 10; }

/* --- the movement graph ------------------------------------------------------------------------------------------ */

#define GRAPH_EDGES 24
typedef struct ggraph {
    uint8_t node[GEN_POSITIONS];         /* 1: a standing position */
    uint8_t count[GEN_POSITIONS];
    int16_t target[GEN_POSITIONS][GRAPH_EDGES];
    uint8_t kind[GEN_POSITIONS][GRAPH_EDGES];
} ggraph;

/* A set of positions. */
typedef struct gset { uint8_t in[GEN_POSITIONS]; } gset;

/* movement_graph(level, open_gates, blocked_rooms, moves, runup, avoid, feather): moves 0 for the level's own,
 * feather -1 for "when the level holds a slow-fall potion". blocked_rooms and avoid may be NULL. */
void movement_graph(ggraph *g, const glevel *lv, const gset *open_gates, const uint8_t *blocked_rooms, unsigned moves,
                    int runup, const gset *avoid, int feather);
/* Frames of the quickest movement (1 << 30: none), and its steps when `steps` is given: (from, to, kind) triples. */
int quickest(const ggraph *g, int start, int goal, const gset *chompers, int *steps, int *nsteps);
int travel_frames(const glevel *lv, const ggraph *g, int start, int goal);
void reachable(const ggraph *g, int start, gset *out);

/* validation.py's checks: 1 when the level passes, else 0 with the reason in err. */
int validate_structure(const glevel *lv, char *err, size_t n);
int validate_route(const glevel *lv, char *err, size_t n);
int validate_loose_collapse(const glevel *lv, char *err, size_t n);
int validate_no_softlock(const glevel *lv, char *err, size_t n);
/* generate.py's rules, all of them (validate_generation_rules). */
int validate_generation_rules(const glevel *lv, char *err, size_t n);

/* gate_runs: frames from each opener (not the mouse's) to each gate it opens, and whether its switch is jammed. */
typedef struct grun { int frames, jammed; } grun;
int gate_runs(const glevel *lv, grun *out, int max);

/* The tile at a position (WALL for none). */
int level_tile(const glevel *lv, int pos);
/* The neighbour of a position across links; -1 for none. */
int level_adjacent(const glevel *lv, int pos, int dr, int dc);

/* --- the native level file ---------------------------------------------------------------------------------------- */

#define LEVEL_SIZE 2305
/* write_level: the level written over a base level file's bytes (native.py). 0 when the event table overflows. */
int level_encode(const glevel *lv, const uint8_t *base, uint8_t out[LEVEL_SIZE]);

#endif /* GEN_MODEL_H */

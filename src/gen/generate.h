/* popmcp's generate.py in C: a seeded level at a difficulty, the same level popmcp makes for the same seed. */
#ifndef GEN_GENERATE_H
#define GEN_GENERATE_H

#include "model.h"

enum { DIFF_EASY, DIFF_NORMAL, DIFF_HARD, DIFF_EXPERT };
enum { FEAT_SKELETON = 1, FEAT_SKELETON_GUARDS = 2, FEAT_MIRROR = 4, FEAT_MOUSE = 8 };

/* A generated level and what the level set's mod.ini needs of it. */
typedef struct gen_result {
    glevel level;                        /* its rooms are its own */
    int guard_hp, skeleton_guards;
    int has_skeleton, skel_room, skel_row, skel_col, skel_trig1, skel_trig2, skel_skill;
    int has_mirror, mirror_room, mirror_row, mirror_col;
    int has_mouse, mouse_room;
    int slow_fall;                       /* a slow-fall potion lies in it */
} gen_result;

/* generate(seed, difficulty=..., starts_with_sword=..., skip_rooms=..., features=...): 1 with the level, else 0 with
 * the reason. skip: room numbers left unused (a mask of 1 << id). */
int gen_level(uint64_t seed, int difficulty, int starts_with_sword, uint32_t skip, unsigned features, gen_result *out,
              char *err, size_t errlen);

#endif /* GEN_GENERATE_H */

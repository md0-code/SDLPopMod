/* The level generator of sdlpop-mcp (popmcp), in C: a seeded level at a difficulty, or a campaign of twelve, written
 * as an SDLPoP level set (a folder with data/LEVELS/res20NN.bin and mod.ini). */
#ifndef POPGEN_H
#define POPGEN_H

#include <stddef.h>
#include <stdint.h>

#define POPGEN_LEVEL_SIZE 2305u

/* `data_dir`: SDLPoP's data/ (its LEVELS/res2002.bin is the base the levels are written over); `ini`: the text of SDLPoP's
 * shipped SDLPoP.ini, NUL-terminated (the fixes a slow-fall level turns off are read from it); `out_dir`: the level
 * set's folder, replaced. 1 on success, else 0 with the reason. */
int popgen_level(const char *data_dir, const char *ini, const char *out_dir, const char *difficulty, uint64_t seed, char *err,
                 size_t errlen);
int popgen_campaign(const char *data_dir, const char *ini, const char *out_dir, uint64_t seed, int minutes, char *err,
                    size_t errlen);

#endif /* POPGEN_H */

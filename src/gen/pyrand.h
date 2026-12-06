/* Python's random.Random, exactly: the Mersenne Twister with CPython's seeding (an integer, or a string through
 * SHA-512) and the methods the level generator uses, so that a seed gives the level popmcp gives. */
#ifndef PYRAND_H
#define PYRAND_H

#include <stddef.h>
#include <stdint.h>

typedef struct pyrand {
    uint32_t mt[624];
    int index;
} pyrand;

/* random.Random(n) for a non-negative integer of up to 64 bits. */
void pyrand_seed_int(pyrand *r, uint64_t n);
/* random.Random(text): CPython's version-2 seeding of a str. */
void pyrand_seed_str(pyrand *r, const char *text);
/* popmcp's _rng(seed, label): the first 8 bytes of SHA-256("seed:label") as the integer seed. */
void pyrand_seed_label(pyrand *r, uint64_t seed, const char *label);

double pyrand_random(pyrand *r);                 /* random() */
uint32_t pyrand_below(pyrand *r, uint32_t n);    /* _randbelow(n), n >= 1 */
int pyrand_randint(pyrand *r, int a, int b);     /* randint(a, b) */
int pyrand_randrange(pyrand *r, int a, int b);   /* randrange(a, b) */
double pyrand_uniform(pyrand *r, double a, double b);
/* choices(range(n), weights)[0]: an index by cumulative weights. */
int pyrand_choices(pyrand *r, const double *weights, int n);
/* shuffle(x) of n items of `size` bytes. */
void pyrand_shuffle(pyrand *r, void *items, int n, size_t size);
/* sample(population, k) for small populations (the pool method): k items of `size` bytes into out. */
void pyrand_sample(pyrand *r, const void *items, int n, int k, size_t size, void *out);

/* Python's round(x, ndigits) and round(x) (half to even), as the generator rounds. */
double py_round(double x, int ndigits);
long py_round_int(double x);

void sha256_bytes(const void *data, size_t size, uint8_t digest[32]);
void sha512_bytes(const void *data, size_t size, uint8_t digest[64]);

#endif /* PYRAND_H */

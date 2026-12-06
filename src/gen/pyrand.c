/* Python's random.Random (pyrand.h), from CPython's _randommodule.c and random.py. */
#include "pyrand.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define N 624
#define M 397

static void init_genrand(pyrand *r, uint32_t s) {
    r->mt[0] = s;
    for (int i = 1; i < N; ++i) r->mt[i] = 1812433253u * (r->mt[i - 1] ^ (r->mt[i - 1] >> 30)) + (uint32_t)i;
    r->index = N;
}

static void init_by_array(pyrand *r, const uint32_t *key, size_t length) {
    init_genrand(r, 19650218u);
    size_t i = 1, j = 0, k = N > length ? N : length;
    for (; k; --k) {
        r->mt[i] = (r->mt[i] ^ ((r->mt[i - 1] ^ (r->mt[i - 1] >> 30)) * 1664525u)) + key[j] + (uint32_t)j;
        ++i;
        ++j;
        if (i >= N) { r->mt[0] = r->mt[N - 1]; i = 1; }
        if (j >= length) j = 0;
    }
    for (k = N - 1; k; --k) {
        r->mt[i] = (r->mt[i] ^ ((r->mt[i - 1] ^ (r->mt[i - 1] >> 30)) * 1566083941u)) - (uint32_t)i;
        ++i;
        if (i >= N) { r->mt[0] = r->mt[N - 1]; i = 1; }
    }
    r->mt[0] = 0x80000000u;
    r->index = N;
}

static uint32_t genrand(pyrand *r) {
    static const uint32_t MAG[2] = {0u, 0x9908b0dfu};
    if (r->index >= N) {
        int kk;
        uint32_t y;
        for (kk = 0; kk < N - M; ++kk) {
            y = (r->mt[kk] & 0x80000000u) | (r->mt[kk + 1] & 0x7fffffffu);
            r->mt[kk] = r->mt[kk + M] ^ (y >> 1) ^ MAG[y & 1u];
        }
        for (; kk < N - 1; ++kk) {
            y = (r->mt[kk] & 0x80000000u) | (r->mt[kk + 1] & 0x7fffffffu);
            r->mt[kk] = r->mt[kk + (M - N)] ^ (y >> 1) ^ MAG[y & 1u];
        }
        y = (r->mt[N - 1] & 0x80000000u) | (r->mt[0] & 0x7fffffffu);
        r->mt[N - 1] = r->mt[M - 1] ^ (y >> 1) ^ MAG[y & 1u];
        r->index = 0;
    }
    uint32_t y = r->mt[r->index++];
    y ^= y >> 11;
    y ^= (y << 7) & 0x9d2c5680u;
    y ^= (y << 15) & 0xefc60000u;
    y ^= y >> 18;
    return y;
}

void pyrand_seed_int(pyrand *r, uint64_t n) {
    uint32_t key[2] = {(uint32_t)n, (uint32_t)(n >> 32)};
    init_by_array(r, key, key[1] ? 2 : 1);
}

/* An integer given as big-endian bytes, as Python's int.from_bytes(..., "big") seeds with it. */
static void seed_bytes(pyrand *r, const uint8_t *b, size_t n) {
    while (n > 1 && !b[0]) { ++b; --n; }
    const size_t words = n ? (n + 3) / 4 : 1;
    uint32_t *key = calloc(words, sizeof *key);
    if (!key) { init_genrand(r, 0); return; }
    for (size_t i = 0; i < n; ++i) {
        const size_t from_low = n - 1 - i;
        key[from_low / 4] |= (uint32_t)b[i] << (8 * (from_low % 4));
    }
    size_t used = words;
    while (used > 1 && !key[used - 1]) --used;
    init_by_array(r, key, used);
    free(key);
}

void pyrand_seed_str(pyrand *r, const char *text) {
    const size_t n = strlen(text);
    uint8_t *buf = malloc(n + 64);
    if (!buf) { init_genrand(r, 0); return; }
    memcpy(buf, text, n);
    sha512_bytes(text, n, buf + n);
    seed_bytes(r, buf, n + 64);
    free(buf);
}

void pyrand_seed_label(pyrand *r, uint64_t seed, const char *label) {
    char text[256];
    snprintf(text, sizeof text, "%llu:%s", (unsigned long long)seed, label);
    uint8_t digest[32];
    sha256_bytes(text, strlen(text), digest);
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) v = v << 8 | digest[i];
    pyrand_seed_int(r, v);
}

double pyrand_random(pyrand *r) {
    const uint32_t a = genrand(r) >> 5, b = genrand(r) >> 6;
    return (a * 67108864.0 + b) * (1.0 / 9007199254740992.0);
}

uint32_t pyrand_below(pyrand *r, uint32_t n) {
    if (!n) return 0;
    int k = 0;
    for (uint32_t v = n; v; v >>= 1) ++k;
    uint32_t v;
    do v = genrand(r) >> (32 - k); while (v >= n);
    return v;
}

int pyrand_randrange(pyrand *r, int a, int b) { return a + (int)pyrand_below(r, (uint32_t)(b - a)); }
int pyrand_randint(pyrand *r, int a, int b) { return pyrand_randrange(r, a, b + 1); }
double pyrand_uniform(pyrand *r, double a, double b) { return a + (b - a) * pyrand_random(r); }

int pyrand_choices(pyrand *r, const double *weights, int n) {
    double cum[64];
    double total = 0.0;
    for (int i = 0; i < n && i < 64; ++i) cum[i] = total += weights[i];
    const double x = pyrand_random(r) * (total + 0.0);
    int lo = 0, hi = n - 1;                      /* bisect_right(cum, x, 0, n - 1) */
    while (lo < hi) {
        const int mid = (lo + hi) / 2;
        if (x < cum[mid]) hi = mid;
        else lo = mid + 1;
    }
    return lo;
}

void pyrand_shuffle(pyrand *r, void *items, int n, size_t size) {
    unsigned char tmp[64], *p = items;
    for (int i = n - 1; i >= 1; --i) {
        const int j = (int)pyrand_below(r, (uint32_t)i + 1);
        if (i == j) continue;
        memcpy(tmp, p + (size_t)i * size, size);
        memcpy(p + (size_t)i * size, p + (size_t)j * size, size);
        memcpy(p + (size_t)j * size, tmp, size);
    }
}

void pyrand_sample(pyrand *r, const void *items, int n, int k, size_t size, void *out) {
    unsigned char pool[64 * 16];
    const unsigned char *src = items;
    unsigned char *dst = out;
    memcpy(pool, src, (size_t)n * size);
    for (int i = 0; i < k; ++i) {
        const int j = (int)pyrand_below(r, (uint32_t)(n - i));
        memcpy(dst + (size_t)i * size, pool + (size_t)j * size, size);
        memcpy(pool + (size_t)j * size, pool + (size_t)(n - i - 1) * size, size);
    }
}

double py_round(double x, int ndigits) {
    char text[64];
    snprintf(text, sizeof text, "%.*f", ndigits, x);
    return strtod(text, NULL);
}

long py_round_int(double x) { return (long)rint(x); }

/* --- SHA-256 and SHA-512 ------------------------------------------------------------------------------------------ */

#define ROR32(x, n) (((x) >> (n)) | ((x) << (32 - (n))))
#define ROR64(x, n) (((x) >> (n)) | ((x) << (64 - (n))))

void sha256_bytes(const void *data, size_t size, uint8_t digest[32]) {
    static const uint32_t K[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98,
        0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786,
        0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8,
        0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
        0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819,
        0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a,
        0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7,
        0xc67178f2};
    uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    const uint8_t *p = data;
    const size_t total = ((size + 9 + 63) / 64) * 64;
    for (size_t off = 0; off < total; off += 64) {
        uint8_t block[64];
        for (int i = 0; i < 64; ++i) {
            const size_t at = off + (size_t)i;
            block[i] = at < size ? p[at] : at == size ? 0x80 : 0;
        }
        if (off + 64 == total)
            for (int i = 0; i < 8; ++i) block[63 - i] = (uint8_t)(((uint64_t)size * 8) >> (8 * i));
        uint32_t w[64];
        for (int i = 0; i < 16; ++i)
            w[i] = (uint32_t)block[i * 4] << 24 | (uint32_t)block[i * 4 + 1] << 16 | (uint32_t)block[i * 4 + 2] << 8 | block[i * 4 + 3];
        for (int i = 16; i < 64; ++i) {
            const uint32_t s0 = ROR32(w[i - 15], 7) ^ ROR32(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const uint32_t s1 = ROR32(w[i - 2], 17) ^ ROR32(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i) {
            const uint32_t t1 = hh + (ROR32(e, 6) ^ ROR32(e, 11) ^ ROR32(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
            const uint32_t t2 = (ROR32(a, 2) ^ ROR32(a, 13) ^ ROR32(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
            hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }
    for (int i = 0; i < 8; ++i)
        for (int j = 0; j < 4; ++j) digest[i * 4 + j] = (uint8_t)(h[i] >> (24 - 8 * j));
}

void sha512_bytes(const void *data, size_t size, uint8_t digest[64]) {
    static const uint64_t K[80] = {
        0x428a2f98d728ae22ull, 0x7137449123ef65cdull, 0xb5c0fbcfec4d3b2full, 0xe9b5dba58189dbbcull, 0x3956c25bf348b538ull,
        0x59f111f1b605d019ull, 0x923f82a4af194f9bull, 0xab1c5ed5da6d8118ull, 0xd807aa98a3030242ull, 0x12835b0145706fbeull,
        0x243185be4ee4b28cull, 0x550c7dc3d5ffb4e2ull, 0x72be5d74f27b896full, 0x80deb1fe3b1696b1ull, 0x9bdc06a725c71235ull,
        0xc19bf174cf692694ull, 0xe49b69c19ef14ad2ull, 0xefbe4786384f25e3ull, 0x0fc19dc68b8cd5b5ull, 0x240ca1cc77ac9c65ull,
        0x2de92c6f592b0275ull, 0x4a7484aa6ea6e483ull, 0x5cb0a9dcbd41fbd4ull, 0x76f988da831153b5ull, 0x983e5152ee66dfabull,
        0xa831c66d2db43210ull, 0xb00327c898fb213full, 0xbf597fc7beef0ee4ull, 0xc6e00bf33da88fc2ull, 0xd5a79147930aa725ull,
        0x06ca6351e003826full, 0x142929670a0e6e70ull, 0x27b70a8546d22ffcull, 0x2e1b21385c26c926ull, 0x4d2c6dfc5ac42aedull,
        0x53380d139d95b3dfull, 0x650a73548baf63deull, 0x766a0abb3c77b2a8ull, 0x81c2c92e47edaee6ull, 0x92722c851482353bull,
        0xa2bfe8a14cf10364ull, 0xa81a664bbc423001ull, 0xc24b8b70d0f89791ull, 0xc76c51a30654be30ull, 0xd192e819d6ef5218ull,
        0xd69906245565a910ull, 0xf40e35855771202aull, 0x106aa07032bbd1b8ull, 0x19a4c116b8d2d0c8ull, 0x1e376c085141ab53ull,
        0x2748774cdf8eeb99ull, 0x34b0bcb5e19b48a8ull, 0x391c0cb3c5c95a63ull, 0x4ed8aa4ae3418acbull, 0x5b9cca4f7763e373ull,
        0x682e6ff3d6b2b8a3ull, 0x748f82ee5defb2fcull, 0x78a5636f43172f60ull, 0x84c87814a1f0ab72ull, 0x8cc702081a6439ecull,
        0x90befffa23631e28ull, 0xa4506cebde82bde9ull, 0xbef9a3f7b2c67915ull, 0xc67178f2e372532bull, 0xca273eceea26619cull,
        0xd186b8c721c0c207ull, 0xeada7dd6cde0eb1eull, 0xf57d4f7fee6ed178ull, 0x06f067aa72176fbaull, 0x0a637dc5a2c898a6ull,
        0x113f9804bef90daeull, 0x1b710b35131c471bull, 0x28db77f523047d84ull, 0x32caab7b40c72493ull, 0x3c9ebe0a15c9bebcull,
        0x431d67c49c100d4cull, 0x4cc5d4becb3e42b6ull, 0x597f299cfc657e2aull, 0x5fcb6fab3ad6faecull, 0x6c44198c4a475817ull};
    uint64_t h[8] = {0x6a09e667f3bcc908ull, 0xbb67ae8584caa73bull, 0x3c6ef372fe94f82bull, 0xa54ff53a5f1d36f1ull,
                     0x510e527fade682d1ull, 0x9b05688c2b3e6c1full, 0x1f83d9abfb41bd6bull, 0x5be0cd19137e2179ull};
    const uint8_t *p = data;
    const size_t total = ((size + 17 + 127) / 128) * 128;
    for (size_t off = 0; off < total; off += 128) {
        uint8_t block[128];
        for (int i = 0; i < 128; ++i) {
            const size_t at = off + (size_t)i;
            block[i] = at < size ? p[at] : at == size ? 0x80 : 0;
        }
        if (off + 128 == total)
            for (int i = 0; i < 8; ++i) block[127 - i] = (uint8_t)(((uint64_t)size * 8) >> (8 * i));
        uint64_t w[80];
        for (int i = 0; i < 16; ++i) {
            w[i] = 0;
            for (int j = 0; j < 8; ++j) w[i] = w[i] << 8 | block[i * 8 + j];
        }
        for (int i = 16; i < 80; ++i) {
            const uint64_t s0 = ROR64(w[i - 15], 1) ^ ROR64(w[i - 15], 8) ^ (w[i - 15] >> 7);
            const uint64_t s1 = ROR64(w[i - 2], 19) ^ ROR64(w[i - 2], 61) ^ (w[i - 2] >> 6);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint64_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 80; ++i) {
            const uint64_t t1 = hh + (ROR64(e, 14) ^ ROR64(e, 18) ^ ROR64(e, 41)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
            const uint64_t t2 = (ROR64(a, 28) ^ ROR64(a, 34) ^ ROR64(a, 39)) + ((a & b) ^ (a & c) ^ (b & c));
            hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }
    for (int i = 0; i < 8; ++i)
        for (int j = 0; j < 8; ++j) digest[i * 8 + j] = (uint8_t)(h[i] >> (56 - 8 * j));
}

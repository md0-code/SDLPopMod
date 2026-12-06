#ifndef GENERATED_SETS_H
#define GENERATED_SETS_H

#include <stddef.h>

#define GENERATED_LEVEL "generated-level"
#define GENERATED_CAMPAIGN "generated-campaign"

int generated_set_exists(const char *root, const char *id);
int generate_set(const char *root, const char *id, const char *difficulty, char *error, size_t capacity);

#endif

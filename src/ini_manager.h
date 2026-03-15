#ifndef SDLPOPMOD_INI_MANAGER_H
#define SDLPOPMOD_INI_MANAGER_H

typedef struct IniDoc IniDoc;

IniDoc *ini_load(const char *path);
IniDoc *ini_create(void);
const char *ini_get(IniDoc *doc, const char *section, const char *key);
void ini_set(IniDoc *doc, const char *section, const char *key, const char *value);
int ini_save(IniDoc *doc, const char *path);
void ini_free(IniDoc *doc);

#endif

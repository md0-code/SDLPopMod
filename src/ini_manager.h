#ifndef SDLPOPMOD_INI_MANAGER_H
#define SDLPOPMOD_INI_MANAGER_H

typedef struct IniDoc IniDoc;

IniDoc *spm_ini_load(const char *path);
IniDoc *spm_ini_create(void);
const char *spm_ini_get(IniDoc *doc, const char *section, const char *key);
void spm_ini_set(IniDoc *doc, const char *section, const char *key, const char *value);
int spm_ini_save(IniDoc *doc, const char *path);
void spm_ini_free(IniDoc *doc);

#endif

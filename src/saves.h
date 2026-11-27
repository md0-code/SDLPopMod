#ifndef SDLPOPMOD_SAVES_H
#define SDLPOPMOD_SAVES_H

void saves_close(void);
int saves_init(const char *data_dir, const char *ini_path);
int saves_backup_original(void);
int saves_swap_in(const char *mod_id);
int saves_swap_out(const char *mod_id);
int saves_restore_original(void);

#endif

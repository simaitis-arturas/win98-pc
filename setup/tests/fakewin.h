/* fakewin.h - the test's side of the registry and files kept by fakewin.c */
#ifndef FAKEWIN_H
#define FAKEWIN_H

void fake_reset(void);                                  /* an empty registry, no files */
/* the registry (paths under HKEY_LOCAL_MACHINE) */
void fake_reg_set(const char *key, const char *name, const char *value);    /* makes the key */
void fake_reg_key(const char *key);
int fake_reg_has(const char *key);
const char *fake_reg_get(const char *key, const char *name);    /* "" when it is not there */
/* every key and value under a key, one per line, sorted: to compare two states */
void fake_reg_dump(const char *key, char *out, unsigned max);
/* the files */
void fake_file_put(const char *path, const char *data, unsigned size);
int fake_file_has(const char *path);
const char *fake_file_text(const char *path, unsigned *size);   /* 0 when it is not there */
void fake_file_lock(const char *path, int locked);      /* in use: cannot be written or deleted */
int fake_file_count(const char *dir);                   /* files in a folder */
/* calls made on a key that was deleted meanwhile */
extern int fake_stale_handle_uses;
/* INF sections run with Windows' own installer (run_inf_section) */
extern int fake_processes;

#endif

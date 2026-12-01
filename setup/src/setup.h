/* setup.h - what the parts of VAIOSETUP.EXE share: vaiosetup.c (the wizard
 * and the programs), wifi.c (the Wi-Fi card's IRQ) and bt.c (Bluetooth driver). */
#ifndef SETUP_H
#define SETUP_H
#include <windows.h>

/* the files of the release (Programs\, Drivers\): payload() reads them.
 * 201-225 are in drvinst.h */
/* the version, from the VERSION file (setup/build.sh passes it) */
#ifndef VERSION
#define VERSION "0.0"
#endif

#define RES_README   102
#define RES_CAMERA   105
#define RES_LAPMGR   106
#define RES_W98CPU   107
#define RES_FNKEYS   108
#define RES_FNHOOK   109
#define RES_W98KEYS  110
#define RES_W98WIFI  303
#define RES_NETTRAY  304
#define RES_W98BT    305
#define RES_W98BT_INF 306
#define RES_BTTRAY   307

extern int need_reboot;             /* something only takes effect after a restart */

/* small helpers (vaiosetup.c) */
void cat(char *dst, const char *s);
void addreport(const char *fmt, const char *a, const char *b);     /* a line for Setup Complete */
int has_text_ci(const char *hay, const char *needle);
void path_join(char *out, const char *dir, const char *name);
int file_exists(const char *p);
void make_dirs(const char *path);
int reg_get(HKEY root, const char *key, const char *name, char *out, DWORD size);
void reg_set(HKEY root, const char *key, const char *name, const char *val);
void reg_delete_tree(HKEY root, const char *key);
void wininit_add(const char *dest, const char *src);    /* rename / delete at the next restart */
void default_folder(char *out);                         /* C:\Program Files\VAIO98 */

/* files */
const BYTE *payload(int id, DWORD *size);
int same_content(const char *path, const BYTE *data, DWORD size);
int write_file(const char *path, const BYTE *data, DWORD size);
enum { IF_FAILED, IF_SAME, IF_NEW, IF_UPDATED, IF_AT_RESTART };
int install_file(int id, const char *dir, const char *name, const char *what);
void remove_file(const char *path);                     /* now, or at the restart if in use */

/* the Setup Status page */
void progress_bytes(DWORD n);
void progress_file(const char *path);
void progress_step(const char *text);

/* wifi.c: frees the Wi-Fi card's IRQ; bt.c: the Bluetooth radio's driver */
void wifi_free_irq(void);
void bt_install(void);

#endif

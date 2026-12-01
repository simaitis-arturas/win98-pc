/* drvinst.h - carries out the driver plan (drvplan.h) on Windows 98 */
#ifndef DRVINST_H
#define DRVINST_H
#include <windows.h>
#include "drvplan.h"

/* the release's files these drivers are made of (the program linking this
 * module provides payload()) */
#define RES_SYSNUL_INF  201
#define RES_VAIOLCD_INF 202
#define RES_RICOHSD_MPD 203
#define RES_RICOHSD_INF 204
#define RES_W98CAM_SYS  205
#define RES_W98CAM_INF  206
#define RES_RICOHMS_MPD 207
#define RES_RICOHMS_INF 208
#define RES_W98ALC_SYS  209     /* the network cable port */
#define RES_W98ALC_INF  210
#define RES_HDA_SYS     211
#define RES_HDA_INF     212
#define RES_V9X_INF     213     /* Velocity9x: the INF, then the files it copies to SYSTEM */
#define RES_V9X_DISP    214
#define RES_V9X_MINI    215
#define RES_V9X_SETP    216
#define RES_V9X_HAL     217
#define RES_V9X_GL      218
#define RES_V9X_GLIDE2  219
#define RES_V9X_GLIDE3  220
#define RES_V9X_3DCIF   221
#define RES_V9X_TRACE   222
#define RES_V9X_UPD     223
#define RES_W98ATH_SYS  224     /* the Wi-Fi card */
#define RES_W98ATH_INF  225
const BYTE *payload(int id, DWORD *size);
void remove_file(const char *path);     /* now, or at the restart if in use (also the linking program's) */
/* copies a file of the release; one in use is swapped in at the restart. 0 = failed */
int install_file(int id, const char *dir, const char *name, const char *what);

/* writes every INF to INF\OTHER, so whatever Windows installs during a
 * hardware refresh is set up the current way (the card-reader .MPDs are put in
 * by VAIOSETUP's install_file, which can replace a file in use at restart).
 * The two network drivers' INFs only where they are there already: Windows
 * would take them for an adapter that is to keep another driver.
 * Ends with drivers_details() */
void fixes_refresh_files(void);

/* the provider and, for USB devices, the hardware version Device Manager
 * shows for the devices our own drivers run. Also after the installs. */
void drivers_details(void);

/* installs one planned driver; writes a one-line result ("installed", or why not) */
int fix_apply(const struct fix *f, const struct scan_result *r, char *result, int len);
/* after the last one: removes bindings that point at network components that are gone */
void fixes_end(void);
/* a device (its key under Enum) removed as Device Manager's Remove does; a
 * network adapter with the protocols bound only to it */
void device_remove(const char *dev_key);

/* The driver records (HKLM\Software\VAIO98\Drivers\<id>): what an install
 * put on the computer, so an uninstall can take exactly that out again.
 * ids: SD, MemoryStick, Camera, Ethernet, Audio, Display, WiFi, Bluetooth, Panel,
 * Names, Touchpad, Letters. */
void fix_record(const struct fix *f, const struct scan_result *r, const char *version);
void driver_record(const char *id, const char *version, const char *dev_key);
/* The records say what is installed, and in which version: Setup's list
 * goes by them alone. 0 and "" without a record. */
int driver_version(const char *id, char *out, int size);
/* the same for a planned driver; a name, the touchpad's name and a drive
 * letter count for the device they were recorded for */
int fix_recorded(const struct fix *f, const struct scan_result *r, char *ver, int size);
/* records for the drivers of ours that are in use but have none: installs
 * made before Setup kept records, and devices Windows set up itself at a restart. The one
 * place where the devices are looked at to tell what is installed. */
void drivers_adopt(const struct scan_result *r, const char *version);
/* undoes every record: the devices are removed as Device Manager's Remove
 * does (Windows finds them again at the restart, without our drivers), the
 * files are deleted, AUTOEXEC.BAT's "net start" and the touchpad's name are
 * put back */
void drivers_uninstall(void);

#endif

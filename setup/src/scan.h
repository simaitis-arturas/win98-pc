/* scan.h - reads Device Manager's view of the computer from the registry */
#ifndef SCAN_H
#define SCAN_H
#include "report.h"

/* fills r (its arrays are static inside scan.c); returns the device count */
int scan_devices(struct scan_result *r);

/* what Device Manager's Refresh does: Windows looks for hardware again, so
 * removed devices come back (and get installed). Returns 1 when the request
 * was made (CFGMGR32.DLL), 0 when this Windows cannot be asked. */
int scan_refresh_hardware(void);

#endif

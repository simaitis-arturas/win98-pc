/* devinfo.h - what Setup knows about one device, and how it judges it.
 * No Win32 here: scan.c fills the fields, everything else is host-tested.
 * scan.c, devinfo.c and report.c came from DevScan (now in the win98-debug
 * repository) and are Setup's own since; the two copies are separate. */
#ifndef DEVINFO_H
#define DEVINFO_H

#define DEV_MAX 400

enum verdict {
    V_NO_DRIVER,        /* "Other devices": Windows has no driver for it */
    V_PROBLEM,          /* yellow "!" in Device Manager (Code N) */
    V_MISSING_FILE,     /* driver configured, a file it names is not on disk */
    V_DISABLED,
    V_GENERIC,          /* works, with a basic stand-in driver */
    V_UNNEEDED,         /* works, but probably not wanted on this computer */
    V_OK,
    V_ABSENT,           /* remembered by Windows, not present now */
    V_COUNT
};

struct dev {
    /* from HKEY_DYN_DATA\Config Manager\Enum (present devices only) */
    int present;
    int system;             /* SW\ (kernel streaming, created on demand) or HTREE\:
                             * Windows' own entries, never listed or removed */
    unsigned long problem, status;
    /* from HKLM\Enum\<key> */
    char key[200];          /* "PCI\VEN_8086&DEV_27DA&...\BUS_00&DEV_1F&FUNC_03" */
    char desc[128];         /* DeviceDesc */
    char cls[40];           /* Class ("Net", "Unknown", ...) */
    char cls_name[64];      /* the class as Device Manager shows it ("Network adapters") */
    int cls_hidden;         /* NoDisplayClass: Device Manager does not show it */
    char driver[64];        /* Driver: "Net\0001", relative to ...\Services\Class */
    char hwid[256];         /* HardwareID */
    char compat[160];       /* CompatibleIDs ("USB\CLASS_0E&SUBCLASS_01&PROT_00,...") */
    char mfg[64];
    unsigned long config_flags;
    /* from the driver (Class) key */
    int has_driver_key;
    char drv_desc[128], provider[64], date[32], inf[64];
    char devloader[32], vxds[128], ntmp[64], port[64];
    int port_is_mini;       /* port came from MiniPortDriver (an NT miniport .MPD) */
    /* file check: names of driver files not found on disk */
    char missing[128];
    char builtin[128];      /* VxDs not found as files: normally built into VMM32.VXD */
    char installed[200];    /* the driver files found: "RICOHSD.MPD 15828 bytes 11-23-2026" */
    char letters[120];      /* drive-letter values of a disk device, as stored (name=value ...) */
    char drvstat[400];      /* status values our drivers write (W98CAM.*), name=value ... */
    /* the judgement */
    int verdict;
    char reason[200];
    const char *known;      /* what this hardware is, for this VAIO, or 0 */
    const char *advice;     /* what to do about it, or 0 */
};

/* Device Manager's text for a problem number (CM_PROB_*): "Code 28: ..." */
const char *dev_problem_text(unsigned long code);
/* "PCI 8086:27DA", "USB 044E:3017", or "" ; out holds at least 20 bytes */
/* a USB Video Class camera W98CAM.SYS can drive: the name it gets ("VAIO
 * Built-in Camera" for the VAIO's own, "USB Video Camera" otherwise), else 0 */
const char *dev_camera_name(const struct dev *d);

void dev_bus_ids(const char *key, char *out);
const char *dev_vendor_name(const char *key);

/* fills verdict, reason, known, advice */
void dev_classify(struct dev *d);
const char *dev_verdict_name(int v);       /* "No driver", "Problem", ... */

/* a driver (Class) key that no device in HKLM\Enum points to */
struct orphan {
    char key[64];           /* "System\0012" */
    char desc[128];
    char matching[96];      /* MatchingDeviceId */
};

#endif

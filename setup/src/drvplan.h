/* drvplan.h - from the list of devices, the drivers this computer still
 * needs, and the ones it has (which can be installed again). No Win32 here
 * (host-tested); drvinst.c carries them out. */
#ifndef DRVPLAN_H
#define DRVPLAN_H
#include "report.h"

#define FIX_MAX 16

enum fix_kind {
    FX_NAME_ONLY,       /* a device that needs no driver: its proper name (SYSNUL98.INF) */
    FX_TOUCHPAD,        /* "Standard PS/2 Port Mouse" on this VAIO is its touchpad: named so */
    FX_PANEL,           /* Default Monitor -> the VAIO's LCD panel (VAIOLCD.INF) */
    FX_RICOH_SD,        /* RICOHSD.MPD for the SD card reader */
    FX_WEBCAM,          /* W98CAM.SYS for the camera */
    FX_RICOH_MS,        /* RICOHMS.MPD for the Memory Stick reader */
    FX_DRIVE_LETTER,    /* a fixed drive letter for a card reader's disk (M: Memory Stick, S: SD) */
    FX_ETH,             /* W98ALC.SYS for the network cable port (win98-net's open driver) */
    FX_AUDIO,           /* HD Audio controller: WDMHDA (HDA.SYS), a driver by Andrew Hoffman */
    FX_DISPLAY,         /* the graphics chip (GMA 950): Velocity9x, a driver by Michael Dale */
    FX_WIFI,            /* W98ATH.SYS for the Wi-Fi card (win98-net's open driver) */
    FX_BT_SETUP         /* the Bluetooth radio does not use W98BT.SYS (bt.c installs it) */
};

struct fix {
    int kind;
    int dev;                /* index in the scan's devs */
    char title[128];
    char detail[600];
    int installed;          /* in place and working: offered again, not ticked */
    int recommended;        /* ticked by default */
    int want;               /* ticked by the user */
};

/* the provider Device Manager shows for our own drivers (the INFs say the
 * same). The two network drivers come from the win98-net repository and say
 * "NET98" in their INFs: they keep that. */
#define PROVIDER "WIN98PC (unofficial)"
#define PROVIDER_NET "NET98"

/* The two network adapters, each with win98-net's open driver. */
struct net_adapter {
    int kind;                   /* FX_WIFI, FX_ETH */
    const char *ids;            /* as dev_bus_ids gives them: "PCI 168C:002B" */
    const char *pci;            /* how its keys under Enum\PCI begin: "VEN_168C&DEV_002B" */
    const char *what;           /* "wireless card" */
    const char *sys, *inf;      /* the driver in SYSTEM and its INF in INF\OTHER */
};
#define NET_ADAPTERS 2
const struct net_adapter *net_adapter(int i);               /* 0 .. NET_ADAPTERS - 1 */
const struct net_adapter *net_adapter_of(const struct dev *d);  /* by the device's ids, or 0 */
const struct net_adapter *net_adapter_kind(int kind);       /* or 0 */

/* the driver an adapter has, by the file its driver key names (DeviceVxDs) */
enum { NET_NO_DRIVER,           /* none: "Other devices", Code 28 */
       NET_OPEN,                /* a->sys */
       NET_FOREIGN };           /* somebody else's */
int net_driver(const struct net_adapter *a, const struct dev *d);
/* the adapter runs the open driver and works: an install replaces the file
 * and the INF and leaves the device alone. Anything else is removed, as
 * Device Manager's Remove does, for Windows to set up again. */
int net_keep(const struct net_adapter *a, const struct dev *d);

/* What a file in INF\OTHER is to an adapter, by its name and its text. Have
 * Disk saves an INF there as "<provider><name>" ("NET98W98ATH.INF"), so a
 * name counts by its end; an INF under any other name counts by the driver
 * file it sets (its DeviceVxDs line) for this adapter's id. */
enum { INF_OTHER,               /* nothing to do with the adapter's drivers of ours */
       INF_OURS,                /* a->inf itself */
       INF_COPY };              /* another copy of the open driver's INF */
int net_inf_role(const struct net_adapter *a, const char *name, const char *text, unsigned len);

/* An INF as it goes to INF\OTHER: without its CopyFiles lines (the file is in
 * SYSTEM already, so Windows does not ask for a disk), and with the adapter's
 * model line repeated for each full device id in exact (nexact of them,
 * "PCI\VEN_168C&DEV_002B&SUBSYS_E034105B&REV_01"). Windows takes the INF
 * with the most exact id, and the driver's own INF only names the short one.
 * Returns the length written, 0 when out is too small. */
unsigned net_inf_prepare(const struct net_adapter *a, const char *in, unsigned len, char *out, unsigned max,
                         const char *const *exact, int nexact);

/* a USB device's release number as Device Manager's "Hardware version":
 * "2.27" from "USB\VID_044E&PID_3017&REV_0227,...". 0 when hwid has none. */
int usb_revision(const char *hwid, char *out);

/* the devices that need no driver: their proper names (as in SYSNUL98.INF) */
const char *fix_null_name(const char *ids);     /* ids as from dev_bus_ids, or 0 */
/* ids is a graphics chip's second PCI function (GMA 950, GMA 3150): named
 * only, and the monitor entry Windows hung on it is removed */
int fix_second_head(const char *ids);
/* the drive letter a card reader's disk should have ('M', 'S'), or 0 */
char fix_reader_letter(const struct dev *d);

/* Which computer this is, by the PCI subsystem id its own devices carry.
 * Drivers are chosen by the devices found, on any computer; the machine
 * decides only what belongs to one model: its LCD panel, its touchpad's
 * name, and the programs that hold a laptop's own numbers (FnKeys and Laptop
 * Manager: embedded controller, backlight, battery). */
enum { MACHINE_OTHER, MACHINE_VAIO_VPCW11, MACHINE_SAMSUNG_N450 };
struct machine {
    int id;
    const char *subsys;         /* in its devices' keys: "SUBSYS_9064104D" */
    const char *name;           /* "Sony VAIO VPCW11S1E" */
    int laptop_tools;           /* FnKeys and Laptop Manager know this model */
};
const struct machine *machine_of(const struct scan_result *r);  /* never 0 */

int plan_fixes(const struct scan_result *r, struct fix *out, int max);

#endif

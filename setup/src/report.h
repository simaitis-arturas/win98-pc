/* report.h - DEVSCAN.TXT, the scan written out as text (host-tested) */
#ifndef REPORT_H
#define REPORT_H
#include "devinfo.h"

typedef void (*report_out)(void *ctx, const char *text);

struct scan_result {
    struct dev *devs;
    int count;
    struct orphan *orphans;
    int orphan_count;
    char header[200];       /* "date, Windows version" line */
    char notes[4096];       /* boot log / IOS.LOG lines about drivers, or "" */
    char fs[1024];          /* HKLM\System\CurrentControlSet\Control\FileSystem values, or "" */
    char power[3072];       /* how Windows manages power: ACPI, APM or neither; the sleep states it offers */
    char cam[24576];       /* what Windows has for WDM cameras (Kernel Streaming, VfW mapper) */
    int ks_missing;         /* Windows' KS.Registration is not (fully) there: KsProxy */
    int kscap_missing;      /* KSCAPTUR.Registration is not there: the VfW mapper (VFWWDM) */
    int safe_mode;          /* Windows runs in Safe Mode: few devices are started, so Setup does not run */
};

/* counts per verdict among the devices Device Manager shows */
void report_counts(const struct scan_result *r, int counts[V_COUNT], int *shown, int *hidden);
/* indexes of r->devs in report order: worst first, then class, then name */
void report_order(const struct scan_result *r, int *order);
void report_write(const struct scan_result *r, report_out out, void *ctx);
/* one device, as in the report (used for the details box too) */
void report_device(const struct dev *d, report_out out, void *ctx);

#endif

/* report.c - see report.h */
#ifdef _WIN32
#include <windows.h>
#define FMT wsprintfA
#else
#include <stdio.h>
#define FMT sprintf
#endif
#include "report.h"

static int upper(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }

static int cmp_ci(const char *a, const char *b)
{
    for (; *a && upper(*a) == upper(*b); a++, b++)
        ;
    return upper(*a) - upper(*b);
}

static int slen(const char *s)
{
    int n = 0;
    while (s[n])
        n++;
    return n;
}

static const char *class_of(const struct dev *d)
{
    if (d->verdict == V_NO_DRIVER)
        return "Other devices";
    return d->cls_name[0] ? d->cls_name : d->cls[0] ? d->cls : "(no class)";
}

static const char *name_of(const struct dev *d)
{
    return d->desc[0] ? d->desc : d->drv_desc[0] ? d->drv_desc : d->key;
}

/* hidden system entries that work are left out of lists and counts */
static int quiet(const struct dev *d)
{
    return d->system || (d->present && d->cls_hidden && d->verdict == V_OK);
}

void report_counts(const struct scan_result *r, int counts[V_COUNT], int *shown, int *hidden)
{
    int i;
    for (i = 0; i < V_COUNT; i++)
        counts[i] = 0;
    *shown = *hidden = 0;
    for (i = 0; i < r->count; i++) {
        const struct dev *d = &r->devs[i];
        if (quiet(d)) {
            (*hidden)++;
            continue;
        }
        counts[d->verdict]++;
        if (d->present)
            (*shown)++;
    }
}

static int before(const struct dev *a, const struct dev *b)
{
    int c;
    if (a->verdict != b->verdict)
        return a->verdict < b->verdict;
    c = cmp_ci(class_of(a), class_of(b));
    if (c)
        return c < 0;
    return cmp_ci(name_of(a), name_of(b)) < 0;
}

void report_order(const struct scan_result *r, int *order)
{
    int i, j;
    for (i = 0; i < r->count; i++) {
        for (j = i; j > 0 && before(&r->devs[i], &r->devs[order[j - 1]]); j--)
            order[j] = order[j - 1];
        order[j] = i;
    }
}

static void line(report_out out, void *ctx, const char *s)
{
    out(ctx, s);
    out(ctx, "\r\n");
}

static void detail(report_out out, void *ctx, const char *label, const char *value)
{
    char b[800];
    if (!value || !value[0])
        return;
    FMT(b, "    %-12s %s", label, value);
    line(out, ctx, b);
}

void report_device(const struct dev *d, report_out out, void *ctx)
{
    char b[800], ids[20];
    const char *vendor = dev_vendor_name(d->key);
    FMT(b, "[%s] %s", dev_verdict_name(d->verdict), name_of(d));
    line(out, ctx, b);
    detail(out, ctx, "Class:", class_of(d));
    dev_bus_ids(d->key, ids);
    if (ids[0]) {
        if (vendor)
            FMT(b, "%s (%s)", ids, vendor);
        else
            FMT(b, "%s", ids);
        detail(out, ctx, "Hardware:", b);
    }
    detail(out, ctx, "Why:", d->reason);
    detail(out, ctx, "This is:", d->known);
    detail(out, ctx, "What to do:", d->advice);
    if (d->has_driver_key) {
        FMT(b, "%s - %s%s%s", d->drv_desc[0] ? d->drv_desc : "?", d->provider[0] ? d->provider : "?",
            d->date[0] ? ", " : "", d->date);
        detail(out, ctx, "Driver:", b);
        b[0] = 0;
        if (d->ntmp[0])
            FMT(b + slen(b), "%s ", d->ntmp);
        if (d->port[0])
            FMT(b + slen(b), "%s ", d->port);
        if (d->vxds[0])
            FMT(b + slen(b), "%s ", d->vxds);
        if (d->inf[0])
            FMT(b + slen(b), "(INF %s)", d->inf);
        detail(out, ctx, "Files:", b);
        detail(out, ctx, "Installed:", d->installed);
        detail(out, ctx, "Not found:", d->missing);
    }
    detail(out, ctx, "Drive letter:", d->letters);
    detail(out, ctx, "Driver status:", d->drvstat);
    FMT(b, "Enum\\%s", d->key);
    detail(out, ctx, "Registry:", b);
    line(out, ctx, "");
}

void report_write(const struct scan_result *r, report_out out, void *ctx)
{
    static int order[DEV_MAX];
    int counts[V_COUNT], shown, hidden, i, v, attention;
    char b[600];
    const char *last_class = "";

    report_counts(r, counts, &shown, &hidden);
    report_order(r, order);
    attention = counts[V_NO_DRIVER] + counts[V_PROBLEM] + counts[V_MISSING_FILE];

    line(out, ctx, "DEVSCAN - Device Manager scan");
    line(out, ctx, r->header);
    line(out, ctx, "");
    line(out, ctx, "SUMMARY");
    FMT(b, "  %d devices in Device Manager: %d working, %d need a driver or have a problem.",
        shown, counts[V_OK] + counts[V_GENERIC] + counts[V_UNNEEDED], attention);
    line(out, ctx, b);
    for (v = 0; v < V_COUNT; v++) {
        if (v == V_OK || !counts[v])
            continue;
        FMT(b, "    %-14s %d", dev_verdict_name(v), counts[v]);
        line(out, ctx, b);
    }
    FMT(b, "  Also: %d hidden system entries, %d unused driver entries.", hidden, r->orphan_count);
    line(out, ctx, b);
    line(out, ctx, "");

    for (v = 0; v < V_COUNT; v++) {
        static const char *titles[V_COUNT] = {
            "NO DRIVER (Other devices)", "PROBLEMS", "MISSING DRIVER FILES", "DISABLED",
            "WORKING WITH A BASIC DRIVER", "PROBABLY NOT NEEDED", "WORKING",
            "REMEMBERED BUT NOT PRESENT (Device Manager does not show these)" };
        if (!counts[v])
            continue;
        line(out, ctx, "==============================================================================");
        line(out, ctx, titles[v]);
        line(out, ctx, "==============================================================================");
        if (v == V_OK) {
            /* the working devices as a compact list, by class */
            for (i = 0; i < r->count; i++) {
                const struct dev *d = &r->devs[order[i]];
                char ids[20];
                if (d->verdict != V_OK || quiet(d))
                    continue;
                if (cmp_ci(last_class, class_of(d)) != 0) {
                    last_class = class_of(d);
                    line(out, ctx, last_class);
                }
                dev_bus_ids(d->key, ids);
                FMT(b, "    %s%s%s%s", name_of(d), ids[0] ? "  [" : "", ids, ids[0] ? "]" : "");
                line(out, ctx, b);
                if (d->letters[0]) {
                    FMT(b, "        drive letters: %s", d->letters);
                    line(out, ctx, b);
                }
                b[0] = 0;
                if (d->ntmp[0])
                    FMT(b + slen(b), "%s ", d->ntmp);
                if (d->port[0])
                    FMT(b + slen(b), "%s ", d->port);
                if (d->vxds[0])
                    FMT(b + slen(b), "%s ", d->vxds);
                if (b[0] || d->provider[0]) {
                    char t[800];
                    FMT(t, "        %s%s%s%s", b, d->provider[0] ? "- " : "", d->provider,
                        d->date[0] ? ", " : "");
                    FMT(t + slen(t), "%s", d->date);
                    line(out, ctx, t);
                }
            }
            line(out, ctx, "");
            continue;
        }
        for (i = 0; i < r->count; i++) {
            const struct dev *d = &r->devs[order[i]];
            if (d->verdict == v && !quiet(d))
                report_device(d, out, ctx);
        }
    }

    if (r->orphan_count) {
        line(out, ctx, "==============================================================================");
        line(out, ctx, "UNUSED DRIVER ENTRIES (settings of drivers no device uses any more)");
        line(out, ctx, "==============================================================================");
        for (i = 0; i < r->orphan_count; i++) {
            FMT(b, "  Class\\%-16s %s%s%s%s", r->orphans[i].key, r->orphans[i].desc,
                r->orphans[i].matching[0] ? "  (" : "", r->orphans[i].matching,
                r->orphans[i].matching[0] ? ")" : "");
            line(out, ctx, b);
        }
        line(out, ctx, "");
    }
    if (r->notes[0]) {
        line(out, ctx, "==============================================================================");
        line(out, ctx, "BOOT LOG AND IOS.LOG (what Windows said while loading drivers)");
        line(out, ctx, "==============================================================================");
        out(ctx, r->notes);
        line(out, ctx, "");
    }
    if (r->cam[0]) {
        line(out, ctx, "==============================================================================");
        line(out, ctx, "CAMERA SUPPORT (Kernel Streaming and Video for Windows files Windows has)");
        line(out, ctx, "==============================================================================");
        out(ctx, r->cam);
        line(out, ctx, "");
    }
    if (r->fs[0]) {
        line(out, ctx, "==============================================================================");
        line(out, ctx, "FILE SYSTEM SETTINGS (Control Panel > System > Performance > File System)");
        line(out, ctx, "==============================================================================");
        out(ctx, r->fs);
        line(out, ctx, "");
    }
    if (r->power[0]) {
        line(out, ctx, "==============================================================================");
        line(out, ctx, "POWER MANAGEMENT (ACPI or APM, and what Windows can do with it)");
        line(out, ctx, "==============================================================================");
        out(ctx, r->power);
        line(out, ctx, "");
    }
    line(out, ctx, "End of report.");
}

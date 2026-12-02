/* drvplan.c - see drvplan.h */
#ifdef _WIN32
#include <windows.h>
#define FMT wsprintfA
#else
#include <stdio.h>
#define FMT sprintf
#endif
#include "drvplan.h"

static int upper(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }

static int has_ci(const char *hay, const char *needle)
{
    int i, j;
    for (i = 0; hay[i]; i++) {
        for (j = 0; needle[j] && hay[i + j] && upper(hay[i + j]) == upper(needle[j]); j++)
            ;
        if (!needle[j])
            return 1;
    }
    return 0;
}

static int eq_ci(const char *a, const char *b)
{
    for (; *a && upper(*a) == upper(*b); a++, b++)
        ;
    return *a == 0 && *b == 0;
}

int usb_revision(const char *hwid, char *out)
{
    int i, k, o = 0;
    out[0] = 0;
    for (i = 0; hwid[i]; i++) {
        const char *p = hwid + i;
        if (upper(p[0]) != 'U' || upper(p[1]) != 'S' || upper(p[2]) != 'B' || p[3] != '\\')
            continue;
        for (; *p && *p != ','; p++) {
            if (p[0] != '&' || upper(p[1]) != 'R' || upper(p[2]) != 'E' || upper(p[3]) != 'V' || p[4] != '_')
                continue;
            p += 5;
            for (k = 0; k < 4; k++) {
                int c = upper(p[k]);
                if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F')))
                    return 0;
            }
            if (p[0] != '0')
                out[o++] = p[0];
            out[o++] = p[1];
            out[o++] = '.';
            out[o++] = p[2];
            out[o++] = p[3];
            out[o] = 0;
            return 1;
        }
    }
    return 0;
}

static const struct { const char *ids, *name; } null_devices[] = {
    { "PCI 8086:27DA", "Intel(R) 82801G (ICH7 Family) SMBus Controller - 27DA" },
    { "PCI 8086:27A6", "Intel(R) GMA 950 secondary display function" },
    { "PCI 8086:A012", "Intel(R) GMA 3150 secondary display function" },
    { "PCI 14E4:1615", "Broadcom Crystal HD Video Decoder (no Windows 98 driver)" },
};

/* the graphics chips Velocity9x is installed for, and each one's second PCI
 * function (which needs no driver) */
static const struct { const char *ids, *second, *name; } gma_chips[] = {
    { "PCI 8086:27AE", "PCI 8086:27A6", "Intel GMA 950" },      /* 945GSE: the VAIO VPCW11 */
    { "PCI 8086:A011", "PCI 8086:A012", "Intel GMA 3150" },     /* Pineview: Atom N4xx netbooks */
};
#define GMA_CHIPS ((int)(sizeof(gma_chips) / sizeof(gma_chips[0])))

static const char *gma_name(const char *ids)
{
    int i;
    for (i = 0; i < GMA_CHIPS; i++)
        if (eq_ci(ids, gma_chips[i].ids))
            return gma_chips[i].name;
    return 0;
}

int fix_second_head(const char *ids)
{
    int i;
    for (i = 0; i < GMA_CHIPS; i++)
        if (eq_ci(ids, gma_chips[i].second))
            return 1;
    return 0;
}

/* a monitor entry (its key) that hangs on a second display function */
static int on_second_head(const char *key)
{
    return has_ci(key, "DEV_27A6") || has_ci(key, "DEV_A012");
}

const char *fix_null_name(const char *ids)
{
    unsigned i;
    for (i = 0; i < sizeof(null_devices) / sizeof(null_devices[0]); i++)
        if (eq_ci(ids, null_devices[i].ids))
            return null_devices[i].name;
    return 0;
}

char fix_reader_letter(const struct dev *d)
{
    if (!eq_ci(d->cls, "DiskDrive") || !has_ci(d->desc, "Ricoh"))
        return 0;
    if (has_ci(d->desc, "Memory Stick") || has_ci(d->desc, "MemoryStick"))
        return 'M';
    if (has_ci(d->desc, "SD Card"))
        return 'S';
    return 0;
}

/* ------------------------------------------------------------ the network adapters */

static const struct net_adapter net_adapters[NET_ADAPTERS] = {
    { FX_WIFI, "PCI 168C:002B", "VEN_168C&DEV_002B", "wireless card", "W98ATH.SYS", "W98ATH.INF" },
    { FX_ETH, "PCI 1969:1062", "VEN_1969&DEV_1062", "network cable port", "W98ALC.SYS", "W98ALC.INF" },
};

const struct net_adapter *net_adapter(int i)
{
    return i >= 0 && i < NET_ADAPTERS ? &net_adapters[i] : 0;
}

const struct net_adapter *net_adapter_of(const struct dev *d)
{
    char ids[20];
    int i;
    dev_bus_ids(d->key, ids);
    for (i = 0; i < NET_ADAPTERS; i++)
        if (eq_ci(ids, net_adapters[i].ids))
            return &net_adapters[i];
    return 0;
}

const struct net_adapter *net_adapter_kind(int kind)
{
    int i;
    for (i = 0; i < NET_ADAPTERS; i++)
        if (net_adapters[i].kind == kind)
            return &net_adapters[i];
    return 0;
}

int net_driver(const struct net_adapter *a, const struct dev *d)
{
    /* whole file names: "w98ath2.sys" is not "w98ath.sys" */
    if (has_ci(d->vxds, a->sys))
        return NET_OPEN;
    if (d->verdict == V_NO_DRIVER || !d->driver[0] || !d->cls[0] || eq_ci(d->cls, "Unknown"))
        return NET_NO_DRIVER;       /* "Other devices": a placeholder, no real driver */
    return NET_FOREIGN;
}

int net_keep(const struct net_adapter *a, const struct dev *d)
{
    return d->present && !d->problem && d->verdict != V_PROBLEM && d->verdict != V_DISABLED &&
           d->verdict != V_MISSING_FILE && d->verdict != V_NO_DRIVER && net_driver(a, d) == NET_OPEN;
}

static unsigned len_of(const char *s)
{
    unsigned n = 0;
    while (s[n])
        n++;
    return n;
}

/* does the len bytes at t hold needle, whatever the case? */
static int mem_has_ci(const char *t, unsigned len, const char *needle)
{
    unsigned i, j, n = len_of(needle);
    for (i = 0; i + n <= len; i++) {
        for (j = 0; j < n && upper(t[i + j]) == upper(needle[j]); j++)
            ;
        if (j == n)
            return 1;
    }
    return 0;
}

static int ends_ci(const char *s, const char *end)
{
    unsigned ls = len_of(s), le = len_of(end);
    return ls >= le && eq_ci(s + ls - le, end);
}

/* does an INF set the open driver's file for this adapter? Only lines that
 * are not comments count. */
static int inf_sets(const struct net_adapter *a, const char *t, unsigned len)
{
    unsigned i = 0, k;
    int id = 0, what = 0;
    while (i < len) {
        unsigned start = i;
        while (i < len && t[i] != '\n')
            i++;
        for (k = start; k < i && (t[k] == ' ' || t[k] == '\t'); k++)
            ;
        if (k < i && t[k] != ';') {
            if (mem_has_ci(t + k, i - k, a->pci))
                id = 1;
            if (mem_has_ci(t + k, i - k, "DeviceVxDs") && mem_has_ci(t + k, i - k, a->sys))
                what = 1;
        }
        if (i < len)
            i++;
    }
    return id ? what : 0;
}

int net_inf_role(const struct net_adapter *a, const char *name, const char *text, unsigned len)
{
    if (eq_ci(name, a->inf))
        return INF_OURS;
    if (ends_ci(name, a->inf))
        return INF_COPY;
    return text && inf_sets(a, text, len) ? INF_COPY : INF_OTHER;
}

unsigned net_inf_prepare(const struct net_adapter *a, const char *in, unsigned len, char *out, unsigned max,
                         const char *const *exact, int nexact)
{
    unsigned i = 0, o = 0, lp = len_of(a->pci);
    while (i < len) {
        unsigned start = i, k, end, id, e;
        int n, model = 0;
        while (i < len && in[i] != '\n')
            i++;
        end = i;                            /* the text ends here, the line after its line end */
        if (i < len)
            i++;
        while (end > start && (in[end - 1] == '\r' || in[end - 1] == ' ' || in[end - 1] == '\t'))
            end--;
        for (k = start; k < end && (in[k] == ' ' || in[k] == '\t'); k++)
            ;
        if (end - k >= 9 && mem_has_ci(in + k, 9, "copyfiles"))
            continue;                       /* drop the line */
        /* a model line: "<name> = <section>, PCI\<the adapter's short id>" */
        id = end >= lp + 4 ? end - lp - 4 : 0;
        if (k < end && in[k] != ';' && in[k] != '[' && id > k && mem_has_ci(in + id, 4, "PCI\\") &&
            mem_has_ci(in + id + 4, lp, a->pci)) {
            for (e = id; e > k && (in[e - 1] == ' ' || in[e - 1] == '\t'); e--)
                ;
            model = e > k && in[e - 1] == ',';
            for (e = k; model && e < id && in[e] != '='; e++)
                ;
            model = model && e < id;
        }
        for (n = 0; model && n < nexact; n++) {
            unsigned le = len_of(exact[n]);
            /* only longer ids of the same device: "PCI\VEN_168C&DEV_002B&..." */
            if (le <= lp + 5 || !mem_has_ci(exact[n], 4, "PCI\\") || !mem_has_ci(exact[n] + 4, lp, a->pci) ||
                exact[n][lp + 4] != '&')
                continue;
            if (o + (id - start) + le + (i - end) + 2 > max)
                return 0;
            for (e = start; e < id; e++)
                out[o++] = in[e];
            for (e = 0; e < le; e++)
                out[o++] = exact[n][e];
            if (i == len && in[i - 1] != '\n') {   /* the INF's last line, without a line end */
                out[o++] = '\r';
                out[o++] = '\n';
            } else
                for (e = end; e < i; e++)
                    out[o++] = in[e];       /* the line's own end */
        }
        if (o + (i - start) > max)
            return 0;
        while (start < i)
            out[o++] = in[start++];
    }
    return o;
}

/* ------------------------------------------------------------ the plan */

static const char *name_of(const struct dev *d)
{
    return d->desc[0] ? d->desc : d->drv_desc[0] ? d->drv_desc : d->key;
}

static struct fix *add(struct fix *out, int *n, int max, int kind, int dev, int recommended)
{
    struct fix *f;
    if (*n >= max)
        return 0;
    f = &out[(*n)++];
    f->kind = kind;
    f->dev = dev;
    f->title[0] = f->detail[0] = 0;
    f->installed = 0;
    f->recommended = f->want = recommended;
    return f;
}

/* already named by us: a System-class device without a driver, our provider
 * (SYSNUL98.INF) */
static int already_named(const struct dev *d)
{
    return eq_ci(d->cls, "System") && eq_ci(d->provider, PROVIDER);
}

static const struct machine machines[] = {
    { MACHINE_VAIO_VPCW11, "SUBSYS_9064104D", "Sony VAIO VPCW11S1E", 1 },
    /* Atom N450, GMA 3150, NM10. No machine file in win98-laptop yet */
    { MACHINE_SAMSUNG_N450, "SUBSYS_C072144D", "Samsung netbook (Atom N450)", 0 },
    { MACHINE_OTHER, "", "this computer", 0 },
};

const struct machine *machine_of(const struct scan_result *r)
{
    unsigned m;
    int i;
    for (m = 0; machines[m].id != MACHINE_OTHER; m++)
        for (i = 0; i < r->count; i++)
            if (has_ci(r->devs[i].key, machines[m].subsys))
                return &machines[m];
    return &machines[m];
}

int plan_fixes(const struct scan_result *r, struct fix *out, int max)
{
    int i, n = 0;
    int bt = -1;                    /* the device the Bluetooth setup is for */
    int vaio = machine_of(r)->id == MACHINE_VAIO_VPCW11;
    struct fix *f;

    for (i = 0; i < r->count; i++) {
        const struct dev *d = &r->devs[i];
        char ids[20];
        const char *null_name;
        const struct net_adapter *na;
        int sd, ms;
        if (d->system)
            continue;
        dev_bus_ids(d->key, ids);
        /* The two network adapters: the open driver, unless it is on the
         * adapter and works. Not present (Safe Mode starts no adapter; a card
         * switched off in the BIOS): nothing. */
        if ((na = net_adapter_of(d)) != 0 && d->present) {
            int wifi = na->kind == FX_WIFI, has = net_driver(na, d);
            if (!net_keep(na, d)) {
                f = add(out, &n, max, na->kind, i, 1);
                if (!f)
                    break;
                if (has == NET_OPEN) {
                    FMT(f->title, "%s driver: set up again", wifi ? "Wi-Fi" : "Ethernet");
                    FMT(f->detail, "The %s's driver did not start. Setup puts it in again; Windows sets the "
                        "%s up at the restart.", na->what, wifi ? "card" : "port");
                } else if (has == NET_FOREIGN) {
                    FMT(f->title, "%s driver: replaces another driver", wifi ? "Wi-Fi" : "Ethernet");
                    FMT(f->detail, "The %s has another driver (\"%s\"). Setup replaces it with the open driver "
                        "%s. Windows sets the %s up again at the restart, as a new adapter: a fixed IP address "
                        "set for it has to be entered again.", na->what, name_of(d), na->sys,
                        wifi ? "card" : "port");
                } else {
                    FMT(f->title, "%s driver", wifi ? "Wi-Fi" : "Ethernet");
                    FMT(f->detail, "Makes the %s work: the open driver %s. Windows sets the %s up at the "
                        "restart.", na->what, na->sys, wifi ? "card" : "port");
                }
            }
            continue;
        }
        /* our card readers, after a failed start: broken (Code 10), disabled
         * (in Device Manager or the hardware profile) or their file deleted.
         * Put the current, boot-safe driver back and enable the device. */
        sd = eq_ci(ids, "PCI 1180:0822") && eq_ci(d->port, "RICOHSD.MPD");
        ms = eq_ci(ids, "PCI 1180:0592") && eq_ci(d->port, "RICOHMS.MPD");
        if ((sd || ms) && (d->verdict == V_PROBLEM || d->verdict == V_DISABLED || d->verdict == V_MISSING_FILE)) {
            f = add(out, &n, max, sd ? FX_RICOH_SD : FX_RICOH_MS, i, 1);
            if (!f)
                break;
            FMT(f->title, "Update: the %s reader driver", sd ? "SD card" : "Memory Stick");
            FMT(f->detail, "The installed %s did not start or was turned off. Setup puts in the current "
                "version, which maps the reader's registers itself (Windows 98 left them unmapped, which froze "
                "the computer), and enables the device again.", sd ? "RICOHSD.MPD" : "RICOHMS.MPD");
            continue;
        }
        if (!d->present)
            continue;
        /* the card readers' disks: M: and S: instead of the next free letters */
        {
            char want = fix_reader_letter(d), v[40];
            if (want) {
                FMT(v, "UserDriveLetterAssignment=\"%c%c\"", want, want);
                if (!has_ci(d->letters, v)) {
                    f = add(out, &n, max, FX_DRIVE_LETTER, i, 1);
                    if (!f)
                        break;
                    FMT(f->title, "Drive letter %c: for the %s", want, want == 'M' ? "Memory Stick" : "SD card");
                    FMT(f->detail, "\"%s\" gets the fixed drive letter %c: (reserved, like Device Manager's "
                        "Reserved drive letters), instead of the next free letter. Used after the restart.",
                        name_of(d), want);
                }
                continue;
            }
        }
        /* devices that need no driver: their proper name, so they are not unknown */
        null_name = ids[0] ? fix_null_name(ids) : 0;
        if (null_name && !already_named(d)) {
            f = add(out, &n, max, FX_NAME_ONLY, i, 1);
            if (!f)
                break;
            FMT(f->title, "Name: %s", null_name);
            if (fix_second_head(ids))
                FMT(f->detail, "The graphics chip's second display function now has the basic \"%s\" "
                    "driver, which makes Windows treat it as a second screen (with its own Default "
                    "Monitor). It needs no driver: it becomes a named system device, and its monitor "
                    "entry is removed. The main display is not touched.", name_of(d));
            else
                FMT(f->detail, "\"%s\" has no driver (%s). It needs none: this gives it its proper "
                    "name, like Intel's chipset INF does, so it is no longer an unknown device.",
                    name_of(d), d->problem ? dev_problem_text(d->problem) : "Other devices");
            continue;
        }
        /* The VAIO has no PS/2 socket: the one PS/2 mouse Windows finds on it is
         * the built-in touchpad. It does not say who made it, so it gets a plain
         * name. Same driver. */
        if (vaio && d->present && eq_ci(d->cls, "Mouse") && eq_ci(d->desc, "Standard PS/2 Port Mouse")) {
            f = add(out, &n, max, FX_TOUCHPAD, i, 1);
            if (!f)
                break;
            FMT(f->title, "Name the touchpad: PS/2 Touchpad");
            FMT(f->detail, "Windows calls the built-in touchpad \"Standard PS/2 Port Mouse\". This only changes "
                "the name shown in Device Manager to \"PS/2 Touchpad\"; the driver stays the same. If Windows "
                "ever sets the mouse up again it puts its own name back.");
            continue;
        }
        /* the Memory Stick reader: no driver yet, or only the name SYSNUL98.INF gave it */
        if (eq_ci(ids, "PCI 1180:0592") && (d->verdict == V_NO_DRIVER || already_named(d))) {
            f = add(out, &n, max, FX_RICOH_MS, i, 1);
            if (!f)
                break;
            FMT(f->title, "Install the Memory Stick reader driver (read only)");
            FMT(f->detail, "Installs RICOHMS.MPD for the Ricoh R5C592 Memory Stick reader: Memory Stick, MS "
                "Duo and MS PRO (Duo) cards get a drive letter. PRO cards can be read and written; the older "
                "Memory Stick types are read only.");
            continue;
        }
        /* Bluetooth has its own setup (bt.c); noted here, offered last */
        if (d->present && ids[0] == 'U' &&
            (eq_ci(ids, "USB 044E:3017") || has_ci(d->compat, "CLASS_E0&SUBCLASS_01&PROT_01")) &&
            (!has_ci(d->key, "&MI_") || has_ci(d->key, "&MI_00"))) {
            /* anything but a working W98BT.SYS (Windows' "Composite Device" included) */
            if (!has_ci(d->ntmp, "W98BT") || d->verdict == V_PROBLEM || d->verdict == V_MISSING_FILE)
                bt = bt < 0 || !has_ci(d->key, "&MI_") ? i : bt;    /* prefer the whole device */
            continue;
        }
        /* sound: an HD Audio controller without a working driver, and the
         * VAIO's own whenever it does not run WDMHDA (HDA.SYS) */
        if (d->present && (eq_ci(ids, "PCI 8086:27D8") || has_ci(d->compat, "CC_0403"))) {
            int ours = has_ci(d->ntmp, "HDA.SYS");
            if (d->verdict == V_NO_DRIVER || d->verdict == V_PROBLEM || d->verdict == V_MISSING_FILE ||
                d->verdict == V_DISABLED || (!ours && eq_ci(ids, "PCI 8086:27D8"))) {
                f = add(out, &n, max, FX_AUDIO, i, 1);
                if (!f)
                    break;
                FMT(f->title, "Install the audio driver (WDMHDA)");
                FMT(f->detail, "Installs HDA.SYS for the HD Audio controller: WDMHDA 0.26, a driver by Andrew "
                    "Hoffman (MIT licence). Windows sets the sound up at the restart, with its own WDM audio "
                    "support (it may ask for the Windows 98 CD).");
            }
            continue;
        }
        /* the screen: the VAIO's graphics chip whenever it does not run
         * Velocity9x (Windows' own choice is Standard VGA, 640x480 in 16 colours) */
        if (d->present && gma_name(ids)) {
            if (!has_ci(d->desc, "Velocity9x") || d->verdict == V_NO_DRIVER || d->verdict == V_PROBLEM ||
                d->verdict == V_MISSING_FILE || d->verdict == V_DISABLED) {
                f = add(out, &n, max, FX_DISPLAY, i, 1);
                if (!f)
                    break;
                FMT(f->title, "Install the display driver (Velocity9x)");
                FMT(f->detail, "Installs Velocity9x 1.2.0 for the %s: a display driver by Michael "
                    "Dale (GPL 3) with DirectDraw, Direct3D and OpenGL. Windows sets it up at the restart and "
                    "starts in 640x480 with 256 colours; choose the resolution in Display Properties then. If "
                    "no desktop appears, start in Safe Mode (F8) and see RECOVER.TXT in Drivers\\Display-Velocity9x.",
                    gma_name(ids));
            }
            continue;
        }
        /* a camera: the VAIO's own always gets our driver; another one only
         * when it has no working driver, or already runs ours */
        if (dev_camera_name(d) &&
            (d->verdict == V_NO_DRIVER || d->verdict == V_PROBLEM || d->verdict == V_MISSING_FILE ||
             d->verdict == V_DISABLED ||
             ((eq_ci(ids, "USB 04F2:B172") || has_ci(d->ntmp, "W98CAM")) &&
              (!has_ci(d->desc, dev_camera_name(d)) || r->ks_missing || r->kscap_missing)))) {
            f = add(out, &n, max, FX_WEBCAM, i, 1);
            if (!f)
                break;
            FMT(f->title, "Install the camera driver (%s)", dev_camera_name(d));
            FMT(f->detail, "Installs W98CAM.SYS for the camera: a video capture driver NetMeeting, Camera "
                "and every Video for Windows program can use.%s",
                r->ks_missing || r->kscap_missing
                    ? " Windows' own video capture support is set up too (from KS.INF / KSCAPTUR.INF; Windows "
                      "may ask for its CD)."
                    : "");
            continue;
        }
        if (eq_ci(ids, "PCI 1180:0822") && d->verdict == V_NO_DRIVER) {
            f = add(out, &n, max, FX_RICOH_SD, i, 1);
            if (!f)
                break;
            FMT(f->title, "Install the SD card reader driver");
            FMT(f->detail, "Installs RICOHSD.MPD for the Ricoh R5C822 SD card reader: SD and SDHC cards get "
                "a drive letter. If Windows stops during startup afterwards, press F8, choose \"Command "
                "prompt only\" and delete C:\\WINDOWS\\SYSTEM\\IOSUBSYS\\RICOHSD.MPD (see README.TXT).");
            continue;
        }
        /* the VAIO's panel only: another computer's screen is not 1366x768 */
        if (vaio && eq_ci(d->cls, "Monitor") && has_ci(d->drv_desc, "Default Monitor") &&
            !on_second_head(d->key)) {
            f = add(out, &n, max, FX_PANEL, i, 1);
            if (!f)
                break;
            FMT(f->title, "Monitor: Sony VAIO W LCD panel (1366x768)");
            FMT(f->detail, "The screen is set up as \"Default Monitor\". This names it as the "
                "VAIO W's built-in 10.1\" LCD panel with its real resolution, 1366x768.");
            continue;
        }
    }

    /* our drivers that are in place and working: Setup can put them in again */
    for (i = 0; i < r->count; i++) {
        const struct dev *d = &r->devs[i];
        char ids[20];
        int kind = -1, j;
        if (d->system || !d->present || d->problem)
            continue;
        dev_bus_ids(d->key, ids);
        if (eq_ci(ids, "PCI 1180:0822") && has_ci(d->port, "RICOHSD"))
            kind = FX_RICOH_SD;
        else if (eq_ci(ids, "PCI 1180:0592") && has_ci(d->port, "RICOHMS"))
            kind = FX_RICOH_MS;
        else if (dev_camera_name(d) && has_ci(d->ntmp, "W98CAM"))
            kind = FX_WEBCAM;
        else if (net_adapter_of(d) && net_keep(net_adapter_of(d), d))
            kind = net_adapter_of(d)->kind;
        else if ((eq_ci(ids, "PCI 8086:27D8") || has_ci(d->compat, "CC_0403")) && has_ci(d->ntmp, "HDA.SYS"))
            kind = FX_AUDIO;
        else if (gma_name(ids) && has_ci(d->desc, "Velocity9x"))
            kind = FX_DISPLAY;
        else if (ids[0] && fix_null_name(ids) && already_named(d))
            kind = FX_NAME_ONLY;
        else if (vaio && eq_ci(d->cls, "Mouse") && eq_ci(d->desc, "PS/2 Touchpad"))
            kind = FX_TOUCHPAD;
        else if (eq_ci(d->cls, "Monitor") && has_ci(d->drv_desc, "Sony VAIO W LCD panel") &&
                 !on_second_head(d->key))
            kind = FX_PANEL;
        else if (fix_reader_letter(d))
            kind = FX_DRIVE_LETTER;         /* without its letter it is planned above */
        for (j = 0; j < n; j++)
            if (out[j].dev == i)
                kind = -1;                  /* planned above: it needs the driver */
        if (kind < 0 || (f = add(out, &n, max, kind, i, 0)) == 0)
            continue;
        f->installed = 1;
        if (kind == FX_NAME_ONLY)
            FMT(f->title, "Name: %s", fix_null_name(ids));
        else if (kind == FX_TOUCHPAD)
            FMT(f->title, "Name the touchpad: PS/2 Touchpad");
        else if (kind == FX_DRIVE_LETTER)
            FMT(f->title, "Drive letter %c: for the %s", fix_reader_letter(d),
                fix_reader_letter(d) == 'M' ? "Memory Stick" : "SD card");
        else
            FMT(f->title, "Install again: %s", name_of(d));
        if (kind == FX_WIFI || kind == FX_ETH)
            FMT(f->detail, "Installed and working. Tick it to put the driver's file and INF in again; the %s "
                "is not set up again and keeps its network settings.", kind == FX_WIFI ? "card" : "port");
        else
            FMT(f->detail, "Installed and working. Tick it to set it up again.");
    }
    if (bt >= 0 && (f = add(out, &n, max, FX_BT_SETUP, bt, 1)) != 0) {
        FMT(f->title, "Install Bluetooth (driver and BtTray)");
        FMT(f->detail, "The Bluetooth radio (\"%s\") does not use the Windows 98 Bluetooth driver. This "
            "starts the Bluetooth setup: the driver W98BT.SYS and BtTray to find and pair devices. It runs "
            "after everything else here; the restart is done once, at the end.", name_of(&r->devs[bt]));
    }
    return n;
}

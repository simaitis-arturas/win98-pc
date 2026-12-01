/* test_drvinst.c - drvinst.c itself, run on the host against a registry and a
 * disk in memory (fakewin.c) laid out like the VAIO's: what one run of Setup
 * does to the two network adapters from each state a computer can be in, and
 * what a full uninstall leaves.
 *
 * What this shows: which keys, values and files Setup's own code writes and
 * removes, and that it leaves the rest alone. What it cannot show: what
 * Windows 98 does at the restart. windows_restarts() below is our picture of
 * that (it takes the INF in INF\OTHER that names the adapter's id most
 * exactly), used to reach the state for a second run of Setup and to see
 * that no INF of an old driver is left to be taken; it proves nothing about
 * Windows. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <windows.h>
#include "setup.h"
#include "drvinst.h"
#include "fakewin.h"

static int fails;
static const char *scene = "";
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d [%s]: %s\n", __FILE__, __LINE__, scene, #c); fails++; } } while (0)

#define CLS "System\\CurrentControlSet\\Services\\Class\\"
#define WIFI_ID "VEN_168C&DEV_002B&SUBSYS_E034105B&REV_01"
#define ETH_ID "VEN_1969&DEV_1062&SUBSYS_9064104D&REV_C0"
#define WIFI_DEV "PCI\\" WIFI_ID "\\BUS_02&DEV_00&FUNC_00"
#define ETH_DEV "PCI\\" ETH_ID "\\BUS_03&DEV_00&FUNC_00"
#define SYS "C:\\WINDOWS\\SYSTEM\\"
#define OTHER "C:\\WINDOWS\\INF\\OTHER\\"
#define REC "Software\\VAIO98\\Drivers\\"

/* ------------------------------------------------------------ what VAIOSETUP.EXE gives drvinst.c */

/* The functions of vaiosetup.c that drvinst.c and wifi.c call, written again
 * here to the same contract (vaiosetup.c is the wizard and does not build
 * for the host): the release's files, a file put in place now or at the
 * restart, a file deleted now or at the restart (WININIT.INI). */
int need_reboot;
static char *inf_text[2];               /* win98-net's W98ATH.INF and W98ALC.INF, with CRLF */
static unsigned inf_size[2];
static struct { char dest[MAX_PATH], src[MAX_PATH]; } wininit[32];
static int nwininit;

const BYTE *payload(int id, DWORD *size)
{
    static char other[64];
    const char *p;
    switch (id) {
    case RES_W98ATH_INF: *size = inf_size[0]; return (const BYTE *)inf_text[0];
    case RES_W98ALC_INF: *size = inf_size[1]; return (const BYTE *)inf_text[1];
    case RES_W98ATH_SYS: p = "W98ATH.SYS of this release"; break;
    case RES_W98ALC_SYS: p = "W98ALC.SYS of this release"; break;
    default:
        sprintf(other, "[Version]\r\n; the release's file %d\r\n", id);
        p = other;
    }
    *size = (DWORD)strlen(p);
    return (const BYTE *)p;
}

void wininit_add(const char *dest, const char *src)
{
    strcpy(wininit[nwininit].dest, dest);
    strcpy(wininit[nwininit++].src, src);
}

static int at_restart(const char *dest, const char *src)
{
    int i;
    for (i = 0; i < nwininit; i++)
        if (!strcasecmp(wininit[i].dest, dest) && !strcasecmp(wininit[i].src, src))
            return 1;
    return 0;
}

static int put(const char *path, const BYTE *data, DWORD size)
{
    DWORD w = 0;
    HANDLE f = CreateFileA(path, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
    if (f == INVALID_HANDLE_VALUE)
        return 0;
    WriteFile(f, data, size, &w, 0);
    CloseHandle(f);
    return w == size;
}

int install_file(int id, const char *dir, const char *name, const char *what)
{
    char dst[MAX_PATH], tmp[MAX_PATH];
    const char *cur;
    unsigned n = 0;
    DWORD size;
    const BYTE *data = payload(id, &size);
    int existed;
    (void)what;
    sprintf(dst, "%s\\%s", dir, name);
    cur = fake_file_text(dst, &n);
    if (cur && n == size && !memcmp(cur, data, size))
        return IF_SAME;
    existed = cur != 0;
    if (put(dst, data, size))
        return existed ? IF_UPDATED : IF_NEW;
    strcpy(tmp, dst);
    strcpy(strrchr(tmp, '.') + 1, "NEW");
    if (!put(tmp, data, size))
        return IF_FAILED;
    wininit_add(dst, tmp);
    need_reboot = 1;
    return IF_AT_RESTART;
}

void remove_file(const char *path)
{
    if (!fake_file_has(path))
        return;
    if (!DeleteFileA(path)) {
        wininit_add("NUL", path);
        need_reboot = 1;
    }
}

/* wifi.c's helpers */
void path_join(char *out, const char *dir, const char *name)
{
    char t[700];
    sprintf(t, "%s\\%s", dir, name);
    strcpy(out, t);
}

int reg_get(HKEY root, const char *key, const char *name, char *out, DWORD size)
{
    (void)root;
    lstrcpynA(out, fake_reg_get(key, name), (int)size);
    return out[0] != 0;
}

int has_text_ci(const char *hay, const char *needle)
{
    size_t n = strlen(needle);
    for (; *hay; hay++)
        if (!strncasecmp(hay, needle, n))
            return 1;
    return 0;
}

void progress_step(const char *text) { (void)text; }

/* ------------------------------------------------------------ a computer */

enum { NONE,                /* no driver: "PCI Network Controller", Code 28 */
       FOREIGN,             /* somebody else's driver and INF */
       OPEN_HAND,           /* the open driver by Have Disk: "<provider><inf>", no record */
       OPEN_SETUP };        /* the open driver as this Setup and Windows leave it */

static const struct card {
    const char *dev, *id, *short_id, *rec;
    const char *sys, *inf, *desc;                   /* the open driver */
    const char *foreign_sys, *foreign_inf;
} cards[2] = {
    { WIFI_DEV, WIFI_ID, "PCI\\VEN_168C&DEV_002B", "WiFi", "W98ATH.SYS", "W98ATH.INF", "Atheros AR9285 Wi-Fi NET98",
      "AR5211.SYS", "NETAR5.INF" },
    { ETH_DEV, ETH_ID, "PCI\\VEN_1969&DEV_1062", "Ethernet", "W98ALC.SYS", "W98ALC.INF",
      "Atheros AR8132 Ethernet NET98",
      "NDIS2SUP.VXD", "NDIS2INF.INF" },
};

static void file(const char *dir, const char *name, const char *text)
{
    char p[MAX_PATH];
    sprintf(p, "%s%s", dir, name);
    fake_file_put(p, text, (unsigned)strlen(text));
}

static int has(const char *dir, const char *name)
{
    char p[MAX_PATH];
    sprintf(p, "%s%s", dir, name);
    return fake_file_has(p);
}

static const char *text_of(const char *dir, const char *name)
{
    char p[MAX_PATH];
    const char *t;
    sprintf(p, "%s%s", dir, name);
    t = fake_file_text(p, 0);
    return t ? t : "";
}

/* an INF for an adapter, as a driver's own (with CopyFiles) */
static void inf_file(const char *name, const char *model_id, const char *sys)
{
    char t[600];
    sprintf(t, "; an INF (in its comment: W98ATH.SYS, W98ALC.SYS)\r\n[Version]\r\nSignature=\"$CHICAGO$\"\r\n"
               "Class=Net\r\n[Mfg]\r\n%%Desc%% = Inst, %s\r\n[Inst]\r\nAddReg=Inst.reg\r\nCopyFiles=Inst.files\r\n"
               "[Inst.reg]\r\nHKR, , DeviceVxDs, 0, \"%s\"\r\n[Inst.files]\r\n%s\r\n", model_id, sys, sys);
    file(OTHER, name, t);
}

/* a network adapter with its driver key, and TCP/IP and Client for Microsoft
 * Networks bound to it, as the Network control panel sets them up: the
 * adapter's Bindings names its TCP/IP instance, that one's Bindings names
 * its client instance, and every client instance shares one driver key */
static void bound_adapter(const char *dev, int n, const char *desc, const char *vxds, const char *inf,
                          const char *provider)
{
    char k[400], v[64];
    sprintf(k, "Enum\\%s", dev);
    fake_reg_set(k, "Class", "Net");
    sprintf(v, "Net\\%04d", n);
    fake_reg_set(k, "Driver", v);
    fake_reg_set(k, "DeviceDesc", desc);
    sprintf(k, "Enum\\%s\\Bindings", dev);
    sprintf(v, "MSTCP\\%04d", n);
    fake_reg_set(k, v, "");
    sprintf(k, CLS "Net\\%04d", n);
    fake_reg_set(k, "DriverDesc", desc);
    fake_reg_set(k, "DevLoader", "*ndis");
    if (vxds[0])
        fake_reg_set(k, "DeviceVxDs", vxds);
    fake_reg_set(k, "InfPath", inf);
    fake_reg_set(k, "ProviderName", provider);
    sprintf(k, CLS "Net\\%04d\\Ndi\\Interfaces", n);
    fake_reg_set(k, "DefLower", "ethernet");
    sprintf(k, "Enum\\Network\\MSTCP\\%04d", n);
    fake_reg_set(k, "Class", "NetTrans");
    sprintf(v, "NetTrans\\%04d", n);
    fake_reg_set(k, "Driver", v);
    fake_reg_set(k, "DeviceDesc", "TCP/IP");
    sprintf(k, "Enum\\Network\\MSTCP\\%04d\\Bindings", n);
    sprintf(v, "VREDIR\\%04d", n);
    fake_reg_set(k, v, "");
    sprintf(k, CLS "NetTrans\\%04d", n);
    fake_reg_set(k, "IPAddress", "192.168.1.98");
    sprintf(k, "Enum\\Network\\VREDIR\\%04d", n);
    fake_reg_set(k, "Class", "NetClient");
    fake_reg_set(k, "Driver", "NetClient\\0000");
    fake_reg_set(k, "DeviceDesc", "Client for Microsoft Networks");
    sprintf(k, "Enum\\Network\\VREDIR\\%04d\\Bindings", n);
    fake_reg_key(k);
    fake_reg_set(CLS "NetClient\\0000", "DriverDesc", "Client for Microsoft Networks");
}

static void record(const struct card *c, const char *version, const char *sys, const char *inf)
{
    char k[200], f[600];
    sprintf(k, REC "%s", c->rec);
    sprintf(f, SYS "%s;" OTHER "%s", sys, inf);
    fake_reg_set(k, "Version", version);
    fake_reg_set(k, "Files", f);
    fake_reg_set(k, "Sys", sys);
    fake_reg_set(k, "Inf", inf);
    fake_reg_set(k, "Undo", c == &cards[1] ? "autoexec" : "");
}

static int state_of[2];
static int uninstalled;                 /* drivers_uninstall() has run on this computer */

static void card(int i, int state)
{
    const struct card *c = &cards[i];
    char k[400], hd[100];
    state_of[i] = state;
    sprintf(hd, "NET98%s", c->inf);
    switch (state) {
    case NONE:
        sprintf(k, "Enum\\%s", c->dev);
        fake_reg_set(k, "DeviceDesc", "PCI Network Controller");
        break;
    case FOREIGN:
        bound_adapter(c->dev, i + 1, "Some other driver", i ? "" : c->foreign_sys, c->foreign_inf, "Somebody");
        file(SYS, c->foreign_sys, "a stranger's driver");
        inf_file(c->foreign_inf, c->short_id, c->foreign_sys);
        break;
    case OPEN_HAND:
        bound_adapter(c->dev, i + 1, c->desc, c->sys, hd, "NET98");
        file(SYS, c->sys, "an older build, installed by hand");
        inf_file(hd, c->short_id, c->sys);
        break;
    case OPEN_SETUP:
        bound_adapter(c->dev, i + 1, c->desc, c->sys, c->inf, "NET98");
        file(SYS, c->sys, i ? "W98ALC.SYS of this release" : "W98ATH.SYS of this release");
        record(c, VERSION, c->sys, c->inf);
        break;
    }
}

/* a computer: the two adapters in these states, the Dial-Up Adapter with
 * TCP/IP and the client of its own (or not), and what else is on the disk */
static void computer(const char *name, int wifi, int eth, int dialup)
{
    scene = name;
    uninstalled = 0;
    fake_reset();
    nwininit = 0;
    need_reboot = 0;
    card(0, wifi);
    card(1, eth);
    if (dialup)
        bound_adapter("Root\\Net\\0000", 0, "Dial-Up Adapter", "pppmac.vxd", "NETPPP.INF", "Microsoft");
    file("C:\\WINDOWS\\INF\\", "DRVIDX.BIN", "index");
    file("C:\\WINDOWS\\INF\\", "DRVDATA.BIN", "data");
    file("C:\\WINDOWS\\INF\\", "NET.INF", "Windows' own");
    file(OTHER, "W98BT.INF", "[Version]\r\n; another driver of ours\r\n");
    file(OTHER, "NVIDIA nv4.inf", "[Version]\r\n; somebody's display driver\r\n");
    file("C:\\", "AUTOEXEC.BAT", "@ECHO OFF\r\nC:\\WINDOWS\\NET START\r\nSET X=1\r\n");
    fake_reg_set("Software\\VAIO98", "Version", "0.9");
    fake_reg_set("Enum\\Root\\*PNP0C01\\0000", "DeviceDesc", "System board");
}

/* the scan, for the two adapters: what scan.c reads from these keys, and
 * dev_classify's verdict. An adapter with a driver is taken as started. */
static struct dev devs[2];
static struct scan_result scan;

static void scan_devices(void)
{
    char k[400];
    int i;
    memset(&scan, 0, sizeof(scan));
    scan.devs = devs;
    for (i = 0; i < 2; i++) {
        struct dev *d = &devs[scan.count];
        sprintf(k, "Enum\\%s", cards[i].dev);
        if (!fake_reg_has(k))
            continue;                   /* removed, and Windows has not restarted */
        memset(d, 0, sizeof(*d));
        d->present = 1;
        strcpy(d->key, cards[i].dev);
        strcpy(d->desc, fake_reg_get(k, "DeviceDesc"));
        strcpy(d->cls, fake_reg_get(k, "Class"));
        strcpy(d->driver, fake_reg_get(k, "Driver"));
        if (d->driver[0]) {
            sprintf(k, CLS "%s", d->driver);
            d->has_driver_key = fake_reg_has(k);
            strcpy(d->drv_desc, fake_reg_get(k, "DriverDesc"));
            strcpy(d->provider, fake_reg_get(k, "ProviderName"));
            strcpy(d->inf, fake_reg_get(k, "InfPath"));
            strcpy(d->vxds, fake_reg_get(k, "DeviceVxDs"));
        } else
            d->problem = 28;
        dev_classify(d);
        scan.count++;
    }
}

/* One run of Setup, as WinMain and run_install of vaiosetup.c go through
 * drvinst.c: the INFs refreshed, the scan, records for drivers found in use,
 * the plan; then every network driver the list would have ticked (which
 * rows are ticked is detect_installed's rule, repeated here; only[] limits
 * it to one kind, 0 for both), its record, the bindings tidied, the details.
 * again: also what is installed and not ticked ("install again").
 * Returns the number of drivers installed. */
static char results[2][300];

static int setup_runs(int only, int again)
{
    struct fix f[FIX_MAX];
    char prev[32], ver[32];
    int n, i, done = 0;
    fixes_refresh_files();
    scan_devices();
    strcpy(prev, fake_reg_get("Software\\VAIO98", "Version"));
    drivers_adopt(&scan, prev[0] ? prev : "pre-1.0");
    n = plan_fixes(&scan, f, FIX_MAX);
    results[0][0] = results[1][0] = 0;
    for (i = 0; i < n; i++) {
        int recorded = fix_recorded(&f[i], &scan, ver, sizeof(ver));
        int is_done = recorded && !strcmp(ver, VERSION) && !f[i].recommended;
        if ((f[i].kind != FX_WIFI && f[i].kind != FX_ETH) || (only && f[i].kind != only) || (is_done && !again))
            continue;
        if (fix_apply(&f[i], &scan, results[f[i].kind == FX_ETH], sizeof(results[0]))) {
            fix_record(&f[i], &scan, VERSION);
            if (f[i].kind == FX_WIFI)
                wifi_free_irq();
            done++;
        }
    }
    if (done)
        fixes_end();
    drivers_details();
    fake_reg_set("Software\\VAIO98", "Version", VERSION);
    return done;
}

/* ---- our picture of Windows at the restart (see the top of this file) ---- */

/* the id a model line of an INF names ("<name> = <section>, <id>"), or 0 */
static const char *model_id(char *line)
{
    char *p = strrchr(line, ',');
    if (line[0] == ';' || line[0] == '[' || !strchr(line, '=') || !p || strncasecmp(line, "HKR", 3) == 0)
        return 0;
    for (p++; *p == ' '; p++)
        ;
    return strncasecmp(p, "PCI\\", 4) ? 0 : p;
}

static int inf_ties;        /* restarts at which two INFs named an adapter's id equally well */
static char taken[2][MAX_PATH];

static void windows_restarts(void)
{
    static const char *const dir = OTHER;
    char k[400], full[200], vxd[64], best_vxd[64], line[400];
    WIN32_FIND_DATAA fd;
    HANDLE h;
    int i, j;
    for (i = 0; i < nwininit; i++) {            /* WININIT.INI */
        unsigned n;
        const char *t;
        fake_file_lock(wininit[i].src, 0);
        fake_file_lock(wininit[i].dest, 0);
        if (strcmp(wininit[i].dest, "NUL") && (t = fake_file_text(wininit[i].src, &n)) != 0)
            fake_file_put(wininit[i].dest, t, n);
        DeleteFileA(wininit[i].src);
    }
    nwininit = 0;
    need_reboot = 0;
    for (i = 0; i < 2; i++) {
        int best = 99, n;
        sprintf(k, "Enum\\%s", cards[i].dev);
        taken[i][0] = best_vxd[0] = 0;
        if (fake_reg_has(k))
            continue;                           /* set up already: Windows leaves it */
        sprintf(full, "PCI\\%s", cards[i].id);
        h = FindFirstFileA(OTHER "*.INF", &fd);
        if (h == INVALID_HANDLE_VALUE)
            continue;
        do {
            const char *t = text_of(dir, fd.cFileName);
            int rank = 99;
            vxd[0] = 0;
            while (*t) {
                size_t len = strcspn(t, "\r\n");
                const char *id;
                snprintf(line, sizeof(line), "%.*s", (int)len, t);
                t += len + strspn(t + len, "\r\n");
                if ((id = model_id(line)) != 0) {
                    if (!strcasecmp(id, full))
                        rank = 0;
                    else if (!strcasecmp(id, cards[i].short_id) && rank > 3)
                        rank = 3;
                }
                if (line[0] != ';' && strstr(line, "DeviceVxDs") && strchr(line, '"'))
                    snprintf(vxd, sizeof(vxd), "%.*s", (int)strcspn(strchr(line, '"') + 1, "\""),
                             strchr(line, '"') + 1);
            }
            if (rank == 99)
                continue;
            if (rank == best)
                inf_ties++;
            if (rank < best) {
                best = rank;
                strcpy(taken[i], fd.cFileName);
                strcpy(best_vxd, vxd);
            }
        } while (FindNextFileA(h, &fd));
        FindClose(h);
        if (best == 99) {                       /* no INF: "Other devices" */
            fake_reg_set(k, "DeviceDesc", "PCI Network Controller");
            continue;
        }
        for (n = 1, j = 0; j < 1; n++) {        /* the next free driver key */
            sprintf(line, CLS "Net\\%04d", n);
            j = !fake_reg_has(line);
        }
        bound_adapter(cards[i].dev, n - 1, strcasecmp(best_vxd, cards[i].sys) ? "set up from another INF" : cards[i].desc,
                      best_vxd, taken[i], "NET98");
    }
}

/* ------------------------------------------------------------ what a run must leave */

static char before[200000], after[200000];

/* no line of any INF in INF\OTHER but ours names the adapter's id (ours:
 * the INF itself, and the copy Have Disk made that a kept adapter's driver
 * key names) */
static int only_our_inf_names(const struct card *c)
{
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(OTHER "*.INF", &fd);
    char line[400], hd[100];
    int others = 0;
    sprintf(hd, "NET98%s", c->inf);
    if (h == INVALID_HANDLE_VALUE)
        return 1;
    do {
        const char *t = text_of(OTHER, fd.cFileName);
        if (!strcasecmp(fd.cFileName, c->inf) || (state_of[c - cards] == OPEN_HAND && !strcasecmp(fd.cFileName, hd)))
            continue;
        while (*t) {
            size_t len = strcspn(t, "\r\n");
            snprintf(line, sizeof(line), "%.*s", (int)len, t);
            t += len + strspn(t + len, "\r\n");
            others += model_id(line) && !strncasecmp(model_id(line), c->short_id, strlen(c->short_id));
        }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    return !others;
}

/* the adapter is gone as after Device Manager's Remove, with the TCP/IP and
 * client instances that were bound only to it; n is its number here */
static void check_removed(const struct card *c, int n)
{
    char k[400];
    sprintf(k, "Enum\\PCI\\%s", c->id);
    CHECK(!fake_reg_has(k));
    sprintf(k, CLS "Net\\%04d", n);
    CHECK(!fake_reg_has(k));
    sprintf(k, "Enum\\Network\\MSTCP\\%04d", n);
    CHECK(!fake_reg_has(k));
    sprintf(k, CLS "NetTrans\\%04d", n);
    CHECK(!fake_reg_has(k));
    sprintf(k, "Enum\\Network\\VREDIR\\%04d", n);
    CHECK(!fake_reg_has(k));
}

/* the open driver's file and INF are in place, the INF as Setup writes it */
static void check_open_files(const struct card *c, int new_sys)
{
    char id[200];
    sprintf(id, ", PCI\\%s\r\n", c->id);
    if (new_sys)
        CHECK(strstr(text_of(SYS, c->sys), "of this release") != 0);
    CHECK(has(OTHER, c->inf));
    CHECK(strstr(text_of(OTHER, c->inf), id) != 0);                 /* the full id */
    CHECK(strstr(text_of(OTHER, c->inf), "CopyFiles") == 0);
    CHECK(strstr(text_of(OTHER, c->inf), "DeviceVxDs") != 0);
}

/* no other INF of ours names the adapter, and the record names this version's files */
static void check_record(const struct card *c)
{
    char k[200];
    CHECK(only_our_inf_names(c) || state_of[c - cards] == FOREIGN);
    sprintf(k, REC "%s", c->rec);
    CHECK(!strcmp(fake_reg_get(k, "Version"), VERSION));
    CHECK(!strcasecmp(fake_reg_get(k, "Sys"), c->sys) && !strcasecmp(fake_reg_get(k, "Inf"), c->inf));
    CHECK(strstr(fake_reg_get(k, "Files"), c->sys) && strstr(fake_reg_get(k, "Files"), c->inf));
}

static void check_bystanders(void)
{
    /* (W98BT.INF is a driver of ours: a full uninstall takes it, nothing else does) */
    CHECK(has(OTHER, "W98BT.INF") == !uninstalled);
    CHECK(has(OTHER, "NVIDIA nv4.inf") && has("C:\\WINDOWS\\INF\\", "NET.INF"));
    CHECK(fake_reg_has("Enum\\Root\\*PNP0C01\\0000"));
    CHECK(fake_stale_handle_uses == 0);
}

static void check_index_dropped(void)
{
    CHECK(!has("C:\\WINDOWS\\INF\\", "DRVIDX.BIN") && !has("C:\\WINDOWS\\INF\\", "DRVDATA.BIN"));
}

/* the Dial-Up Adapter with its TCP/IP and client, and the client's driver key */
static void dump_dialup(char *out)
{
    unsigned o = 0;
    static const char *const keys[] = { "Enum\\Root\\Net", "Enum\\Network\\MSTCP\\0000", "Enum\\Network\\VREDIR\\0000",
                                        CLS "Net\\0000", CLS "NetTrans\\0000", CLS "NetClient" };
    int i;
    for (i = 0; i < 6; i++) {
        fake_reg_dump(keys[i], out + o, 30000);
        o += (unsigned)strlen(out + o);
    }
}

/* ------------------------------------------------------------ the tests */

/* from each state of both adapters to the open drivers, one run */
static void test_replaced(const char *name, int state)
{
    static char dial0[200000], dial1[200000];
    int i;
    computer(name, state, state, 1);
    dump_dialup(dial0);
    CHECK(setup_runs(0, 0) == 2);
    CHECK(strstr(results[0], "Windows installs it") && strstr(results[1], "Windows installs it"));
    for (i = 0; i < 2; i++) {
        const struct card *c = &cards[i];
        check_removed(c, i + 1);
        check_open_files(c, 1);
        if (state == FOREIGN)               /* a stranger's files are not ours to delete */
            CHECK(has(SYS, c->foreign_sys) && has(OTHER, c->foreign_inf));
        check_record(c);
    }
    check_index_dropped();
    check_bystanders();
    /* the Dial-Up Adapter, its TCP/IP, its client, and the client's driver
     * key that all three client instances shared: exactly as before */
    dump_dialup(dial1);
    CHECK(!strcmp(dial0, dial1) && strstr(dial1, "NetClient\\0000 : DriverDesc"));
    CHECK(fake_reg_has(CLS "NetClient\\0000"));
    /* no Bindings value points at a component that is gone */
    fake_reg_dump("Enum", after, sizeof(after));
    CHECK(!strstr(after, "MSTCP\\0001 =") && !strstr(after, "MSTCP\\0002 =") && !strstr(after, "VREDIR\\0001 =") &&
          !strstr(after, "VREDIR\\0002 ="));
    /* AUTOEXEC.BAT: the DOS network driver no longer starts next to ours */
    CHECK(strstr(text_of("C:\\", "AUTOEXEC.BAT"), "REM [L1C98] C:\\WINDOWS\\NET START\r\n") != 0);

    /* the restart, as we picture it: one INF names each adapter's full id,
     * ours; and then Setup finds its drivers installed and changes nothing */
    inf_ties = 0;
    windows_restarts();
    CHECK(inf_ties == 0);
    CHECK(!strcasecmp(taken[0], "W98ATH.INF") && !strcasecmp(taken[1], "W98ALC.INF"));
    fake_reg_dump("", before, sizeof(before));
    CHECK(setup_runs(0, 0) == 0);
    fake_reg_dump("", after, sizeof(after));
    CHECK(!strcmp(before, after));
    CHECK(setup_runs(0, 1) == 2);           /* ticked again by hand: files only */
    CHECK(!strcmp(results[0], "installed") && !strcmp(results[1], "installed"));
    fake_reg_dump("", after, sizeof(after));
    CHECK(!strcmp(before, after) && nwininit == 0);
    check_bystanders();
}

/* The care for shared network components. An earlier Setup deleted the
 * client's driver key with one adapter while another entry still used it. */
static void test_shared_client(void)
{
    /* only the Wi-Fi card is replaced; the port (on Setup's own open driver) keeps its client */
    computer("one adapter of two", FOREIGN, OPEN_SETUP, 0);
    fake_reg_dump("Enum\\" ETH_DEV, before, 60000);
    fake_reg_dump("Enum\\Network\\VREDIR\\0002", before + strlen(before), 60000);
    fake_reg_dump("Enum\\Network\\MSTCP\\0002", before + strlen(before), 60000);
    fake_reg_dump(CLS "NetClient", before + strlen(before), 60000);
    fake_reg_dump(CLS "Net\\0002", before + strlen(before), 60000);
    CHECK(setup_runs(0, 0) == 1 && results[1][0] == 0);
    check_removed(&cards[0], 1);
    fake_reg_dump("Enum\\" ETH_DEV, after, 60000);
    fake_reg_dump("Enum\\Network\\VREDIR\\0002", after + strlen(after), 60000);
    fake_reg_dump("Enum\\Network\\MSTCP\\0002", after + strlen(after), 60000);
    fake_reg_dump(CLS "NetClient", after + strlen(after), 60000);
    fake_reg_dump(CLS "Net\\0002", after + strlen(after), 60000);
    CHECK(!strcmp(before, after) && fake_reg_has(CLS "NetClient\\0000"));
    check_bystanders();

    /* a client instance that a second protocol of another adapter is bound to
     * stays, with its Enum entry */
    computer("a client bound twice", FOREIGN, OPEN_SETUP, 1);
    fake_reg_set("Enum\\Network\\MSTCP\\0000\\Bindings", "VREDIR\\0001", "");
    CHECK(setup_runs(FX_WIFI, 0) == 1);
    CHECK(!fake_reg_has("Enum\\PCI\\" WIFI_ID) && !fake_reg_has("Enum\\Network\\MSTCP\\0001"));
    CHECK(fake_reg_has("Enum\\Network\\VREDIR\\0001") && fake_reg_has(CLS "NetClient\\0000"));
    check_bystanders();

    /* both adapters replaced and no other adapter in the computer: nothing
     * uses the client any more, and its driver key goes with the last
     * instance, as when the last adapter is removed in Device Manager.
     * Windows adds its default components when it sets the adapters up. */
    computer("the only two adapters", FOREIGN, FOREIGN, 0);
    CHECK(setup_runs(0, 0) == 2);
    check_removed(&cards[0], 1);
    check_removed(&cards[1], 2);
    CHECK(!fake_reg_has(CLS "NetClient\\0000") && !fake_reg_has("Enum\\Network\\VREDIR"));
    check_bystanders();
}

/* an adapter on the open driver, installed by hand: nothing of the device or
 * the network is touched; the file, the INFs and the record are */
static void test_kept(int locked)
{
    int i;
    computer(locked ? "open by hand, file in use" : "open by hand", OPEN_HAND, OPEN_HAND, 1);
    if (locked) {
        fake_file_lock(SYS "W98ATH.SYS", 1);
        fake_file_lock(SYS "W98ALC.SYS", 1);
    }
    fake_reg_dump("Enum", before, sizeof(before));
    fake_reg_dump("System", before + strlen(before), 100000);
    CHECK(setup_runs(0, 0) == 2);
    CHECK(!strcmp(results[0], "installed") && !strcmp(results[1], "installed"));
    fake_reg_dump("Enum", after, sizeof(after));
    fake_reg_dump("System", after + strlen(after), 100000);
    CHECK(!strcmp(before, after));          /* every device, binding and driver key as it was */
    for (i = 0; i < 2; i++) {
        const struct card *c = &cards[i];
        char hd[100], id[200];
        sprintf(hd, "NET98%s", c->inf);
        sprintf(id, ", PCI\\%s\r\n", c->id);
        check_open_files(c, !locked);
        check_record(c);
        /* the copy Have Disk made, which the driver key names (InfPath):
         * still there, and now as Setup writes an INF */
        CHECK(has(OTHER, hd) && !strstr(text_of(OTHER, hd), "CopyFiles") && strstr(text_of(OTHER, hd), id));
        if (locked) {
            char to[MAX_PATH], from[MAX_PATH];
            sprintf(to, SYS "%s", c->sys);
            strcpy(from, to);
            strcpy(strrchr(from, '.'), ".NEW");
            CHECK(strstr(text_of(SYS, c->sys), "by hand") && at_restart(to, from) && need_reboot);
        }
    }
    check_bystanders();
    CHECK(strstr(text_of("C:\\", "AUTOEXEC.BAT"), "REM [L1C98] ") != 0);
    windows_restarts();
    CHECK(strstr(text_of(SYS, "W98ATH.SYS"), "of this release") && strstr(text_of(SYS, "W98ALC.SYS"), "of this release"));
    CHECK(!has(SYS, "W98ATH.NEW") && !has(SYS, "W98ALC.NEW"));
    fake_reg_dump("", before, sizeof(before));
    CHECK(setup_runs(0, 0) == 0);
    fake_reg_dump("", after, sizeof(after));
    CHECK(!strcmp(before, after));

    /* an older build's provider text is put right; nothing else changes */
    computer("open by hand, older provider text", OPEN_HAND, OPEN_SETUP, 1);
    fake_reg_set(CLS "Net\\0001", "ProviderName", "win98-net test build");
    fake_reg_set(REC "Bluetooth", "Version", VERSION);
    fake_reg_set(CLS "Bluetooth\\0000", "InfPath", "W98BT.INF");
    fake_reg_set(CLS "Bluetooth\\0000", "ProviderName", "old text");
    fake_reg_set("Enum\\USB\\VID_044E&PID_3017\\0", "Driver", "Bluetooth\\0000");
    CHECK(setup_runs(0, 0) == 1);
    CHECK(!strcmp(fake_reg_get(CLS "Net\\0001", "ProviderName"), "NET98"));
    CHECK(!strcmp(fake_reg_get(CLS "Net\\0002", "ProviderName"), "NET98"));
    CHECK(!strcmp(fake_reg_get(CLS "Bluetooth\\0000", "ProviderName"), PROVIDER));
    CHECK(!strcmp(fake_reg_get(CLS "Net\\0000", "ProviderName"), "Microsoft"));

    /* installed by hand on a computer Setup never ran on: no record, so the
     * driver is adopted, and offered and installed as an update */
    computer("open by hand, no record", OPEN_HAND, OPEN_HAND, 1);
    RegDeleteKeyA(HKEY_LOCAL_MACHINE, "Software\\VAIO98");
    fixes_refresh_files();
    scan_devices();
    drivers_adopt(&scan, "pre-1.0");
    CHECK(!strcmp(fake_reg_get(REC "WiFi", "Version"), "pre-1.0") && !strcmp(fake_reg_get(REC "WiFi", "Sys"), "W98ATH.SYS"));
    CHECK(!strcmp(fake_reg_get(REC "Ethernet", "Sys"), "W98ALC.SYS"));
    CHECK(has(SYS, "W98ATH.SYS") && has(OTHER, "NET98W98ATH.INF"));     /* adopting installs and removes nothing */
    fake_reg_dump("Enum", before, sizeof(before));
    CHECK(setup_runs(0, 0) == 2);
    fake_reg_dump("Enum", after, sizeof(after));
    CHECK(!strcmp(before, after) && !strcmp(fake_reg_get(REC "WiFi", "Version"), VERSION));
    /* somebody else's driver in use is not adopted as ours: it is to be replaced */
    computer("foreign, adopt", FOREIGN, FOREIGN, 1);
    scan_devices();
    drivers_adopt(&scan, "pre-1.0");
    CHECK(!fake_reg_has(REC "WiFi") && !fake_reg_has(REC "Ethernet"));
}

/* what else the install path decides */
static void test_details(void)
{
    /* only what is ticked: the Ethernet row unticked leaves the port and its old driver alone */
    computer("Wi-Fi only", FOREIGN, FOREIGN, 1);
    fake_reg_dump("Enum\\" ETH_DEV, before, 60000);
    fake_reg_dump(REC "Ethernet", before + strlen(before), 60000);
    CHECK(setup_runs(FX_WIFI, 0) == 1);
    fake_reg_dump("Enum\\" ETH_DEV, after, 60000);
    fake_reg_dump(REC "Ethernet", after + strlen(after), 60000);
    CHECK(!strcmp(before, after) && has(SYS, cards[1].foreign_sys) && has(OTHER, cards[1].foreign_inf) &&
          !has(OTHER, "W98ALC.INF"));
    CHECK(!has(SYS, "W98ALC.SYS") && fake_reg_has(CLS "Net\\0002") && fake_reg_has("Enum\\Network\\MSTCP\\0002"));
    CHECK(!strstr(text_of("C:\\", "AUTOEXEC.BAT"), "REM"));     /* that belongs to the Ethernet driver */
    check_removed(&cards[0], 1);
    /* Setup started again before the restart: the card has no entry, so
     * nothing is planned for it, and the INF that waits for Windows keeps
     * the card's full id */
    CHECK(setup_runs(FX_WIFI, 0) == 0);
    check_open_files(&cards[0], 1);

    /* the new file cannot be written at all: nothing is taken away */
    computer("no room for the driver", FOREIGN, FOREIGN, 1);
    fake_file_put(SYS "W98ATH.SYS", "x", 1);
    fake_file_put(SYS "W98ATH.NEW", "x", 1);
    fake_file_lock(SYS "W98ATH.SYS", 1);
    fake_file_lock(SYS "W98ATH.NEW", 1);
    fake_reg_dump("", before, sizeof(before));
    CHECK(setup_runs(FX_WIFI, 0) == 0 && strstr(results[0], "could not be copied"));
    fake_reg_set("Software\\VAIO98", "Version", "0.9");
    fake_reg_dump("", after, sizeof(after));
    CHECK(!strcmp(before, after) && has(SYS, cards[0].foreign_sys) && has(OTHER, cards[0].foreign_inf));

    /* a Bindings value somewhere else that names a component which went
     * with the adapter is taken out; one that names a component still there stays */
    computer("a binding left pointing nowhere", FOREIGN, OPEN_SETUP, 1);
    fake_reg_set("Enum\\Network\\VSERVER\\0000", "Class", "NetService");
    fake_reg_set("Enum\\Network\\VSERVER\\0000", "Driver", "NetService\\0000");
    fake_reg_set("Enum\\Network\\VSERVER\\0000\\Bindings", "MSTCP\\0001", "");
    fake_reg_set("Enum\\Network\\VSERVER\\0000\\Bindings", "MSTCP\\0002", "");
    CHECK(setup_runs(0, 0) == 1);
    fake_reg_dump("Enum\\Network\\VSERVER", after, sizeof(after));
    CHECK(!strstr(after, "MSTCP\\0001 =") && strstr(after, "MSTCP\\0002 =") && fake_reg_has("Enum\\Network\\MSTCP\\0002"));

    /* a Bindings value without a name (a damaged registry) names no
     * component: the adapter goes, Enum\Network as a whole does not */
    computer("a binding without a name", FOREIGN, OPEN_SETUP, 1);
    fake_reg_set("Enum\\" WIFI_DEV "\\Bindings", "", "");
    fake_reg_set("Enum\\Network\\MSTCP\\0001\\Bindings", "", "");
    CHECK(setup_runs(0, 0) == 1);
    check_removed(&cards[0], 1);
    CHECK(fake_reg_has("Enum\\Network\\MSTCP\\0002") && fake_reg_has("Enum\\Network\\VREDIR\\0000") &&
          fake_reg_has("Enum\\Root\\Net\\0000") && fake_reg_has("Enum\\" ETH_DEV));
    device_remove("");
    device_remove("Network");
    device_remove("Network\\");
    device_remove("Network\\MSTCP\\");
    CHECK(fake_reg_has("Enum\\Network\\MSTCP\\0002") && fake_reg_has("Enum\\Root\\Net\\0000"));

    /* a working card on the open driver whose INF copy has another name:
     * the copy its driver key names is not deleted under it */
    computer("open, set up from an INF with another name", OPEN_HAND, OPEN_SETUP, 1);
    fake_reg_set(CLS "Net\\0001", "InfPath", "NET98COPY.INF");
    inf_file("NET98COPY.INF", "PCI\\VEN_168C&DEV_002B", "w98ath.sys");
    fake_reg_dump("Enum", before, sizeof(before));
    CHECK(setup_runs(0, 0) == 1 && !strcmp(results[0], "installed"));
    fake_reg_dump("Enum", after, sizeof(after));
    CHECK(!strcmp(before, after) && has(OTHER, "NET98COPY.INF") && !has(OTHER, "NET98W98ATH.INF"));
    CHECK(!strstr(text_of(OTHER, "NET98COPY.INF"), "CopyFiles"));

    /* a read-only copy of our INF is deleted all the same */
    computer("read-only INF", FOREIGN, OPEN_SETUP, 1);
    inf_file("NET98W98ATH.INF", "PCI\\VEN_168C&DEV_002B", "w98ath.sys");
    SetFileAttributesA(OTHER "NET98W98ATH.INF", FILE_ATTRIBUTE_READONLY);
    CHECK(setup_runs(0, 0) == 1 && !has(OTHER, "NET98W98ATH.INF"));

    /* the open driver did not start (Code 10): the card is set up again */
    computer("open, did not start", OPEN_SETUP, OPEN_SETUP, 1);
    scan_devices();
    {
        struct fix f[FIX_MAX];
        char res[300];
        int n;
        devs[0].problem = 10;
        dev_classify(&devs[0]);
        n = plan_fixes(&scan, f, FIX_MAX);
        CHECK(n == 2 && f[0].kind == FX_WIFI && f[0].recommended && f[1].kind == FX_ETH && !f[1].recommended);
        CHECK(fix_apply(&f[0], &scan, res, sizeof(res)) && strstr(res, "Windows installs it"));
        check_removed(&cards[0], 1);
        check_open_files(&cards[0], 1);
        check_index_dropped();
        CHECK(fake_reg_has("Enum\\" ETH_DEV));
    }
}

/* serial ports that are not there hold the Wi-Fi card's IRQ (wifi.c) */
static void test_ports(void)
{
    computer("phantom serial ports", FOREIGN, OPEN_SETUP, 1);
    fake_reg_set("Enum\\Root\\*PNP0501\\0000", "HardwareID", "*PNP0501");
    fake_reg_set("Enum\\Root\\*PNP0501\\0000", "Class", "Ports");
    fake_reg_set("Enum\\Root\\*PNP0501\\0000", "Driver", "Ports\\0000");
    fake_reg_set("Enum\\Root\\Ports\\0001", "HardwareID", "*PNP0500");
    fake_reg_set("Enum\\Root\\Ports\\0001", "Class", "Ports");
    fake_reg_set("Enum\\Root\\Ports\\0001", "Driver", "Ports\\0001");
    fake_reg_set(CLS "Ports\\0000", "DriverDesc", "Communications Port");
    fake_reg_set(CLS "Ports\\0001", "DriverDesc", "Communications Port");
    /* a port the BIOS reports is real: not under Enum\Root, not touched */
    fake_reg_set("Enum\\BIOS\\*PNP0501\\0D", "HardwareID", "*PNP0501");
    fake_reg_set("Enum\\BIOS\\*PNP0501\\0D", "Driver", "Ports\\0002");
    fake_reg_set(CLS "Ports\\0002", "DriverDesc", "Communications Port");
    fake_reg_set("Enum\\Root\\*PNP0400\\0000", "HardwareID", "*PNP0400");   /* a printer port */
    need_reboot = 0;
    CHECK(setup_runs(0, 0) == 1);
    CHECK(!fake_reg_has("Enum\\Root\\*PNP0501") && !fake_reg_has("Enum\\Root\\Ports") && need_reboot);
    CHECK(!fake_reg_has(CLS "Ports\\0000") && !fake_reg_has(CLS "Ports\\0001"));
    CHECK(fake_reg_has("Enum\\BIOS\\*PNP0501\\0D") && fake_reg_has(CLS "Ports\\0002"));
    CHECK(fake_reg_has("Enum\\Root\\*PNP0400\\0000") && fake_reg_has("Enum\\Root\\Net\\0000"));
    check_bystanders();
    /* no such ports: nothing to do, no restart asked for on their account */
    computer("no phantom ports", OPEN_SETUP, OPEN_SETUP, 1);
    wifi_free_irq();
    CHECK(!need_reboot);
}

/* a full uninstall, from every state: the adapters go as Device Manager's
 * Remove takes them, with every file and INF of our drivers */
static void test_uninstall(const char *name, int wifi, int eth, int upgrade_first)
{
    static char dial0[200000], dial1[200000];
    int i;
    computer(name, wifi, eth, 1);
    /* a line an earlier Setup marked, on a computer whose record does not say so */
    file("C:\\", "AUTOEXEC.BAT", "@ECHO OFF\r\nREM [L1C98] C:\\WINDOWS\\NET START\r\nSET X=1\r\n");
    if (upgrade_first) {
        setup_runs(0, 0);
        windows_restarts();
    }
    dump_dialup(dial0);
    scan_devices();
    drivers_adopt(&scan, VERSION);          /* as do_uninstall does first */
    drivers_uninstall();
    uninstalled = 1;
    for (i = 0; i < 2; i++) {
        const struct card *c = &cards[i];
        char hd[100], k[300];
        int st = i ? eth : wifi;
        sprintf(hd, "NET98%s", c->inf);
        sprintf(k, "Enum\\PCI\\%s", c->id);
        if (st == FOREIGN && !upgrade_first) {      /* never ours: stays */
            CHECK(fake_reg_has(k) && has(SYS, c->foreign_sys) && has(OTHER, c->foreign_inf));
            continue;
        }
        if (st == NONE && !upgrade_first) {
            CHECK(fake_reg_has(k));
            continue;
        }
        CHECK(!fake_reg_has(k));
        CHECK(!has(SYS, c->sys));
        CHECK(!has(OTHER, c->inf) && !has(OTHER, hd));
        CHECK(only_our_inf_names(c) || st == FOREIGN);
    }
    CHECK(!fake_reg_has("Software\\VAIO98\\Drivers"));
    check_index_dropped();
    check_bystanders();
    dump_dialup(dial1);
    CHECK(!strcmp(dial0, dial1) && fake_reg_has(CLS "NetClient\\0000"));
    CHECK(!strcmp(text_of("C:\\", "AUTOEXEC.BAT"), "@ECHO OFF\r\nC:\\WINDOWS\\NET START\r\nSET X=1\r\n"));
    /* Windows finds the adapters again and has no INF of ours for them */
    if (wifi != FOREIGN && eth != FOREIGN && (upgrade_first || (wifi != NONE && eth != NONE))) {
        windows_restarts();
        CHECK(!taken[0][0] && !taken[1][0]);
        CHECK(!fake_reg_has(CLS "Net\\0001") && !fake_reg_has(CLS "Net\\0002"));
    }
}

static char *slurp_crlf(const char *path, unsigned *len)
{
    FILE *fp = fopen(path, "rb");
    char *b;
    int c, last = 0;
    unsigned n = 0;
    if (!fp) {
        printf("cannot read %s\n", path);
        exit(2);
    }
    b = malloc(70000);
    while ((c = fgetc(fp)) != EOF && n < 69990) {
        if (c == '\n' && last != '\r')
            b[n++] = '\r';
        b[n++] = (char)(last = c);
    }
    fclose(fp);
    b[n] = 0;
    *len = n;
    return b;
}

int main(int argc, char **argv)
{
    if (argc != 3) {
        printf("usage: test_drvinst W98ATH.INF W98ALC.INF\n");
        return 2;
    }
    inf_text[0] = slurp_crlf(argv[1], &inf_size[0]);
    inf_text[1] = slurp_crlf(argv[2], &inf_size[1]);

    test_replaced("no driver", NONE);
    test_replaced("foreign driver", FOREIGN);
    test_shared_client();
    test_kept(0);
    test_kept(1);
    test_details();
    test_ports();
    test_uninstall("uninstall: open by Setup", OPEN_SETUP, OPEN_SETUP, 0);
    test_uninstall("uninstall: open by hand", OPEN_HAND, OPEN_HAND, 0);
    test_uninstall("uninstall: after replacing a foreign driver", FOREIGN, FOREIGN, 1);
    test_uninstall("uninstall: foreign drivers, never ours", FOREIGN, FOREIGN, 0);
    test_uninstall("uninstall: no drivers", NONE, NONE, 0);

    if (fails) {
        printf("%d FAILED\n", fails);
        return 1;
    }
    printf("driver install tests: ok\n");
    return 0;
}

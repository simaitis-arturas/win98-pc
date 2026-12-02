/* test_drvplan.c - the drivers planned for a scan shaped like the VAIO's report */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "drvplan.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static struct dev devs[24];
static int nd;

static struct dev *mk(const char *key, const char *desc, const char *cls, const char *drv_desc, unsigned long problem)
{
    struct dev *d = &devs[nd++];
    memset(d, 0, sizeof(*d));
    d->present = 1;
    strcpy(d->key, key);
    strcpy(d->desc, desc);
    strcpy(d->cls, cls);
    strcpy(d->drv_desc, drv_desc);
    if (drv_desc[0]) {
        strcpy(d->driver, "X\\0000");
        d->has_driver_key = 1;
    }
    d->problem = problem;
    return d;
}

static int find(struct fix *f, int n, int kind, const char *in_title)
{
    int i;
    for (i = 0; i < n; i++)
        if (f[i].kind == kind && strstr(f[i].title, in_title))
            return i;
    return -1;
}

/* ---- the two network adapters ---- */

static const char WIFI_KEY[] = "PCI\\VEN_168C&DEV_002B&SUBSYS_E034105B&REV_01\\BUS_02&DEV_00&FUNC_00";
static const char ETH_KEY[] = "PCI\\VEN_1969&DEV_1062&SUBSYS_9064104D&REV_C0\\BUS_02&DEV_00&FUNC_00";

/* an adapter as the scan gives it: no driver (Code 28) when vxds is 0, else
 * a Net device whose driver key names that file */
static void adapter(struct dev *d, const char *key, const char *vxds, const char *desc)
{
    memset(d, 0, sizeof(*d));
    d->present = 1;
    strcpy(d->key, key);
    if (!vxds) {
        strcpy(d->desc, "PCI Network Controller");
        d->problem = 28;
    } else {
        strcpy(d->desc, desc);
        strcpy(d->drv_desc, desc);
        strcpy(d->cls, "Net");
        strcpy(d->driver, "Net\\0001");
        d->has_driver_key = 1;
        strcpy(d->vxds, vxds);
    }
    dev_classify(d);
}

/* the plan for one adapter alone: the number of fixes, the first in *f */
static int plan1(struct dev *d, struct fix *f)
{
    struct scan_result r;
    struct fix all[FIX_MAX];
    int n;
    memset(&r, 0, sizeof(r));
    r.devs = d;
    r.count = 1;
    n = plan_fixes(&r, all, FIX_MAX);
    if (n > 0)
        *f = all[0];
    return n;
}

static void test_net_plan(void)
{
    static const struct {
        int kind;
        const char *key, *open, *desc;
    } t[2] = {
        { FX_WIFI, WIFI_KEY, "w98ath.sys", "Atheros AR9285 Wi-Fi NET98" },
        { FX_ETH, ETH_KEY, "w98alc.sys", "Atheros AR8132 Ethernet NET98" },
    };
    struct dev d;
    struct fix f;
    int i;
    for (i = 0; i < 2; i++) {
        const struct net_adapter *a = net_adapter_kind(t[i].kind);
        CHECK(a != 0 && a->kind == t[i].kind);
        if (!a)
            continue;

        /* no driver: ours, ticked, and the device will be set up by Windows */
        adapter(&d, t[i].key, 0, 0);
        CHECK(net_adapter_of(&d) == a && net_driver(a, &d) == NET_NO_DRIVER && !net_keep(a, &d));
        CHECK(plan1(&d, &f) == 1 && f.kind == t[i].kind && f.want && !f.installed);
        CHECK(!strstr(f.title, "replaces") && !strstr(f.title, "again") && strstr(f.detail, a->sys));

        /* a foreign driver: replaced */
        adapter(&d, t[i].key, i ? "" : "ar5211.sys", i ? "AR8132 Fast Ethernet (NDIS2)" : "Some Vendor WLAN");
        strcpy(d.provider, "NDIS2INFER by Oerg866");
        CHECK(net_driver(a, &d) == NET_FOREIGN && !net_keep(a, &d));
        /* ... and with a problem (Code 10): replaced all the same */
        d.problem = 10;
        dev_classify(&d);
        CHECK(net_driver(a, &d) == NET_FOREIGN && plan1(&d, &f) == 1 && f.want && strstr(f.title, "another driver"));
        CHECK(plan1(&d, &f) == 1 && f.kind == t[i].kind && f.want && !f.installed);
        CHECK(strstr(f.title, "another driver") && strstr(f.detail, d.desc));

        /* the open driver, working (set up by Setup or by hand, whatever its
         * provider text): ours; offered again, not ticked, and kept */
        adapter(&d, t[i].key, t[i].open, t[i].desc);
        strcpy(d.provider, "NET98");
        strcpy(d.inf, i ? "NET98W98ALC.INF" : "NET98W98ATH.INF");
        CHECK(net_driver(a, &d) == NET_OPEN && net_keep(a, &d));
        CHECK(plan1(&d, &f) == 1 && f.kind == t[i].kind && f.installed && !f.want && !f.recommended);
        CHECK(strstr(f.detail, "is not set up again"));
        strcpy(d.provider, "win98-net test build");
        d.vxds[0] = 'W';                    /* "W98ath.sys" */
        CHECK(net_keep(a, &d) && plan1(&d, &f) == 1 && f.installed && !f.want);

        /* the open driver that did not start (Code 10), is disabled, or whose
         * file is gone: set up again, the device is not kept */
        adapter(&d, t[i].key, t[i].open, t[i].desc);
        d.problem = 10;
        dev_classify(&d);
        CHECK(net_driver(a, &d) == NET_OPEN && !net_keep(a, &d));
        CHECK(plan1(&d, &f) == 1 && f.kind == t[i].kind && f.want && !f.installed && strstr(f.title, "again"));
        adapter(&d, t[i].key, t[i].open, t[i].desc);
        d.problem = 22;
        dev_classify(&d);
        CHECK(d.verdict == V_DISABLED && !net_keep(a, &d) && plan1(&d, &f) == 1 && f.want);
        adapter(&d, t[i].key, t[i].open, t[i].desc);
        strcpy(d.missing, a->sys);
        dev_classify(&d);
        CHECK(d.verdict == V_MISSING_FILE && !net_keep(a, &d) && plan1(&d, &f) == 1 && f.want);

        /* Safe Mode starts no adapter, so none is present: nothing is planned
         * and nothing counts as working, whichever driver the registry names
         * (Setup itself refuses to run in Safe Mode) */
        adapter(&d, t[i].key, t[i].open, t[i].desc);
        d.present = 0;
        dev_classify(&d);
        CHECK(plan1(&d, &f) == 0 && !net_keep(a, &d));
        adapter(&d, t[i].key, 0, 0);
        d.present = 0;
        dev_classify(&d);
        CHECK(plan1(&d, &f) == 0);
    }
    {   /* both adapters on other drivers: one fix each */
        struct dev two[2];
        struct scan_result r;
        struct fix all[FIX_MAX];
        memset(&r, 0, sizeof(r));
        adapter(&two[0], WIFI_KEY, "athw.sys", "Atheros AR9285 802.11b/g/n WiFi Adapter");
        adapter(&two[1], ETH_KEY, "l1c98.sys", "Atheros AR8132 PCI-E Fast Ethernet Controller");
        r.devs = two;
        r.count = 2;
        CHECK(plan_fixes(&r, all, FIX_MAX) == 2 && all[0].kind == FX_WIFI && all[0].dev == 0 &&
              all[1].kind == FX_ETH && all[1].dev == 1 && all[0].want && all[1].want);
    }
    {   /* other cards are not these adapters: other Atheros chips (AR9280,
         * AR5418) get no driver from Setup */
        adapter(&d, "PCI\\VEN_168C&DEV_002A&SUBSYS_0200168C&REV_01\\BUS_02&DEV_00&FUNC_00", "athw.sys", "AR9280");
        CHECK(net_adapter_of(&d) == 0 && plan1(&d, &f) == 0);
        adapter(&d, "PCI\\VEN_1969&DEV_1063&SUBSYS_9064104D&REV_C0\\BUS_02&DEV_00&FUNC_00", 0, 0);
        CHECK(net_adapter_of(&d) == 0);
    }
}

/* the files of INF\OTHER: which are ours to replace, keep or delete */
static void test_net_infs(void)
{
    const struct net_adapter *w = net_adapter_kind(FX_WIFI), *e = net_adapter_kind(FX_ETH);
    static const char closed_wifi[] =
        "[Version]\r\nSignature=\"$CHICAGO$\"\r\n[Atheros]\r\n"
        "%Desc.30AB% = ATH.30A1, PCI\\VEN_168C&DEV_002B\r\n"
        "[ATH.base.reg]\r\nHKR, ,                  DeviceVxDs,       0, \"athw.sys\"\r\n";
    static const char open_wifi[] =
        "; takes the place of the Atheros driver (ATHW.SYS) on the card\r\n"
        "[Devices]\r\n%Desc% = W98ATH, PCI\\VEN_168C&DEV_002B\r\n"
        "[W98ATH.reg]\r\nHKR, , DeviceVxDs, 0, \"w98ath.sys\"\r\n";
    static const char athf[] =
        "[Devices]\n%Desc% = W98ATHF, PCI\\VEN_168C&DEV_002B\nHKR, , DeviceVxDs, 0, \"w98athf.sys\"\n";
    static const char foreign[] =
        "[Mfg]\r\n%x% = Inst, PCI\\VEN_168C&DEV_002B\r\nHKR, , DeviceVxDs, 0, \"ar5211.sys\"\r\n";
    static const char other_card[] =
        "[Mfg]\r\n%x% = Inst, PCI\\VEN_168C&DEV_0013\r\nHKR, , DeviceVxDs, 0, \"athw.sys\"\r\n";
    static const char closed_eth[] =
        "%Desc.L2c% = L1C.ndi, PCI\\VEN_1969&DEV_1062&SUBSYS_9064104D&REV_C0\r\n"
        "HKR, ,                  DeviceVxDs,       0, \"l1c98.sys\"\r\n";
#define ROLE(a, name, text) net_inf_role(a, name, text, (unsigned)strlen(text))
    /* by name: our INF, a Have Disk copy of it ("<provider><name>") */
    CHECK(ROLE(w, "W98ATH.INF", open_wifi) == INF_OURS);
    CHECK(ROLE(w, "w98ath.inf", "") == INF_OURS);
    CHECK(ROLE(w, "NET98W98ATH.INF", open_wifi) == INF_COPY);
    CHECK(ROLE(w, "win98-net open driverw98ath.inf", "") == INF_COPY);
    CHECK(ROLE(w, "ATHW98.INF", closed_wifi) == INF_OTHER);
    CHECK(ROLE(w, "athw98.inf", "") == INF_OTHER);
    CHECK(ROLE(w, "NETATH98.INF", "") == INF_OTHER);
    CHECK(ROLE(w, "Atheros (Win98 SE port)NETATH98.INF", closed_wifi) == INF_OTHER);
    CHECK(ROLE(w, "Atheros (Win98 SE port)ATHW98.INF", "") == INF_OTHER);
    CHECK(ROLE(w, "W98ATHF.INF", athf) == INF_OTHER);
    CHECK(ROLE(w, "NET98W98ATHF.INF", "") == INF_OTHER);
    CHECK(ROLE(e, "W98ALC.INF", "") == INF_OURS);
    CHECK(ROLE(e, "NET98W98ALC.INF", "") == INF_COPY);
    CHECK(ROLE(e, "L1C98.INF", closed_eth) == INF_OTHER);
    CHECK(ROLE(e, "Atheros (Win98 SE port)L1C98.INF", "") == INF_OTHER);
    /* by what it installs, under a name of its own; the closed Atheros
     * drivers' INFs and a second build's are somebody else's */
    CHECK(ROLE(w, "OEM3.INF", closed_wifi) == INF_OTHER);
    CHECK(ROLE(w, "OEM4.INF", athf) == INF_OTHER);
    CHECK(ROLE(w, "MYTEST.INF", open_wifi) == INF_COPY);    /* ATHW.SYS in its comment does not matter */
    CHECK(ROLE(e, "OEM5.INF", closed_eth) == INF_OTHER);
    /* not ours: a stranger's driver for the card, the same file for another
     * card, the other adapter's INFs, Windows' and other devices' INFs */
    CHECK(ROLE(w, "NETAR.INF", foreign) == INF_OTHER);
    CHECK(ROLE(w, "OEM6.INF", other_card) == INF_OTHER);
    CHECK(ROLE(w, "L1C98.INF", closed_eth) == INF_OTHER);
    CHECK(ROLE(e, "ATHW98.INF", closed_wifi) == INF_OTHER);
    CHECK(ROLE(e, "W98ATH.INF", open_wifi) == INF_OTHER);
    CHECK(ROLE(w, "W98ALC.INF", "") == INF_OTHER);
    CHECK(ROLE(w, "W98BT.INF", "") == INF_OTHER);
    CHECK(ROLE(w, "RICOHSD.INF", "") == INF_OTHER);
    CHECK(ROLE(w, "ATH.INF", "") == INF_OTHER);
    CHECK(net_inf_role(w, "UNREAD.INF", 0, 0) == INF_OTHER);    /* a file that could not be read */
    CHECK(net_inf_role(w, "ATHW98.INF", 0, 0) == INF_OTHER);
#undef ROLE
}

static char *slurp(const char *path, unsigned *len)
{
    FILE *fp = fopen(path, "rb");
    char *b;
    long n;
    if (!fp)
        return 0;
    fseek(fp, 0, SEEK_END);
    n = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    b = malloc((size_t)n + 1);
    *len = (unsigned)fread(b, 1, (size_t)n, fp);
    b[*len] = 0;
    fclose(fp);
    return b;
}

static int count(const char *hay, const char *needle)
{
    int n = 0;
    for (; (hay = strstr(hay, needle)) != 0; hay++)
        n++;
    return n;
}

/* the INF as Setup writes it to INF\OTHER */
static void test_net_inf_prepare(void)
{
    const struct net_adapter *w = net_adapter_kind(FX_WIFI), *e = net_adapter_kind(FX_ETH);
    static const char in[] =
        "; W98ATH.INF, for PCI\\VEN_168C&DEV_002B\r\n"
        "[Devices]\r\n"
        "%Desc% = W98ATH, PCI\\VEN_168C&DEV_002B\r\n"
        "[W98ATH]\r\n"
        "AddReg    = W98ATH.reg\r\n"
        "CopyFiles = W98ATH.files\r\n"
        "[W98ATH.reg]\r\n"
        "HKR, Ndi,               DeviceID,         0, \"PCI\\VEN_168C&DEV_002B\"\r\n"
        "[W98ATH.ndis3]\r\n"
        "  copyfiles=W98ATH.files\r\n"
        "[W98ATH.files]\r\n"
        "w98ath.sys\r\n";
    static const char want[] =
        "; W98ATH.INF, for PCI\\VEN_168C&DEV_002B\r\n"
        "[Devices]\r\n"
        "%Desc% = W98ATH, PCI\\VEN_168C&DEV_002B&SUBSYS_E034105B&REV_01\r\n"
        "%Desc% = W98ATH, PCI\\VEN_168C&DEV_002B\r\n"
        "[W98ATH]\r\n"
        "AddReg    = W98ATH.reg\r\n"
        "[W98ATH.reg]\r\n"
        "HKR, Ndi,               DeviceID,         0, \"PCI\\VEN_168C&DEV_002B\"\r\n"
        "[W98ATH.ndis3]\r\n"
        "[W98ATH.files]\r\n"
        "w98ath.sys\r\n";
    static const char *const ids[] = {
        "PCI\\VEN_168C&DEV_002B&SUBSYS_E034105B&REV_01",
        "PCI\\VEN_168C&DEV_002B",                  /* the short id itself: not repeated */
        "PCI\\VEN_168C&DEV_002A&SUBSYS_E034105B",  /* another card */
        "PCI\\VEN_168C&DEV_002BX&SUBSYS_1",        /* not this id either */
    };
    char out[2048];
    unsigned n;
    n = net_inf_prepare(w, in, (unsigned)strlen(in), out, sizeof(out), ids, 4);
    CHECK(n == strlen(want) && !memcmp(out, want, n));
    /* no id known: only the CopyFiles lines go */
    n = net_inf_prepare(w, in, (unsigned)strlen(in), out, sizeof(out), 0, 0);
    out[n] = 0;
    CHECK(n && count(out, "= W98ATH, PCI") == 1 && !strstr(out, "opy"));
    /* the other adapter's id is not in this INF: nothing is added */
    {
        static const char *const eth_id[] = { "PCI\\VEN_1969&DEV_1062&SUBSYS_9064104D&REV_C0" };
        n = net_inf_prepare(e, in, (unsigned)strlen(in), out, sizeof(out), eth_id, 1);
        out[n] = 0;
        CHECK(n && !strstr(out, "1969"));
    }
    {   /* a model line that ends the INF without a line end, blanks after it */
        static const char last[] = "[Devices]\r\n%D% = W98ATH, PCI\\VEN_168C&DEV_002B  ";
        n = net_inf_prepare(w, last, (unsigned)strlen(last), out, sizeof(out), ids, 1);
        out[n] = 0;
        CHECK(!strcmp(out, "[Devices]\r\n%D% = W98ATH, PCI\\VEN_168C&DEV_002B&SUBSYS_E034105B&REV_01\r\n"
                           "%D% = W98ATH, PCI\\VEN_168C&DEV_002B  "));
    }
    /* too small a buffer: 0, never a cut INF */
    CHECK(net_inf_prepare(w, in, (unsigned)strlen(in), out, 100, ids, 1) == 0);
    CHECK(net_inf_prepare(w, in, (unsigned)strlen(in), out, (unsigned)strlen(want) - 1, ids, 1) == 0);
    CHECK(net_inf_prepare(w, in, (unsigned)strlen(in), out, (unsigned)strlen(want), ids, 1) == strlen(want));
}

/* The INFs the release really ships (win98-net's, given on the command line, with
 * LF or CRLF line ends): each is taken for its adapter's own, and comes out
 * with the VAIO's full id on a model line of its own and without CopyFiles. */
static void test_shipped_inf(const char *path)
{
    static const char *const exact[2] = { "PCI\\VEN_168C&DEV_002B&SUBSYS_E034105B&REV_01",
                                          "PCI\\VEN_1969&DEV_1062&SUBSYS_9064104D&REV_C0" };
    static char out[32768];
    unsigned len, n;
    char *in = slurp(path, &len), *p, line[200];
    const char *base = strrchr(path, '/') ? strrchr(path, '/') + 1 : path;
    int i, found = 0;
    CHECK(in != 0);
    if (!in)
        return;
    for (i = 0; i < NET_ADAPTERS; i++) {
        const struct net_adapter *a = net_adapter(i);
        if (net_inf_role(a, base, in, len) != INF_OURS) {
            CHECK(net_inf_role(a, base, in, len) == INF_OTHER);
            continue;
        }
        found++;
        /* under another name it is still known, by the driver file it sets */
        CHECK(net_inf_role(a, "SOMETHING.INF", in, len) == INF_COPY);
        CHECK(len < sizeof(out) - 512);         /* Setup's buffer is this size */
        n = net_inf_prepare(a, in, len, out, sizeof(out) - 1, exact, 2);
        CHECK(n > 0);
        out[n] = 0;
        snprintf(line, sizeof(line), ", %s", exact[i]);
        CHECK(count(out, line) == 1);           /* the full id: one model line */
        p = strstr(out, line);
        if (p)                                  /* and the short one right after it */
            p += strlen(line) + strspn(p + strlen(line), "\r\n");
        snprintf(line, sizeof(line), "%%Desc%% = %.6s, PCI\\%s", a->sys, a->pci);
        CHECK(p && !strncmp(p, line, strlen(line)) && strchr("\r\n", p[strlen(line)]));
        snprintf(line, sizeof(line), "PCI\\%s", a->pci);
        CHECK(count(out, line) == count(in, line) + 1);
        CHECK(count(in, "CopyFiles") == 2 && count(out, "CopyFiles") == 0);
        /* what the INF says of itself: the names Setup and its records go by */
        snprintf(line, sizeof(line), "\"%s\"", a->sys);
        for (p = line; *p; p++)
            if (*p >= 'A' && *p <= 'Z')
                *p += 32;
        CHECK(strstr(out, line) != 0);          /* DeviceVxDs = "w98ath.sys" */
        CHECK(strstr(out, "Provider = \"" PROVIDER_NET "\"") != 0);
    }
    CHECK(found == 1);
    free(in);
}

int main(int argc, char **argv)
{
    struct scan_result r;
    struct orphan o[3];
    struct fix f[FIX_MAX];
    int n, i, k;

    mk("PCI\\VEN_8086&DEV_27DA&SUBSYS_9064104D&REV_02\\BUS_00&DEV_1F&FUNC_03", "PCI System Management Bus", "", "", 28);
    mk("PCI\\VEN_1180&DEV_0592&SUBSYS_9064104D&REV_12\\49F000", "PCI System Peripheral", "", "", 28);
    mk("PCI\\VEN_1180&DEV_0822&SUBSYS_9064104D&REV_22\\48F000", "PCI Card", "", "", 28);
    mk("USB\\VID_04F2&PID_B172\\8USB&ROOT_HUB20", "Unknown Device", "", "", 28);
    mk("PCI\\VEN_8086&DEV_27A6&SUBSYS_9064104D&REV_03\\BUS_00&DEV_02&FUNC_01", "Standard PCI Graphics Adapter",
       "Display", "Standard PCI Graphics Adapter", 0);
    mk("MONITOR\\DEFAULT_MONITOR\\0001", "Default Monitor", "Monitor", "Default Monitor", 0);
    mk("MONITOR\\DEFAULT_MONITOR\\PCI_VEN_8086&DEV_27A6&SUBSYS_9064104D", "Default Monitor", "Monitor", "Default Monitor", 0);
    strcpy(mk("ROOT\\NET\\0000", "Dial-Up Adapter", "Net", "Dial-Up Adapter", 0)->hwid, "*PNP8387");
    mk("PCI\\VEN_168C&DEV_002B\\BUS_03", "Atheros AR9285", "Net", "Atheros AR9285", 0);
    mk("USB\\VID_046D&PID_C077\\INST_0", "USB Human Interface Device", "HID", "USB Human Interface Device", 0)->present = 0;
    mk("MONITOR\\BOX0000\\PCI_VEN_121A&DEV_0005", "Plug and Play Monitor", "Monitor", "Plug and Play Monitor", 0)->present = 0;
    mk("SW\\{8C07DD50}\\DMUSIC", "DirectMusic", "MEDIA", "DirectMusic", 0)->present = 0;
    devs[nd - 1].system = 1;
    /* a device we named before: no fix again */
    strcpy(mk("PCI\\VEN_8086&DEV_27DA&SUBSYS_1111\\X", "Intel SMBus", "System", "Intel SMBus", 0)->provider,
           PROVIDER);
    /* two network clients sharing one driver key that is gone: one repair */
    strcpy(mk("NETWORK\\VREDIR\\0000", "Client for Microsoft Networks", "NetClient", "", 0)->driver, "NetClient\\0000");
    strcpy(mk("NETWORK\\VREDIR\\0002", "Client for Microsoft Networks", "NetClient", "", 0)->driver, "NetClient\\0000");
    for (i = 0; i < nd; i++)
        dev_classify(&devs[i]);

    memset(&r, 0, sizeof(r));
    r.devs = devs;
    r.count = nd;
    memset(o, 0, sizeof(o));
    strcpy(o[0].key, "System\\0011");
    r.orphans = o;
    r.orphan_count = 3;

    n = plan_fixes(&r, f, FIX_MAX);
    CHECK(machine_of(&r)->id == MACHINE_VAIO_VPCW11 && machine_of(&r)->laptop_tools);
    {   /* a computer Setup does not know: drivers by its devices, nothing of one model's */
        struct scan_result none;
        memset(&none, 0, sizeof(none));
        CHECK(machine_of(&none)->id == MACHINE_OTHER && !machine_of(&none)->laptop_tools);
    }

    /* drivers, and proper names for the devices that need none; no removals or repairs */
    k = find(f, n, FX_NAME_ONLY, "SMBus");
    CHECK(k >= 0 && f[k].recommended && f[k].dev == 0);
    k = find(f, n, FX_NAME_ONLY, "secondary display");
    CHECK(k >= 0 && f[k].dev == 4 && strstr(f[k].detail, "monitor entry is removed"));
    {
        int smbus = 0, again = 0;               /* the already-named one: offered again, not ticked */
        for (i = 0; i < n; i++)
            if (f[i].kind == FX_NAME_ONLY && strstr(f[i].title, "SMBus") != 0) {
                smbus += !f[i].installed;
                again += f[i].installed && !f[i].want;
            }
        CHECK(smbus == 1 && again == 1);
    }
    CHECK(find(f, n, FX_RICOH_MS, "Memory Stick") >= 0);
    k = find(f, n, FX_RICOH_SD, "SD card");
    CHECK(k >= 0 && f[k].recommended && f[k].want);
    k = find(f, n, FX_PANEL, "1366x768");
    CHECK(k >= 0 && f[k].dev == 5);
    CHECK(find(f, n, FX_PANEL, "") == k);      /* only the main screen's monitor */
    k = find(f, n, FX_WEBCAM, "camera");
    CHECK(k >= 0 && f[k].want && f[k].dev == 3);
    k = find(f, n, FX_WIFI, "another driver");  /* the Wi-Fi card on some other driver */
    CHECK(k >= 0 && f[k].want && f[k].dev == 8);
    CHECK(n == 8);

    {   /* the first SETUP's SD install (PortDriver, Code 10): repaired; a failing right one: updated */
        struct dev sd[2];
        struct scan_result r2;
        memset(sd, 0, sizeof(sd));
        for (i = 0; i < 2; i++) {
            sd[i].present = 1;
            strcpy(sd[i].key, "PCI\\VEN_1180&DEV_0822&SUBSYS_9064104D&REV_22\\48F000");
            strcpy(sd[i].desc, "Ricoh R5C822 SD Card Reader");
            strcpy(sd[i].cls, "SCSIAdapter");
            strcpy(sd[i].driver, "SCSIAdapter\\0001");
            sd[i].has_driver_key = 1;
            strcpy(sd[i].port, "RICOHSD.MPD");
            sd[i].problem = 10;
        }
        sd[1].port_is_mini = 1;
        memset(&r2, 0, sizeof(r2));
        r2.devs = sd;
        r2.count = 1;
        dev_classify(&sd[0]);
        CHECK(plan_fixes(&r2, f, FIX_MAX) == 1 && f[0].kind == FX_RICOH_SD && strstr(f[0].title, "Update"));
        /* turned off after the startup hang: put back and enabled */
        sd[0].problem = 0;
        sd[0].present = 0;
        sd[0].config_flags = 1;
        dev_classify(&sd[0]);
        CHECK(sd[0].verdict == V_DISABLED && plan_fixes(&r2, f, FIX_MAX) == 1 && f[0].kind == FX_RICOH_SD);
        r2.devs = &sd[1];
        dev_classify(&sd[1]);
        CHECK(plan_fixes(&r2, f, FIX_MAX) == 1 && f[0].kind == FX_RICOH_SD && strstr(f[0].title, "Update"));
        /* working: listed as installed, to be installed again only when ticked */
        sd[1].problem = 0;
        dev_classify(&sd[1]);
        CHECK(plan_fixes(&r2, f, FIX_MAX) == 1 && f[0].kind == FX_RICOH_SD && f[0].installed && !f[0].want);
        sd[1].problem = 10;
        /* the Memory Stick driver failing the same way: updated too */
        strcpy(sd[1].key, "PCI\\VEN_1180&DEV_0592&SUBSYS_9064104D&REV_12\\49F000");
        strcpy(sd[1].port, "RICOHMS.MPD");
        dev_classify(&sd[1]);
        CHECK(plan_fixes(&r2, f, FIX_MAX) == 1 && f[0].kind == FX_RICOH_MS && strstr(f[0].title, "Update"));
    }

    {   /* the Memory Stick reader with only its SYSNUL98.INF name */
        struct dev ms;
        struct scan_result r3;
        memset(&ms, 0, sizeof(ms));
        ms.present = 1;
        strcpy(ms.key, "PCI\\VEN_1180&DEV_0592&SUBSYS_9064104D&REV_12\\49F000");
        strcpy(ms.desc, "Ricoh R5C592 Memory Stick Host Controller (no driver)");
        strcpy(ms.cls, "System");
        strcpy(ms.driver, "System\\0013");
        ms.has_driver_key = 1;
        strcpy(ms.provider, PROVIDER);
        dev_classify(&ms);
        memset(&r3, 0, sizeof(r3));
        r3.devs = &ms;
        r3.count = 1;
        CHECK(plan_fixes(&r3, f, FIX_MAX) == 1 && f[0].kind == FX_RICOH_MS && f[0].want);
    }

    {   /* Wi-Fi is planned like every driver; Bluetooth's setup is offered once, last; neither when ours run */
        struct dev d[4];
        struct scan_result r7;
        int k, nw = 0, nb = 0;
        memset(d, 0, sizeof(d));
        d[0].present = 1; d[0].problem = 28;
        strcpy(d[0].key, "PCI\\VEN_168C&DEV_002B&SUBSYS_E034105B&REV_01\\BUS_02&DEV_00&FUNC_00");
        strcpy(d[0].desc, "PCI Network Controller");
        d[1].present = 1;                           /* the radio, split by the composite driver */
        strcpy(d[1].key, "USB\\VID_044E&PID_3017\\0026433DA1A6");
        strcpy(d[1].desc, "Composite Device"); strcpy(d[1].cls, "USB");
        strcpy(d[1].driver, "USB\\0012"); d[1].has_driver_key = 1; strcpy(d[1].drv_desc, "Composite Device");
        d[2].present = 1; d[2].problem = 28;
        strcpy(d[2].key, "USB\\VID_044E&PID_3017&MI_00\\0000USB");
        strcpy(d[2].compat, "USB\\CLASS_E0&SUBCLASS_01&PROT_01,USB\\CLASS_E0&SUBCLASS_01,USB\\CLASS_E0");
        d[3].present = 1; d[3].problem = 28;        /* another interface of it: not the radio */
        strcpy(d[3].key, "USB\\VID_044E&PID_3017&MI_02\\0002USB");
        strcpy(d[3].compat, "USB\\CLASS_FF&SUBCLASS_FF&PROT_FF");
        for (k = 0; k < 4; k++)
            dev_classify(&d[k]);
        memset(&r7, 0, sizeof(r7));
        r7.devs = d;
        r7.count = 4;
        n = plan_fixes(&r7, f, FIX_MAX);
        for (k = 0; k < n; k++) {
            nw += f[k].kind == FX_WIFI;
            nb += f[k].kind == FX_BT_SETUP;
        }
        CHECK(nw == 1 && nb == 1);
        CHECK(n >= 2 && f[0].kind == FX_WIFI && f[0].dev == 0 && f[n - 1].kind == FX_BT_SETUP && f[n - 1].dev == 1);
        /* both on our drivers: Wi-Fi only to be installed again, no Bluetooth setup */
        d[0].problem = 0; strcpy(d[0].cls, "Net"); strcpy(d[0].driver, "Net\\0001"); d[0].has_driver_key = 1;
        strcpy(d[0].drv_desc, "Atheros AR9285 Wi-Fi NET98"); strcpy(d[0].vxds, "w98ath.sys");
        strcpy(d[1].ntmp, "W98BT.SYS"); strcpy(d[1].cls, "Bluetooth");
        r7.count = 2;
        dev_classify(&d[0]); dev_classify(&d[1]);
        n = plan_fixes(&r7, f, FIX_MAX);
        for (k = 0, nw = 0; k < n; k++)
            nw += (f[k].kind == FX_WIFI && !f[k].installed) || f[k].kind == FX_BT_SETUP;
        CHECK(nw == 0 && n == 1 && f[0].kind == FX_WIFI && f[0].installed && !f[0].want);
    }

    {   /* another laptop's UVC camera: no driver -> ours; someone else's working driver -> left alone;
         * one interface of a composite device -> never */
        struct dev cam[1];
        struct scan_result r6;
        memset(cam, 0, sizeof(cam));
        cam[0].present = 1;
        cam[0].problem = 28;
        strcpy(cam[0].key, "USB\\VID_0C45&PID_62C0\\5&1234");
        strcpy(cam[0].compat, "USB\\CLASS_0E&SUBCLASS_01&PROT_00,USB\\CLASS_0E&SUBCLASS_01,USB\\CLASS_0E");
        strcpy(cam[0].desc, "Unknown Device");
        dev_classify(&cam[0]);
        memset(&r6, 0, sizeof(r6));
        r6.devs = cam;
        r6.count = 1;
        CHECK(strcmp(dev_camera_name(&cam[0]), "USB Video Camera") == 0);
        CHECK(plan_fixes(&r6, f, FIX_MAX) == 1 && f[0].kind == FX_WEBCAM);
        CHECK(strstr(f[0].title, "USB Video Camera") != 0);
        cam[0].problem = 0;
        strcpy(cam[0].cls, "Image");
        strcpy(cam[0].driver, "Image\\0000");
        cam[0].has_driver_key = 1;
        strcpy(cam[0].desc, "Some Vendor Camera");
        strcpy(cam[0].drv_desc, "Some Vendor Camera");
        strcpy(cam[0].ntmp, "VENDOR.SYS");
        dev_classify(&cam[0]);
        CHECK(plan_fixes(&r6, f, FIX_MAX) == 0);
        strcpy(cam[0].key, "USB\\VID_0C45&PID_62C0&MI_00\\5&1234");
        CHECK(dev_camera_name(&cam[0]) == 0);
    }

    {   /* the camera: the old test driver -> install; set up -> nothing; Windows' KS missing -> install */
        struct dev cam[1];
        struct scan_result r5;
        memset(cam, 0, sizeof(cam));
        cam[0].present = 1;
        strcpy(cam[0].key, "USB\\VID_04F2&PID_B172\\5&1234");
        strcpy(cam[0].cls, "Image");
        strcpy(cam[0].driver, "Image\\0000");
        cam[0].has_driver_key = 1;
        strcpy(cam[0].desc, "USB Camera (Chicony, Sony VAIO) - test driver");
        dev_classify(&cam[0]);
        memset(&r5, 0, sizeof(r5));
        r5.devs = cam;
        r5.count = 1;
        n = plan_fixes(&r5, f, FIX_MAX);
        CHECK(find(f, n, FX_WEBCAM, "Chicony USB 2.0 Camera") >= 0 && !strstr(f[0].detail, "Windows may ask"));
        strcpy(cam[0].desc, "Chicony USB 2.0 Camera");
        n = plan_fixes(&r5, f, FIX_MAX);
        CHECK(find(f, n, FX_WEBCAM, "") < 0);
        r5.kscap_missing = 1;
        n = plan_fixes(&r5, f, FIX_MAX);
        k = find(f, n, FX_WEBCAM, "camera");
        CHECK(k >= 0 && strstr(f[k].detail, "KSCAPTUR.INF"));
    }

    {   /* the wired port: another driver -> ours; ours and working -> nothing;
           ours with a problem -> set up again; absent -> nothing */
        struct dev e[1];
        struct scan_result r6;
        memset(e, 0, sizeof(e));
        e[0].present = 1;
        strcpy(e[0].key, "PCI\\VEN_1969&DEV_1062&SUBSYS_9064104D&REV_C0\\BUS_02&DEV_00&FUNC_00");
        strcpy(e[0].desc, "AR8132 Fast Ethernet (NDIS2)");
        strcpy(e[0].cls, "Net");
        strcpy(e[0].driver, "Net\\0002");
        e[0].has_driver_key = 1;
        strcpy(e[0].provider, "NDIS2INFER by Oerg866");
        dev_classify(&e[0]);
        memset(&r6, 0, sizeof(r6));
        r6.devs = e;
        r6.count = 1;
        n = plan_fixes(&r6, f, FIX_MAX);
        CHECK(n == 1 && f[0].kind == FX_ETH && f[0].want && !strstr(f[0].title, "again"));
        strcpy(e[0].desc, "Atheros AR8132 Ethernet NET98");
        strcpy(e[0].vxds, "w98alc.sys");
        n = plan_fixes(&r6, f, FIX_MAX);    /* working: offered again, not ticked */
        CHECK(n == 1 && f[0].kind == FX_ETH && f[0].installed && !f[0].want);
        e[0].problem = 11;
        dev_classify(&e[0]);
        n = plan_fixes(&r6, f, FIX_MAX);
        CHECK(n == 1 && f[0].kind == FX_ETH && f[0].want && !f[0].installed && strstr(f[0].title, "again"));
        e[0].present = 0;
        CHECK(plan_fixes(&r6, f, FIX_MAX) == 0);
    }

    {   /* the card readers' disks get M: and S:, once */
        struct dev disk[3];
        struct scan_result r4;
        memset(disk, 0, sizeof(disk));
        for (i = 0; i < 3; i++) {
            disk[i].present = 1;
            strcpy(disk[i].cls, "DiskDrive");
            strcpy(disk[i].driver, "DiskDrive\\0003");
            disk[i].has_driver_key = 1;
        }
        strcpy(disk[0].key, "SCSI\\RICOH___MEMORY_STICK____0\\MF&CHILD0000&PCI&VEN_1180");
        strcpy(disk[0].desc, "Ricoh Memory Stick");
        strcpy(disk[1].key, "SCSI\\RICOH___SD_CARD_READER__0\\MF&CHILD0000&PCI&VEN_1180");
        strcpy(disk[1].desc, "Ricoh SD Card Reader");
        strcpy(disk[1].letters, "CurrentDriveLetterAssignment=\"S\" UserDriveLetterAssignment=\"SS\"");
        strcpy(disk[2].key, "ESDI\\GENERIC_IDE__DISK_TYPE01_\\X");
        strcpy(disk[2].desc, "GENERIC IDE  DISK TYPE01");
        for (i = 0; i < 3; i++)
            dev_classify(&disk[i]);
        memset(&r4, 0, sizeof(r4));
        r4.devs = disk;
        r4.count = 3;
        n = plan_fixes(&r4, f, FIX_MAX);
        CHECK(n == 2 && f[0].kind == FX_DRIVE_LETTER && f[0].dev == 0 && strstr(f[0].title, "M:") && f[0].want);
        /* the one that has its letter: offered again, not ticked */
        CHECK(f[1].kind == FX_DRIVE_LETTER && f[1].dev == 1 && strstr(f[1].title, "S:") && f[1].installed &&
              !f[1].want);
        CHECK(fix_reader_letter(&disk[1]) == 'S' && fix_reader_letter(&disk[2]) == 0);
    }

    {   /* the touchpad's name: on the VAIO only, once */
        struct dev m[2];
        struct scan_result r8;
        memset(m, 0, sizeof(m));
        m[0].present = m[1].present = 1;
        strcpy(m[0].key, "ACPI\\*PNP0F13\\0");
        strcpy(m[0].desc, "Standard PS/2 Port Mouse");
        strcpy(m[0].drv_desc, "Standard PS/2 Port Mouse");
        strcpy(m[0].cls, "Mouse");
        strcpy(m[0].driver, "Mouse\\0000");
        m[0].has_driver_key = 1;
        strcpy(m[1].key, "PCI\\VEN_8086&DEV_27B9&SUBSYS_9064104D&REV_02\\BUS_00&DEV_1F&FUNC_00");
        strcpy(m[1].desc, "PCI standard ISA bridge");
        strcpy(m[1].drv_desc, "PCI standard ISA bridge");
        strcpy(m[1].cls, "System");
        strcpy(m[1].driver, "System\\0001");
        m[1].has_driver_key = 1;
        dev_classify(&m[0]);
        dev_classify(&m[1]);
        memset(&r8, 0, sizeof(r8));
        r8.devs = m;
        r8.count = 1;                       /* not a VAIO: a PS/2 mouse is a PS/2 mouse */
        CHECK(find(f, plan_fixes(&r8, f, FIX_MAX), FX_TOUCHPAD, "touchpad") < 0);
        r8.count = 2;
        n = plan_fixes(&r8, f, FIX_MAX);
        CHECK(find(f, n, FX_TOUCHPAD, "PS/2 Touchpad") >= 0);
        strcpy(m[0].desc, "PS/2 Touchpad");
        strcpy(m[0].drv_desc, "PS/2 Touchpad");
        n = plan_fixes(&r8, f, FIX_MAX);    /* named: offered again, not ticked */
        k = find(f, n, FX_TOUCHPAD, "touchpad");
        CHECK(n == 1 && k == 0 && f[k].installed && !f[k].want);
        r8.count = 1;
        CHECK(plan_fixes(&r8, f, FIX_MAX) == 0);
    }

    {   /* the panel, once set: offered again, not ticked */
        struct dev mon;
        struct scan_result r9;
        memset(&mon, 0, sizeof(mon));
        mon.present = 1;
        strcpy(mon.key, "MONITOR\\DEFAULT_MONITOR\\0001");
        strcpy(mon.cls, "Monitor");
        strcpy(mon.desc, "Sony VAIO W LCD panel (1366x768)");
        strcpy(mon.drv_desc, "Sony VAIO W LCD panel (1366x768)");
        memset(&r9, 0, sizeof(r9));
        r9.devs = &mon;
        r9.count = 1;
        CHECK(plan_fixes(&r9, f, FIX_MAX) == 1 && f[0].kind == FX_PANEL && f[0].installed && !f[0].want);
    }

    {   /* sound: WDMHDA for an HD Audio controller without a driver; offered again once it runs */
        struct dev au;
        struct scan_result ra;
        memset(&au, 0, sizeof(au));
        au.present = 1;
        au.problem = 28;
        strcpy(au.key, "PCI\\VEN_8086&DEV_27D8&SUBSYS_9064104D&REV_02\\BUS_00&DEV_1B&FUNC_00");
        strcpy(au.desc, "PCI Card");
        dev_classify(&au);
        memset(&ra, 0, sizeof(ra));
        ra.devs = &au;
        ra.count = 1;
        CHECK(plan_fixes(&ra, f, FIX_MAX) == 1 && f[0].kind == FX_AUDIO && f[0].want && !f[0].installed);
        au.problem = 0;
        strcpy(au.cls, "MEDIA");
        strcpy(au.desc, "HD Audio Controller (WDM)");
        strcpy(au.drv_desc, "HD Audio Controller (WDM)");
        strcpy(au.driver, "MEDIA\\0000");
        au.has_driver_key = 1;
        strcpy(au.ntmp, "HDA.sys,sbemul.sys");
        dev_classify(&au);
        CHECK(plan_fixes(&ra, f, FIX_MAX) == 1 && f[0].kind == FX_AUDIO && f[0].installed && !f[0].want);
    }

    {   /* the screen: Velocity9x for the GMA 950 on Standard VGA; offered again once it runs */
        struct dev vg;
        struct scan_result rv;
        memset(&vg, 0, sizeof(vg));
        vg.present = 1;
        strcpy(vg.key, "PCI\\VEN_8086&DEV_27AE&SUBSYS_9064104D&REV_03\\BUS_00&DEV_02&FUNC_00");
        strcpy(vg.cls, "Display");
        strcpy(vg.desc, "Standard PCI Graphics Adapter (VGA)");
        strcpy(vg.drv_desc, "Standard PCI Graphics Adapter (VGA)");
        strcpy(vg.driver, "Display\\0000");
        vg.has_driver_key = 1;
        dev_classify(&vg);
        memset(&rv, 0, sizeof(rv));
        rv.devs = &vg;
        rv.count = 1;
        CHECK(plan_fixes(&rv, f, FIX_MAX) == 1 && f[0].kind == FX_DISPLAY && f[0].want && !f[0].installed);
        strcpy(vg.desc, "Velocity9x Intel GMA 950 (945GSE)");
        strcpy(vg.drv_desc, "Velocity9x Intel GMA 950 (945GSE)");
        dev_classify(&vg);
        CHECK(plan_fixes(&rv, f, FIX_MAX) == 1 && f[0].kind == FX_DISPLAY && f[0].installed && !f[0].want);
    }

    {   /* the hardware version of a USB device */
        char v[8];
        CHECK(usb_revision("USB\\VID_044E&PID_3017&REV_0227,USB\\VID_044E&PID_3017", v) && !strcmp(v, "2.27"));
        CHECK(usb_revision("USB\\VID_04F2&PID_B172&REV_4110", v) && !strcmp(v, "41.10"));
        CHECK(usb_revision("usb\\vid_0781&pid_557d&rev_0100", v) && !strcmp(v, "1.00"));
        CHECK(!usb_revision("USB\\VID_044E&PID_3017", v) && !v[0]);
        CHECK(!usb_revision("PCI\\VEN_168C&DEV_002B&SUBSYS_9064104D&REV_01", v));
        CHECK(!usb_revision("USB\\VID_044E&PID_3017&REV_02", v));
    }

    {   /* a Samsung netbook (Atom N450 / GMA 3150, subsystem C072:144D), as DevScan
         * reported it: the drivers that are not the VAIO's alone, and nothing of
         * the VAIO's own (its panel, its touchpad's name) */
        struct dev sm[12];
        struct scan_result rs;
        int m = 0, c;
        memset(sm, 0, sizeof(sm));
        #define SM(k, de, cl, dd, pr) do { sm[m].present = 1; strcpy(sm[m].key, k); strcpy(sm[m].desc, de); \
            strcpy(sm[m].cls, cl); strcpy(sm[m].drv_desc, dd); \
            if ((dd)[0]) { strcpy(sm[m].driver, "X\\0000"); sm[m].has_driver_key = 1; } \
            sm[m].problem = pr; m++; } while (0)
        SM("PCI\\VEN_8086&DEV_A011&SUBSYS_C072144D&REV_00\\BUS_00&DEV_02&FUNC_00", "Standard PCI Graphics Adapter (VGA)",
           "Display", "Standard PCI Graphics Adapter (VGA)", 0);
        SM("PCI\\VEN_8086&DEV_A012&SUBSYS_C072144D&REV_00\\BUS_00&DEV_02&FUNC_01", "Standard PCI Graphics Adapter",
           "Display", "Standard PCI Graphics Adapter", 0);
        SM("MONITOR\\DEFAULT_MONITOR\\PCI_VEN_8086&DEV_A012&SUBSYS_C072144D&REV_00_BUS_00&DEV_02&FUNC_01",
           "Default Monitor", "Monitor", "Default Monitor", 0);
        SM("MONITOR\\DEFAULT_MONITOR\\0001", "Default Monitor", "Monitor", "Default Monitor", 0);
        SM("PCI\\VEN_8086&DEV_27D8&SUBSYS_C072144D&REV_02\\BUS_00&DEV_1B&FUNC_00", "PCI Card", "", "", 28);
        SM("PCI\\VEN_14E4&DEV_1615&SUBSYS_161514E4&REV_00\\00E100", "PCI Multimedia Device", "", "", 28);
        SM("PCI\\VEN_168C&DEV_002B&SUBSYS_E025105B&REV_01\\00E000", "PCI Network Controller", "", "", 28);
        SM("PCI\\VEN_8086&DEV_27DA&SUBSYS_C072144D&REV_02\\BUS_00&DEV_1F&FUNC_03", "PCI System Management Bus", "", "", 28);
        SM("USB\\VID_0AC8&PID_C33F\\8USB&ROOT_HUB20", "WebCam SCB-0340N", "", "", 28);
        strcpy(sm[m - 1].compat, "USB\\CLASS_0E&SUBCLASS_01&PROT_00,USB\\CLASS_0E&SUBCLASS_01,USB\\CLASS_0E");
        SM("USB\\VID_0A5C&PID_219B&MI_00\\0000USB", "Broadcom Bluetooth 2.1 Device", "", "", 28);
        strcpy(sm[m - 1].compat, "USB\\CLASS_E0&SUBCLASS_01&PROT_01,USB\\CLASS_E0&SUBCLASS_01,USB\\CLASS_E0");
        SM("USB\\VID_0A5C&PID_219B&MI_01\\0001USB", "Broadcom Bluetooth 2.1 Device", "", "", 28);
        strcpy(sm[m - 1].compat, "USB\\CLASS_E0&SUBCLASS_01&PROT_01,USB\\CLASS_E0&SUBCLASS_01,USB\\CLASS_E0");
        SM("ROOT\\*PNP0F13\\0000", "Standard PS/2 Port Mouse", "Mouse", "Standard PS/2 Port Mouse", 0);
        #undef SM
        for (c = 0; c < m; c++)
            dev_classify(&sm[c]);
        memset(&rs, 0, sizeof(rs));
        rs.devs = sm;
        rs.count = m;
        /* the machine, by its devices' subsystem id: no FnKeys or Laptop Manager for it yet */
        CHECK(machine_of(&rs)->id == MACHINE_SAMSUNG_N450 && !machine_of(&rs)->laptop_tools);
        CHECK(strstr(machine_of(&rs)->name, "Samsung") != 0);
        n = plan_fixes(&rs, f, FIX_MAX);
        k = find(f, n, FX_DISPLAY, "Velocity9x");
        CHECK(k >= 0 && f[k].dev == 0 && f[k].want && strstr(f[k].detail, "GMA 3150"));
        k = find(f, n, FX_NAME_ONLY, "GMA 3150 secondary display");
        CHECK(k >= 0 && f[k].dev == 1 && strstr(f[k].detail, "monitor entry is removed"));
        CHECK(find(f, n, FX_AUDIO, "WDMHDA") >= 0);
        CHECK(find(f, n, FX_NAME_ONLY, "Crystal HD") >= 0);
        CHECK(find(f, n, FX_NAME_ONLY, "SMBus") >= 0);
        k = find(f, n, FX_WIFI, "");
        CHECK(k >= 0 && f[k].dev == 6 && f[k].want);
        k = find(f, n, FX_WEBCAM, "USB Video Camera");
        CHECK(k >= 0 && f[k].dev == 8);
        k = find(f, n, FX_BT_SETUP, "");
        CHECK(k >= 0 && f[k].dev == 9);         /* interface 0 of the composite radio */
        CHECK(find(f, n, FX_PANEL, "") < 0);    /* not a 1366x768 VAIO panel */
        CHECK(find(f, n, FX_TOUCHPAD, "") < 0);
        CHECK(n == 8);
    }

    test_net_plan();
    test_net_infs();
    test_net_inf_prepare();
    for (i = 1; i < argc; i++)
        test_shipped_inf(argv[i]);

    if (fails) {
        for (i = 0; i < n; i++)
            printf("%d %s | %s\n", f[i].kind, f[i].title, f[i].detail);
        printf("%d FAILED\n", fails);
        return 1;
    }
    printf("driver plan tests: ok (%d shipped INF%s checked)\n", argc - 1, argc == 2 ? "" : "s");
    return 0;
}

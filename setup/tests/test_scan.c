/* test_scan.c - host tests: device classification and the text report
 * (src/devinfo.c, src/report.c; from DevScan's tests) */
#include <stdio.h>
#include <string.h>
#include "devinfo.h"
#include "report.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static struct dev mk(const char *key, const char *desc, const char *cls, const char *driver, unsigned long problem)
{
    struct dev d;
    memset(&d, 0, sizeof(d));
    d.present = 1;
    strcpy(d.key, key);
    strcpy(d.desc, desc);
    strcpy(d.cls, cls);
    strcpy(d.driver, driver);
    d.has_driver_key = driver[0] != 0;
    d.problem = problem;
    return d;
}

static char rep[65536];
static void collect(void *ctx, const char *s)
{
    (void)ctx;
    strcat(rep, s);
}

int main(void)
{
    struct dev d[8];
    struct orphan o[1];
    struct scan_result r;
    char ids[20];
    int counts[V_COUNT], shown, hidden, order[8];

    dev_bus_ids("PCI\\VEN_8086&DEV_27da&SUBSYS_9064104D&REV_02\\BUS_00&DEV_1F&FUNC_03", ids);
    CHECK(strcmp(ids, "PCI 8086:27DA") == 0);
    dev_bus_ids("USB\\VID_044E&PID_3017\\0026433DA1A6", ids);
    CHECK(strcmp(ids, "USB 044E:3017") == 0);
    dev_bus_ids("ROOT\\*PNP0501\\0000", ids);
    CHECK(ids[0] == 0);
    CHECK(strcmp(dev_vendor_name("PCI\\VEN_1180&DEV_0822"), "Ricoh") == 0);
    /* a USB device's instance names its root hub's PCI ids: not its vendor */
    {
        const char *cam = "USB\\VID_04F2&PID_B172\\8USB&ROOT_HUB20&PCI&VEN_8086&DEV_27CC&SUBSYS_9064104D";
        CHECK(strcmp(dev_vendor_name(cam), "Chicony") == 0);
        dev_bus_ids(cam, ids);
        CHECK(strcmp(ids, "USB 04F2:B172") == 0);
    }

    /* SMBus without a driver: Other devices, known hardware with advice */
    d[0] = mk("PCI\\VEN_8086&DEV_27DA&SUBSYS_9064104D\\BUS_00&DEV_1F&FUNC_03", "PCI SMBus Controller", "Unknown", "", 28);
    dev_classify(&d[0]);
    CHECK(d[0].verdict == V_NO_DRIVER && strstr(d[0].reason, "Code 28") && strstr(d[0].known, "SMBus"));

    /* Wi-Fi card with an IRQ conflict */
    d[1] = mk("PCI\\VEN_168C&DEV_002B\\BUS_03&DEV_00&FUNC_00", "Atheros AR9285", "Net", "Net\\0000", 12);
    dev_classify(&d[1]);
    CHECK(d[1].verdict == V_PROBLEM && strstr(d[1].reason, "Code 12"));

    {   /* the TV network adapter without a tuner, as found on the VAIO; things that stay */
        struct dev tv[6];
        int k;
        memset(tv, 0, sizeof(tv));
        for (k = 0; k < 6; k++) {
            tv[k].present = 1;
            tv[k].has_driver_key = 1;
            strcpy(tv[k].driver, "X\\0000");
        }
        strcpy(tv[0].key, "ROOT\\NDISIP\\0000"); strcpy(tv[0].desc, "Microsoft TV/Video Connection"); strcpy(tv[0].cls, "Net");
        strcpy(tv[1].key, "ROOT\\CCDECODE\\0000"); strcpy(tv[1].desc, "Closed Caption Decoder"); strcpy(tv[1].cls, "MEDIA");
        strcpy(tv[2].key, "ROOT\\NABTSFEC\\0000"); strcpy(tv[2].desc, "NABTS/FEC VBI Codec"); strcpy(tv[2].cls, "MEDIA");
        strcpy(tv[3].key, "ROOT\\VBIDEC\\0000"); strcpy(tv[3].desc, "WaveTop (TM) NABTS/CC VBI Codec"); strcpy(tv[3].cls, "MEDIA");
        strcpy(tv[4].key, "ROOT\\SYSAUDIO\\0000"); strcpy(tv[4].desc, "Microsoft Kernel System Renderer"); strcpy(tv[4].cls, "MEDIA");
        strcpy(tv[5].key, "ROOT\\SCSIADAPTER\\0000"); strcpy(tv[5].desc, "D347PRT SCSI Controller"); strcpy(tv[5].cls, "SCSIAdapter");
        for (k = 0; k < 6; k++)
            dev_classify(&tv[k]);
        CHECK(tv[0].verdict == V_UNNEEDED && strstr(tv[0].reason, "TV"));
        for (k = 1; k <= 3; k++)            /* the TV data decoders: listed as not needed, never removed */
            CHECK(tv[k].verdict == V_UNNEEDED && strstr(tv[k].advice, "harmless"));
        CHECK(tv[4].verdict == V_OK);       /* sound needs it */
        CHECK(tv[5].verdict == V_OK);       /* someone's virtual CD drive: not ours to judge */
    }
    /* the Dial-Up Adapter works, but is not needed */
    d[2] = mk("ROOT\\NET\\0000", "Dial-Up Adapter", "Net", "Net\\0001", 0);
    strcpy(d[2].hwid, "*PNP8387");
    dev_classify(&d[2]);
    CHECK(d[2].verdict == V_UNNEEDED && strstr(d[2].advice, "Control Panel > Network"));

    /* legacy COM port */
    d[3] = mk("ROOT\\*PNP0501\\0000", "Communications Port (COM1)", "Ports", "Ports\\0000", 0);
    strcpy(d[3].hwid, "*PNP0501");
    dev_classify(&d[3]);
    CHECK(d[3].verdict == V_UNNEEDED);

    /* standard VGA */
    d[4] = mk("PCI\\VEN_8086&DEV_27AE\\BUS_00&DEV_02&FUNC_00", "Standard PCI Graphics Adapter (VGA)", "Display", "Display\\0000", 0);
    strcpy(d[4].drv_desc, "Standard PCI Graphics Adapter (VGA)");
    dev_classify(&d[4]);
    CHECK(d[4].verdict == V_GENERIC && strstr(d[4].known, "GMA 950"));

    /* driver configured, its .SYS is gone */
    d[5] = mk("USB\\VID_044E&PID_3017\\0026433DA1A6", "Bluetooth Radio", "Bluetooth", "Bluetooth\\0000", 0);
    strcpy(d[5].missing, "W98BT.SYS");
    dev_classify(&d[5]);
    CHECK(d[5].verdict == V_MISSING_FILE && strstr(d[5].reason, "W98BT.SYS"));

    /* left over from a virtual machine install */
    d[6] = mk("PCI\\VEN_8086&DEV_7190\\BUS_00&DEV_00&FUNC_00", "Intel 82443BX", "System", "System\\0012", 0);
    d[6].present = 0;
    dev_classify(&d[6]);
    CHECK(d[6].verdict == V_ABSENT && strstr(d[6].reason, "another computer"));

    /* a fine device, and a hidden one */
    d[7] = mk("PCI\\VEN_8086&DEV_27C8\\BUS_00&DEV_1D&FUNC_00", "Intel ICH7 USB", "USB", "USB\\0001", 0);
    strcpy(d[7].cls_name, "Universal Serial Bus controllers");
    dev_classify(&d[7]);
    CHECK(d[7].verdict == V_OK);

    CHECK(strstr(dev_problem_text(28), "not installed") && strstr(dev_problem_text(99), "problem"));

    memset(&r, 0, sizeof(r));
    r.devs = d;
    r.count = 8;
    strcpy(o[0].key, "System\\0012");
    strcpy(o[0].desc, "Intel 82443BX bridge");
    strcpy(o[0].matching, "PCI\\VEN_8086&DEV_7190");
    r.orphans = o;
    r.orphan_count = 1;
    strcpy(r.header, "test");

    report_counts(&r, counts, &shown, &hidden);
    CHECK(shown == 7 && hidden == 0 && counts[V_ABSENT] == 1 && counts[V_UNNEEDED] == 2);
    report_order(&r, order);
    CHECK(order[0] == 0 && order[1] == 1 && order[7] == 6);   /* no driver first, absent last */

    report_write(&r, collect, 0);
    CHECK(strstr(rep, "7 devices in Device Manager: 4 working, 3 need"));
    CHECK(strstr(rep, "[No driver] PCI SMBus Controller"));
    CHECK(strstr(rep, "PROBABLY NOT NEEDED") && strstr(rep, "[Not needed?] Dial-Up Adapter"));
    CHECK(strstr(rep, "Universal Serial Bus controllers\r\n    Intel ICH7 USB  [PCI 8086:27C8]"));
    CHECK(strstr(rep, "Class\\System\\0012"));
    CHECK(strstr(rep, "Hardware:    PCI 8086:27DA (Intel)"));

    if (fails) {
        printf("%d FAILED\n", fails);
        printf("%s", rep);
        return 1;
    }
    printf("scan tests: ok\n");
    return 0;
}

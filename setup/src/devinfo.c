/* devinfo.c - see devinfo.h */
#include "devinfo.h"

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

static int starts_ci(const char *s, const char *prefix)
{
    for (; *prefix; s++, prefix++)
        if (upper(*s) != upper(*prefix))
            return 0;
    return 1;
}

static int eq_ci(const char *a, const char *b)
{
    for (; *a && upper(*a) == upper(*b); a++, b++)
        ;
    return *a == 0 && *b == 0;
}

static void copy(char *d, const char *s, int max)
{
    int i;
    for (i = 0; i < max - 1 && s[i]; i++)
        d[i] = s[i];
    d[i] = 0;
}

static void append(char *d, const char *s, int max)
{
    int n = 0;
    while (d[n])
        n++;
    copy(d + n, s, max - n);
}

const char *dev_problem_text(unsigned long code)
{
    switch (code) {
    case 1: return "Code 1: the device is not configured correctly";
    case 2: return "Code 2: the device loader failed";
    case 3: return "Code 3: out of memory while loading the driver";
    case 4: return "Code 4: a driver registry entry has the wrong type";
    case 5: return "Code 5: no arbitrator for a resource the device needs";
    case 6: return "Code 6: its boot configuration conflicts with another device";
    case 7: return "Code 7: a filter driver failed";
    case 8: return "Code 8: the device loader (DevLoader) was not found";
    case 9: return "Code 9: the device reports invalid data";
    case 10: return "Code 10: the device or its driver failed to start";
    case 11: return "Code 11: the device failed";
    case 12: return "Code 12: no free resources (IRQ / I/O / memory conflict)";
    case 13: return "Code 13: the driver could not verify the device";
    case 14: return "Code 14: Windows must restart before the device works";
    case 15: return "Code 15: re-enumeration problem";
    case 16: return "Code 16: Windows cannot identify all the resources it uses";
    case 17: return "Code 17: unknown resource type in its INF";
    case 18: return "Code 18: the driver must be reinstalled";
    case 19: return "Code 19: its registry entry is damaged";
    case 20: return "Code 20: a VxD failed to load";
    case 21: return "Code 21: Windows is removing the device";
    case 22: return "Code 22: the device is disabled";
    case 23: return "Code 23: the device loader is not ready";
    case 24: return "Code 24: the device is not present or not working";
    case 25: return "Code 25: Windows is still setting up the device";
    case 26: return "Code 26: Windows is still setting up the device";
    case 27: return "Code 27: no valid resource configuration";
    case 28: return "Code 28: the drivers for this device are not installed";
    case 29: return "Code 29: the device is disabled in the BIOS";
    case 30: return "Code 30: its IRQ cannot be shared";
    case 31: return "Code 31: Windows cannot load the driver";
    }
    return "Device Manager reports a problem with this device";
}

/* the 4 hex digits after "VEN_"/"VID_" etc. */
static int hex4_after(const char *s, const char *tag, char *out)
{
    int i, j;
    for (i = 0; s[i]; i++) {
        for (j = 0; tag[j] && s[i + j] && upper(s[i + j]) == tag[j]; j++)
            ;
        if (!tag[j]) {
            for (j = 0; j < 4; j++) {
                char c = (char)upper(s[i + 4 + j]);
                if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F')))
                    return 0;
                out[j] = c;
            }
            out[4] = 0;
            return 1;
        }
    }
    return 0;
}

/* "PCI\VEN_..&DEV_..\instance" -> "PCI\VEN_..&DEV_.." : the instance part can
 * hold another device's ids (a USB device's names its root hub's PCI ids) */
static void id_part(const char *key, char *out, int max)
{
    int i, slashes = 0;
    for (i = 0; i < max - 1 && key[i]; i++) {
        if (key[i] == '\\' && ++slashes == 2)
            break;
        out[i] = key[i];
    }
    out[i] = 0;
}

void dev_bus_ids(const char *full_key, char *out)
{
    char v[5], p[5], key[200];
    id_part(full_key, key, sizeof(key));
    out[0] = 0;
    if (starts_ci(key, "PCI\\") && hex4_after(key, "VEN_", v) && hex4_after(key, "DEV_", p)) {
        copy(out, "PCI ", 20);
    } else if (starts_ci(key, "USB\\") && hex4_after(key, "VID_", v) && hex4_after(key, "PID_", p)) {
        copy(out, "USB ", 20);
    } else
        return;
    append(out, v, 20);
    append(out, ":", 20);
    append(out, p, 20);
}

static const struct { const char *id; const char *name; } vendors[] = {
    { "8086", "Intel" }, { "8087", "Intel" }, { "168C", "Atheros" }, { "1969", "Atheros (Attansic)" },
    { "1180", "Ricoh" }, { "104D", "Sony" }, { "044E", "Alps" }, { "04F2", "Chicony" },
    { "0A5C", "Broadcom" }, { "14E4", "Broadcom" }, { "10EC", "Realtek" }, { "1002", "ATI/AMD" },
    { "10DE", "NVIDIA" }, { "1106", "VIA" }, { "15AD", "VMware" }, { "80EE", "VirtualBox" },
    { "046D", "Logitech" }, { "045E", "Microsoft" }, { "05AC", "Apple" },
};

const char *dev_camera_name(const struct dev *d)
{
    char ids[20];
    dev_bus_ids(d->key, ids);
    if (eq_ci(ids, "USB 04F2:B172"))
        return "Chicony USB 2.0 Camera";
    /* the whole device, as Windows 98 enumerates a camera (not an &MI_ interface) */
    if (starts_ci(ids, "USB ") && !has_ci(d->key, "&MI_") && has_ci(d->compat, "CLASS_0E&SUBCLASS_01"))
        return "USB Video Camera";
    return 0;
}

const char *dev_vendor_name(const char *full_key)
{
    char v[5], key[200];
    unsigned i;
    id_part(full_key, key, sizeof(key));
    if (!hex4_after(key, "VEN_", v) && !hex4_after(key, "VID_", v))
        return 0;
    for (i = 0; i < sizeof(vendors) / sizeof(vendors[0]); i++)
        if (eq_ci(v, vendors[i].id))
            return vendors[i].name;
    return 0;
}

/* hardware of the Sony VAIO VPCW11S1E, and of a Samsung Atom N450 netbook, and what is known about it */
static const struct { const char *ids; const char *known; const char *advice; } vaio[] = {
    { "PCI 168C:002B", "Atheros AR9285 Wi-Fi",
      "WIN98PC Setup installs its driver (W98ATH.SYS) and Network Tray." },
    { "PCI 1969:1062", "Atheros AR8132 Fast Ethernet (wired network)",
      "WIN98PC Setup installs its Windows 98 driver (W98ALC.SYS)." },
    { "PCI 8086:27D8", "Intel High Definition Audio (sound)",
      "Windows 98 has no HD Audio support; it needs a third-party WDM HD Audio driver." },
    { "PCI 1180:0822", "Ricoh SD card reader",
      "WIN98PC Setup installs (or repairs) the RICOHSD.MPD driver." },
    { "PCI 1180:0592", "Ricoh Memory Stick reader",
      "WIN98PC Setup installs the RICOHMS.MPD driver (Memory Stick / MS Duo, read only)." },
    { "PCI 8086:27DA", "Intel ICH7 SMBus controller",
      "Nothing needs a driver for it: WIN98PC Setup gives it its name (SYSNUL98.INF)." },
    { "PCI 8086:27AE", "Intel GMA 950 graphics",
      "Intel made no Windows 98 driver; a universal VESA driver (such as VBE9x) gives full resolution." },
    { "PCI 8086:27A6", "Intel GMA 950 graphics (second head)",
      "Not used by Windows 98; can stay without a driver." },
    { "PCI 8086:27CC", "Intel ICH7 USB 2.0 controller (EHCI)",
      "Windows 98 has no USB 2.0 driver; the USB 1.1 controllers still run every port at full speed." },
    { "PCI 8086:27C8", "Intel ICH7 USB 1.1 controller (UHCI)", 0 },
    { "PCI 8086:27C9", "Intel ICH7 USB 1.1 controller (UHCI)", 0 },
    { "PCI 8086:27CA", "Intel ICH7 USB 1.1 controller (UHCI)", 0 },
    { "PCI 8086:27CB", "Intel ICH7 USB 1.1 controller (UHCI)", 0 },
    { "PCI 8086:27B9", "Intel ICH7-M LPC bridge", 0 },
    { "USB 044E:3017", "Alps Bluetooth module (Broadcom BCM2046)",
      "WIN98PC Setup installs its driver (W98BT.SYS) and BtTray." },
    { "USB 04F2:B172", "Chicony USB webcam",
      "WIN98PC Setup installs its driver (W98CAM.SYS, \"Chicony USB 2.0 Camera\") and the Camera program." },
    /* a Samsung Atom N450 netbook (subsystem C072:144D): what it has that the VAIO does not */
    { "PCI 8086:A011", "Intel GMA 3150 graphics",
      "Intel made no Windows 98 driver; WIN98PC Setup installs Velocity9x for it." },
    { "PCI 8086:A012", "Intel GMA 3150 graphics (second head)",
      "Not used by Windows 98 and needs no driver: WIN98PC Setup gives it its name (SYSNUL98.INF)." },
    { "PCI 14E4:1615", "Broadcom Crystal HD video decoder",
      "Nothing on Windows 98 can use it, and there is no driver: WIN98PC Setup gives it its name (SYSNUL98.INF)." },
    { "PCI 11AB:4354", "Marvell Yukon 88E8040 Fast Ethernet (wired network)",
      "There is no open Windows 98 driver for it yet." },
    { "PCI 8086:A010", "Intel Atom N4xx host bridge", 0 },
    { "PCI 8086:27BC", "Intel NM10 LPC bridge", 0 },
    { "PCI 8086:27C1", "Intel ICH7 SATA controller (AHCI)", 0 },
    { "USB 0A5C:219B", "Broadcom Bluetooth 2.1 module",
      "WIN98PC Setup installs its driver (W98BT.SYS) and BtTray. The driver runs the whole device: on one "
      "of the interfaces Windows splits it into, it cannot start." },
    { "USB 0AC8:C33F", "Samsung WebCam SCB-0340N",
      "WIN98PC Setup installs its driver (W98CAM.SYS, \"USB Video Camera\") and the Camera program." },
};

/* hardware this VAIO does not have: entries left from another computer */
static int foreign_chipset(const char *ids)
{
    static const char *vm[] = { "PCI 8086:7190", "PCI 8086:7191", "PCI 8086:7192", "PCI 8086:7110",
                                "PCI 8086:7111", "PCI 8086:7112", "PCI 8086:7113", "PCI 15AD:", "PCI 80EE:" };
    unsigned i;
    for (i = 0; i < sizeof(vm) / sizeof(vm[0]); i++)
        if (starts_ci(ids, vm[i]))
            return 1;
    return 0;
}

static void set_reason(struct dev *d, const char *r)
{
    copy(d->reason, r, sizeof(d->reason));
}

/* devices that work but are probably not wanted on this netbook */
static int unneeded(struct dev *d)
{
    if (has_ci(d->hwid, "*PNP8387") || has_ci(d->desc, "Dial-Up Adapter") ||
        has_ci(d->drv_desc, "Dial-Up Adapter")) {
        set_reason(d, "Dial-Up Networking's virtual network card, for modem connections");
        d->advice = "Not needed without a modem or VPN. Remove it in Control Panel > Network "
                    "(select Dial-Up Adapter, Remove), or remove Dial-Up Networking in Add/Remove "
                    "Programs > Windows Setup > Communications.";
        return 1;
    }
    if (has_ci(d->desc, "Virtual Private Networking") || has_ci(d->drv_desc, "Virtual Private Networking")) {
        set_reason(d, "VPN virtual network card");
        d->advice = "Not needed unless you connect to a VPN. Remove it in Control Panel > Network.";
        return 1;
    }
    /* "Microsoft TV/Video Connection" (ROOT\NDISIP, NdisIP.sys): a network
     * adapter of Windows 98's TV data components, set up without any TV
     * tuner being there. On the VAIO it has TCP/IP bound to it. */
    if (starts_ci(d->key, "ROOT\\NDISIP") || starts_ci(d->key, "ROOT\\STREAMIP") ||
        has_ci(d->desc, "TV/Video Connection") || has_ci(d->drv_desc, "TV/Video Connection") ||
        has_ci(d->desc, "TV Data Adapter") || has_ci(d->drv_desc, "TV Data Adapter")) {
        set_reason(d, "a network adapter for data sent along with TV pictures - this computer has no TV tuner");
        d->advice = "Not needed. Remove it in Control Panel > Network (select it, Remove), or remove "
                    "WebTV for Windows in Add/Remove Programs > Windows Setup.";
        return 1;
    }
    /* Windows 98's decoders for data in a TV signal's blanking lines: closed
     * captions, NABTS (WaveTop, WebTV). They wait for a TV tuner's picture. */
    if (starts_ci(d->key, "ROOT\\CCDECODE") || starts_ci(d->key, "ROOT\\NABTSFEC") ||
        starts_ci(d->key, "ROOT\\VBIDEC") || has_ci(d->desc, "Closed Caption Decoder") ||
        has_ci(d->desc, "VBI Codec")) {
        set_reason(d, "decodes data sent along with TV pictures - this computer has no TV tuner");
        d->advice = "Not needed, and harmless. Remove it in Device Manager (Sound, video and game "
                    "controllers, select it, Remove) if you want a shorter list.";
        return 1;
    }
    if (eq_ci(d->cls, "Modem")) {
        set_reason(d, "a modem - this computer has none");
        d->advice = "Remove it in Device Manager (Modem, select it, Remove).";
        return 1;
    }
    if (starts_ci(d->key, "ROOT\\") && (has_ci(d->hwid, "PNP0500") || has_ci(d->hwid, "PNP0501"))) {
        set_reason(d, "a serial (COM) port found by legacy detection - this laptop has none");
        d->advice = "It holds an IRQ the Wi-Fi card may need. The Wi-Fi setup offers to remove "
                    "it; or Device Manager > Ports, select it, Remove.";
        return 1;
    }
    if (starts_ci(d->key, "ROOT\\") && (has_ci(d->hwid, "PNP0400") || has_ci(d->hwid, "PNP0401"))) {
        set_reason(d, "a printer (LPT) port found by legacy detection - this laptop has none");
        d->advice = "Remove it in Device Manager > Ports if no printer port exists.";
        return 1;
    }
    return 0;
}

static int generic(struct dev *d)
{
    if (eq_ci(d->cls, "Display") &&
        (has_ci(d->drv_desc, "Standard") || has_ci(d->drv_desc, "VGA") || has_ci(d->desc, "VGA"))) {
        set_reason(d, "basic VGA driver: 640x480, 16 colours");
        return 1;
    }
    if (eq_ci(d->cls, "Monitor") && has_ci(d->drv_desc, "Default Monitor")) {
        set_reason(d, "default monitor: Windows may limit resolutions");
        d->advice = "Usually harmless. Choose a Laptop Display Panel of the right size if "
                    "resolutions are missing.";
        return 1;
    }
    return 0;
}

void dev_classify(struct dev *d)
{
    char ids[20];
    unsigned i;
    d->known = 0;
    d->advice = 0;
    d->reason[0] = 0;
    dev_bus_ids(d->key, ids);
    for (i = 0; ids[0] && i < sizeof(vaio) / sizeof(vaio[0]); i++)
        if (eq_ci(ids, vaio[i].ids)) {
            d->known = vaio[i].known;
            d->advice = vaio[i].advice;
            break;
        }

    if (d->system) {
        d->verdict = V_OK;
        set_reason(d, "Windows system entry (created when needed)");
        return;
    }
    if (!d->present) {
        d->verdict = (d->config_flags & 1) ? V_DISABLED : V_ABSENT;
        if (foreign_chipset(ids)) {
            set_reason(d, "hardware of another computer (a virtual machine?) - left over");
            d->advice = "Safe to remove: Device Manager does not show it, a registry cleanup can.";
        } else
            set_reason(d, d->verdict == V_DISABLED ? "disabled in this hardware profile"
                                                   : "not present now (unplugged or removed)");
        return;
    }
    if (d->problem == 22 || (d->config_flags & 1)) {
        d->verdict = V_DISABLED;
        set_reason(d, dev_problem_text(22));
        return;
    }
    if (d->problem == 28 || (!d->driver[0] && (!d->cls[0] || eq_ci(d->cls, "Unknown")))) {
        d->verdict = V_NO_DRIVER;
        set_reason(d, d->problem ? dev_problem_text(d->problem) : "no driver installed");
        return;
    }
    if (d->problem) {
        d->verdict = V_PROBLEM;
        set_reason(d, dev_problem_text(d->problem));
        if (d->missing[0]) {
            append(d->reason, " - missing: ", sizeof(d->reason));
            append(d->reason, d->missing, sizeof(d->reason));
        }
        return;
    }
    if (d->driver[0] && !d->has_driver_key) {
        d->verdict = V_PROBLEM;
        set_reason(d, "its driver entry is missing from the registry");
        d->advice = "Run WIN98PC Setup again: it puts the entry back if an earlier registry backup has it.";
        return;
    }
    if (d->missing[0]) {
        d->verdict = V_MISSING_FILE;
        set_reason(d, "driver file not found: ");
        append(d->reason, d->missing, sizeof(d->reason));
        return;
    }
    if (unneeded(d)) {
        d->verdict = V_UNNEEDED;
        return;
    }
    if (generic(d)) {
        d->verdict = V_GENERIC;
        return;
    }
    d->verdict = V_OK;
}

const char *dev_verdict_name(int v)
{
    static const char *names[V_COUNT] = { "No driver", "Problem", "Missing file", "Disabled",
                                          "Basic driver", "Not needed?", "OK", "Not present" };
    return v >= 0 && v < V_COUNT ? names[v] : "?";
}

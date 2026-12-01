/*
 * bt.c - the Bluetooth driver part of VAIOSETUP.EXE: W98BT.SYS for the USB
 * Bluetooth radio, found by its USB class (any radio; the VAIO's own also by
 * its hardware id). The .SYS goes to Windows\SYSTEM32\DRIVERS and its INF to
 * Windows\INF\OTHER. A radio Windows has given another driver (the generic
 * "Composite Device", Widcomm) is removed from the registry the way Device
 * Manager's Remove does, so Windows finds it again at the restart and
 * installs W98BT.SYS for it without asking for a disk. Files in use are
 * replaced at the next restart (WININIT.INI). The files come from the
 * release's Drivers folder (payload). BtTray is one of the programs in
 * vaiosetup.c.
 */
#include <windows.h>
#include "setup.h"

#define REG_USB     "Enum\\USB"
#define REG_CLASS   "System\\CurrentControlSet\\Services\\Class\\"


enum { HW_NOT_FOUND, HW_NO_DRIVER, HW_OURS, HW_OTHER };

/* ---- driver packages (their files: build.sh) ---- */
#define VAIO_HWID "VID_044E&PID_3017"
#define BT_CLASS  "CLASS_E0&SUBCLASS_01&PROT_01"     /* Bluetooth radio, in CompatibleIDs */
#define MAX_KEYS 8
struct drvpkg {
    const char *name;               /* shown in setup */
    char hwid[64];                  /* USB hardware id: the Enum\USB key name (find_radio) */
    const char *sys;                /* driver file, installed to Windows\SYSTEM32\DRIVERS */
    const char *inf;                /* INF name in Windows\INF\OTHER */
    int res_sys, res_inf;           /* embedded files */
    /* filled in by detection */
    int state;
    char desc[128], current[128];
    char keys[MAX_KEYS][300];       /* Enum keys to remove: the device and its interfaces */
    int nkeys;
    char our_inst[600], our_cls[300];   /* with W98BT.SYS on it already: its Enum and driver keys */
};
static struct drvpkg drivers[] = {
    { "Bluetooth driver (USB Bluetooth radio)", "", "W98BT.SYS", "W98BT.INF",
      RES_W98BT, RES_W98BT_INF },
};
#define NDRIVERS ((int)(sizeof(drivers) / sizeof(drivers[0])))


/* ------------------------------------------------- hardware detection */

static int starts_with_ci(const char *s, const char *prefix)
{
    for (; *prefix; s++, prefix++) {
        char a = *s, b = *prefix;
        if (a >= 'a' && a <= 'z') a -= 32;
        if (b >= 'a' && b <= 'z') b -= 32;
        if (a != b)
            return 0;
    }
    return 1;
}

/* Which USB device is the Bluetooth radio: fills d->hwid ("VID_xxxx&PID_xxxx").
 * In order: the device W98BT.SYS already drives; the VAIO's own module; any
 * device Windows marks as a Bluetooth radio - either the whole device, or
 * interface 0 (&MI_00) of one its composite driver has split. */
static void find_radio(struct drvpkg *d)
{
    HKEY usb, dev;
    char name[200], inst[200], key[600], ikey[600], v[300], cls[300];
    char by_class[64] = "";
    DWORD i, j;
    int ours = 0, vaio = 0;
    d->hwid[0] = 0;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, REG_USB, 0, KEY_READ, &usb) != ERROR_SUCCESS)
        return;
    for (i = 0; !ours && RegEnumKeyA(usb, i, name, sizeof(name)) == ERROR_SUCCESS; i++) {
        char *mi;
        if (!starts_with_ci(name, "VID_") || lstrlenA(name) >= (int)sizeof(d->hwid))
            continue;
        if (!lstrcmpiA(name, VAIO_HWID))
            vaio = 1;
        path_join(key, REG_USB, name);
        if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, key, 0, KEY_READ, &dev) != ERROR_SUCCESS)
            continue;
        for (j = 0; RegEnumKeyA(dev, j, inst, sizeof(inst)) == ERROR_SUCCESS; j++) {
            path_join(ikey, key, inst);
            mi = name;
            while (*mi && !starts_with_ci(mi, "&MI_"))
                mi++;
            if (!*mi && reg_get(HKEY_LOCAL_MACHINE, ikey, "Driver", v, sizeof(v)) && v[0]) {
                lstrcpyA(cls, REG_CLASS);
                cat(cls, v);
                if (reg_get(HKEY_LOCAL_MACHINE, cls, "NTMPDriver", v, sizeof(v)) && has_text_ci(v, d->sys)) {
                    lstrcpyA(d->hwid, name);
                    ours = 1;
                    break;
                }
            }
            if (!by_class[0] && (!*mi || starts_with_ci(mi, "&MI_00")) &&
                reg_get(HKEY_LOCAL_MACHINE, ikey, "CompatibleIDs", v, sizeof(v)) && has_text_ci(v, BT_CLASS)) {
                lstrcpynA(by_class, name, (int)(mi - name) + 1);
            }
        }
        RegCloseKey(dev);
    }
    RegCloseKey(usb);
    if (!ours)
        lstrcpyA(d->hwid, vaio ? VAIO_HWID : by_class);
}

/* Enum\USB\<hwid>\<instance> is the whole device; Enum\USB\<hwid>&MI_nn\...
 * are its interfaces, present while Windows' composite driver splits it. */
static void detect_driver(struct drvpkg *d)
{
    HKEY usb, dev;
    char name[200], inst[200], key[600], ikey[600], drv[128], cls[300], mp[128];
    DWORD i, j;
    d->state = HW_NOT_FOUND;
    d->desc[0] = d->current[0] = 0;
    d->nkeys = 0;
    d->our_inst[0] = d->our_cls[0] = 0;
    find_radio(d);
    if (!d->hwid[0])
        return;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, REG_USB, 0, KEY_READ, &usb) != ERROR_SUCCESS)
        return;
    for (i = 0; RegEnumKeyA(usb, i, name, sizeof(name)) == ERROR_SUCCESS; i++) {
        int whole = lstrcmpiA(name, d->hwid) == 0;
        if (!whole && !(starts_with_ci(name, d->hwid) && starts_with_ci(name + lstrlenA(d->hwid), "&MI_")))
            continue;
        path_join(key, REG_USB, name);
        if (d->nkeys < MAX_KEYS)
            lstrcpynA(d->keys[d->nkeys++], key, sizeof(d->keys[0]));
        if (!whole || RegOpenKeyExA(HKEY_LOCAL_MACHINE, key, 0, KEY_READ, &dev) != ERROR_SUCCESS)
            continue;
        for (j = 0; RegEnumKeyA(dev, j, inst, sizeof(inst)) == ERROR_SUCCESS; j++) {
            int st;
            char cur[128] = "";
            path_join(ikey, key, inst);
            if (!reg_get(HKEY_LOCAL_MACHINE, ikey, "Driver", drv, sizeof(drv)))
                st = HW_NO_DRIVER;
            else {
                lstrcpyA(cls, REG_CLASS);
                cat(cls, drv);
                reg_get(HKEY_LOCAL_MACHINE, cls, "DriverDesc", cur, sizeof(cur));
                reg_get(HKEY_LOCAL_MACHINE, cls, "NTMPDriver", mp, sizeof(mp));
                st = has_text_ci(mp, d->sys) ? HW_OURS : HW_OTHER;
                if (st == HW_OTHER && !cur[0])
                    reg_get(HKEY_LOCAL_MACHINE, ikey, "DeviceDesc", cur, sizeof(cur));
            }
            if (st == HW_OURS) {
                lstrcpynA(d->our_inst, ikey, sizeof(d->our_inst));
                lstrcpynA(d->our_cls, cls, sizeof(d->our_cls));
            }
            if (d->state == HW_NOT_FOUND || st == HW_OURS) {
                d->state = st;
                lstrcpyA(d->current, cur);
                reg_get(HKEY_LOCAL_MACHINE, ikey, "DeviceDesc", d->desc, sizeof(d->desc));
            }
        }
        RegCloseKey(dev);
    }
    RegCloseKey(usb);
}

/* INFs in INF\OTHER that also claim this radio (Widcomm's, for one) would
 * compete with ours: rename them to *.BAK */
static void set_aside_other_infs(const struct drvpkg *d)
{
    static char buf[65536];
    char dir[MAX_PATH], pat[MAX_PATH], path[MAX_PATH], bak[MAX_PATH];
    WIN32_FIND_DATAA fd;
    HANDLE h;
    GetWindowsDirectoryA(dir, MAX_PATH);
    path_join(dir, dir, "INF\\OTHER");
    path_join(pat, dir, "*.INF");
    h = FindFirstFileA(pat, &fd);
    if (h == INVALID_HANDLE_VALUE)
        return;
    do {
        HANDLE f;
        DWORD n = 0;
        if (!lstrcmpiA(fd.cFileName, d->inf))
            continue;
        path_join(path, dir, fd.cFileName);
        f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
        if (f == INVALID_HANDLE_VALUE)
            continue;
        ReadFile(f, buf, sizeof(buf) - 1, &n, 0);
        CloseHandle(f);
        buf[n] = 0;
        if (!has_text_ci(buf, d->hwid))
            continue;
        lstrcpyA(bak, path);
        lstrcpyA(bak + lstrlenA(bak) - 3, "BAK");
        DeleteFileA(bak);
        MoveFileA(path, bak);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
}

/* Register the driver INF with Windows (INF\OTHER) without its CopyFiles
 * lines: the .SYS is already in SYSTEM32\DRIVERS, so Windows will not ask for a disk
 * when it installs the radio at the next restart. The radio found on this
 * computer is added to [Models] by its own hardware id: that outranks every
 * class match (Windows' "Composite Device" among them). */
static int register_inf(const struct drvpkg *d)
{
    static char out[65536];
    char dir[MAX_PATH], path[MAX_PATH];
    DWORD size, o = 0, i = 0;
    const BYTE *inf = payload(d->res_inf, &size);
    if (!inf || size >= sizeof(out))
        return 0;
    while (i < size) {
        DWORD start = i, k = i;
        while (i < size && inf[i] != '\n')
            i++;
        if (i < size)
            i++;                                /* include the newline */
        while (k < i && (inf[k] == ' ' || inf[k] == '\t'))
            k++;
        if (i - k >= 9) {
            char w[10];
            int n;
            for (n = 0; n < 9; n++)
                w[n] = (char)(inf[k + n] | 0x20);
            w[9] = 0;
            if (!lstrcmpA(w, "copyfiles"))
                continue;                       /* drop the line */
        }
        while (start < i)
            out[o++] = (char)inf[start++];
        if (i - k >= 8 && d->hwid[0] && lstrcmpiA(d->hwid, VAIO_HWID)) {
            char w[9], line[160];
            int n;
            for (n = 0; n < 8; n++)
                w[n] = (char)inf[k + n];
            w[8] = 0;
            if (!lstrcmpiA(w, "[Models]")) {
                wsprintfA(line, "%%USB.Desc%%=W98BT, USB\\%s\r\n", d->hwid);
                if (o + lstrlenA(line) < sizeof(out)) {
                    lstrcpyA(out + o, line);
                    o += lstrlenA(line);
                }
            }
        }
    }
    GetWindowsDirectoryA(dir, MAX_PATH);
    path_join(dir, dir, "INF\\OTHER");
    make_dirs(dir);
    path_join(path, dir, d->inf);
    if (!write_file(path, (const BYTE *)out, o))
        return 0;
    return 1;
}

/* ------------------------------------------------- removing a device; the old Start menu folder */

/* what Device Manager's "Remove" does in the registry, for Enum\USB\<id>:
 * every instance and its driver (Class) key. Windows forgets the device and
 * finds it again at the restart. */
static void remove_hw(const char *hw_key)
{
    HKEY k;
    char inst[200], ikey[600];
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, hw_key, 0, KEY_READ, &k) == ERROR_SUCCESS) {
        DWORD i;
        for (i = 0; RegEnumKeyA(k, i, inst, sizeof(inst)) == ERROR_SUCCESS; i++) {
            char drv[128], cls[300];
            path_join(ikey, hw_key, inst);
            if (reg_get(HKEY_LOCAL_MACHINE, ikey, "Driver", drv, sizeof(drv)) && drv[0]) {
                lstrcpyA(cls, REG_CLASS);
                cat(cls, drv);
                reg_delete_tree(HKEY_LOCAL_MACHINE, cls);
            }
        }
        RegCloseKey(k);
    }
    reg_delete_tree(HKEY_LOCAL_MACHINE, hw_key);
}

static void drivers_dir(char *out)
{
    GetWindowsDirectoryA(out, MAX_PATH);
    path_join(out, out, "SYSTEM32\\DRIVERS");
}

/* ------------------------------------------------- install */

void bt_install(void)
{
    char drvdir[MAX_PATH];
    int i, k;
    drivers_dir(drvdir);
    for (k = 0; k < NDRIVERS; k++) {
        struct drvpkg *d = &drivers[k];
        detect_driver(d);
        if (d->state == HW_NOT_FOUND)
            continue;
        i = install_file(d->res_sys, drvdir, d->sys, "driver");
        if (d->state == HW_OURS && i >= IF_NEW)
            need_reboot = 1;        /* the radio runs the old driver until Windows restarts */
        progress_step("Registering the driver with Windows...");
        set_aside_other_infs(d);
        register_inf(d);
        if (d->state == HW_NO_DRIVER || d->state == HW_OTHER) {
            /* forget the radio (and the interfaces the composite driver made
             * of it): Windows finds it again at the restart, with our INF */
            progress_step("Preparing the radio for its new driver...");
            for (i = 0; i < d->nkeys; i++)
                remove_hw(d->keys[i]);
            need_reboot = 1;
        }
    }
}

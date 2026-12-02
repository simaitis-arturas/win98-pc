/* drvinst.c - see drvinst.h.
 *
 * Installing a driver here means writing what Windows' own installer writes
 * for an INF: a driver key under Services\Class\<class>\NNNN and the Class /
 * Driver / DeviceDesc values of the device's Enum key. The INF itself goes to
 * INF\OTHER (without CopyFiles lines), so Device Manager can reinstall it. */
#include <windows.h>
#include "drvinst.h"

#define REG_ENUM    "Enum"
#define REG_CLASS   "System\\CurrentControlSet\\Services\\Class"
#define GUID_SYSTEM "{4D36E97D-E325-11CE-BFC1-08002BE10318}"
#define GUID_SCSI   "{4D36E97B-E325-11CE-BFC1-08002BE10318}"
#define GUID_IMAGE  "{6BDD1FC6-810F-11D0-BEC7-08002BE2092F}"

/* ------------------------------------------------------------ registry */

static void cat(char *d, const char *s, int max)
{
    lstrcpynA(d + lstrlenA(d), s, max - lstrlenA(d));
}

static void join(char *out, const char *a, const char *b)
{
    lstrcpyA(out, a);
    cat(out, "\\", 600);
    cat(out, b, 600);
}

static int reg_str(const char *key, const char *name, char *out, DWORD size)
{
    HKEY k;
    DWORD type, sz = size;
    out[0] = 0;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, key, 0, KEY_READ, &k) != ERROR_SUCCESS)
        return 0;
    if (RegQueryValueExA(k, name, 0, &type, (BYTE *)out, &sz) != ERROR_SUCCESS || type != REG_SZ)
        out[0] = 0;
    else
        out[size - 1] = 0;
    RegCloseKey(k);
    return out[0] != 0;
}

static void reg_set(const char *key, const char *name, const char *val)
{
    HKEY k;
    if (RegCreateKeyA(HKEY_LOCAL_MACHINE, key, &k) == ERROR_SUCCESS) {
        RegSetValueExA(k, name, 0, REG_SZ, (const BYTE *)val, (DWORD)lstrlenA(val) + 1);
        RegCloseKey(k);
    }
}

static int key_exists(const char *key)
{
    HKEY k;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, key, 0, KEY_READ, &k) != ERROR_SUCCESS)
        return 0;
    RegCloseKey(k);
    return 1;
}

static void delete_tree(const char *key)
{
    HKEY k;
    char sub[260], full[600];
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, key, 0, KEY_ALL_ACCESS, &k) == ERROR_SUCCESS) {
        while (RegEnumKeyA(k, 0, sub, sizeof(sub)) == ERROR_SUCCESS) {
            join(full, key, sub);
            delete_tree(full);
        }
        RegCloseKey(k);
    }
    RegDeleteKeyA(HKEY_LOCAL_MACHINE, key);
}

static int put_file(int res, const char *dir, const char *name);
static int put_inf(int res, const char *name);
static int put_net_inf(const struct net_adapter *a, const char *name);

void fixes_refresh_files(void)
{
    put_inf(RES_SYSNUL_INF, "SYSNUL98.INF");
    put_inf(RES_VAIOLCD_INF, "VAIOLCD.INF");
    put_inf(RES_RICOHSD_INF, "RICOHSD.INF");
    put_inf(RES_RICOHMS_INF, "RICOHMS.INF");
    put_inf(RES_W98CAM_INF, "W98CAM.INF");
    {   /* a network driver's INF only where an install put it: with it in
           INF\OTHER Windows picks our driver for the adapter */
        char p[MAX_PATH];
        int i;
        for (i = 0; i < NET_ADAPTERS; i++) {
            GetWindowsDirectoryA(p, MAX_PATH);
            cat(p, "\\INF\\OTHER\\", MAX_PATH);
            cat(p, net_adapter(i)->inf, MAX_PATH);
            if (GetFileAttributesA(p) != 0xFFFFFFFFu)
                put_net_inf(net_adapter(i), net_adapter(i)->inf);
        }
    }
    drivers_details();
}

/* ------------------------------------------------------------ devices */

static void enum_key(char *out_key, const char *dev_key)
{
    join(out_key, REG_ENUM, dev_key);
}

static void class_key(char *out_key, const char *driver)
{
    join(out_key, REG_CLASS, driver);
}

/* does any Enum entry other than except_ek name this driver key? Network
 * components share one: every "Client for Microsoft Networks" instance
 * (VREDIR\0000, \0001, ...) points at the same NetClient key. */
static int driver_in_use(const char *drv, const char *except_ek)
{
    HKEY e, bus, id;
    char bn[100], dn[200], in[200], busk[600], idk[600], ik[600], v[128];
    DWORD i, j, k;
    int used = 0;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, REG_ENUM, 0, KEY_READ, &e) != ERROR_SUCCESS)
        return 1;                               /* cannot tell: keep it */
    for (i = 0; !used && RegEnumKeyA(e, i, bn, sizeof(bn)) == ERROR_SUCCESS; i++) {
        join(busk, REG_ENUM, bn);
        if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, busk, 0, KEY_READ, &bus) != ERROR_SUCCESS)
            continue;
        for (j = 0; !used && RegEnumKeyA(bus, j, dn, sizeof(dn)) == ERROR_SUCCESS; j++) {
            join(idk, busk, dn);
            if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, idk, 0, KEY_READ, &id) != ERROR_SUCCESS)
                continue;
            for (k = 0; !used && RegEnumKeyA(id, k, in, sizeof(in)) == ERROR_SUCCESS; k++) {
                join(ik, idk, in);
                if (lstrcmpiA(ik, except_ek) != 0 && reg_str(ik, "Driver", v, sizeof(v)) && !lstrcmpiA(v, drv))
                    used = 1;
            }
            RegCloseKey(id);
        }
        RegCloseKey(bus);
    }
    RegCloseKey(e);
    return used;
}

/* the device and its driver key: deleted (Device Manager's
 * Remove). The driver key stays while another device uses it; the device id
 * key goes once no instance is left. */
static void remove_device(const char *dev_key)
{
    char ek[600], drv[128], ck[600], parent[600];
    HKEY p;
    int i;
    /* a device's key is "<bus>\<id>\<instance>"; never a whole branch of
     * Enum, whatever a damaged Bindings value or record names */
    for (i = 0; dev_key[i] && dev_key[i] != '\\'; i++)
        ;
    if (!i || !dev_key[i] || !dev_key[i + 1] || dev_key[lstrlenA(dev_key) - 1] == '\\')
        return;
    enum_key(ek, dev_key);
    if (reg_str(ek, "Driver", drv, sizeof(drv)) && !driver_in_use(drv, ek)) {
        class_key(ck, drv);
        delete_tree(ck);
    }
    delete_tree(ek);
    lstrcpyA(parent, ek);
    for (i = lstrlenA(parent); i > 0 && parent[i - 1] != '\\'; i--)
        ;
    if (i > 0) {
        char sub[200];
        parent[i - 1] = 0;
        if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, parent, 0, KEY_READ, &p) == ERROR_SUCCESS) {
            int empty = RegEnumKeyA(p, 0, sub, sizeof(sub)) != ERROR_SUCCESS;
            RegCloseKey(p);
            if (empty)
                RegDeleteKeyA(HKEY_LOCAL_MACHINE, parent);
        }
    }
}

/* "Disable in this hardware profile": CSConfigFlags under Config\NNNN\Enum */
static void enable_in_profiles(const char *dev_key)
{
    HKEY c;
    char prof[16], k[600];
    DWORD i;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Config", 0, KEY_READ, &c) != ERROR_SUCCESS)
        return;
    for (i = 0; RegEnumKeyA(c, i, prof, sizeof(prof)) == ERROR_SUCCESS; i++) {
        HKEY e;
        wsprintfA(k, "Config\\%s\\Enum\\%s", prof, dev_key);
        if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, k, 0, KEY_ALL_ACCESS, &e) == ERROR_SUCCESS) {
            DWORD zero = 0;
            RegCloseKey(e);
            {
                HKEY w;
                if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, k, 0, KEY_SET_VALUE, &w) == ERROR_SUCCESS) {
                    RegSetValueExA(w, "CSConfigFlags", 0, REG_BINARY, (const BYTE *)&zero, 4);
                    RegCloseKey(w);
                }
            }
        }
    }
    RegCloseKey(c);
}

/* writes an embedded INF to INF\OTHER without its CopyFiles lines */
static int put_inf(int res, const char *name)
{
    static char buf[32768];
    char path[MAX_PATH];
    DWORD size, o = 0, i = 0, w;
    const BYTE *inf = payload(res, &size);
    HANDLE f;
    if (!inf || size >= sizeof(buf))
        return 0;
    while (i < size) {
        DWORD start = i, k = i;
        while (i < size && inf[i] != '\n')
            i++;
        if (i < size)
            i++;
        while (k < i && (inf[k] == ' ' || inf[k] == '\t'))
            k++;
        if (i - k >= 9) {
            char word[10];
            int n;
            for (n = 0; n < 9; n++)
                word[n] = (char)(inf[k + n] | 0x20);
            word[9] = 0;
            if (!lstrcmpA(word, "copyfiles"))
                continue;
        }
        while (start < i)
            buf[o++] = (char)inf[start++];
    }
    GetWindowsDirectoryA(path, MAX_PATH);
    cat(path, "\\INF\\OTHER", MAX_PATH);
    CreateDirectoryA(path, 0);
    cat(path, "\\", MAX_PATH);
    cat(path, name, MAX_PATH);
    f = CreateFileA(path, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
    if (f == INVALID_HANDLE_VALUE)
        return 0;
    WriteFile(f, buf, o, &w, 0);
    CloseHandle(f);
    return w == o;
}

static int put_file(int res, const char *dir, const char *name)
{
    char path[MAX_PATH];
    DWORD size, w;
    const BYTE *data = payload(res, &size);
    HANDLE f;
    if (!data)
        return 0;
    lstrcpyA(path, dir);
    cat(path, "\\", MAX_PATH);
    cat(path, name, MAX_PATH);
    f = CreateFileA(path, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
    if (f == INVALID_HANDLE_VALUE)
        return 0;
    WriteFile(f, data, size, &w, 0);
    CloseHandle(f);
    return w == size;
}

/* ------------------------------------------------------------ the drivers */

/* How a driver gets onto a device: the Windows way. Windows 98 has no call a
 * setup program may use to install a driver on a device (Microsoft KB 324409);
 * what it supports is its own installer finding an INF for a device it
 * detects (KB 200842: Remove in Device Manager, restart). So: the driver's
 * file and its INF are put on the disk, the device is removed as Device
 * Manager's Remove does, and at the restart Windows finds it again, picks
 * our INF by the device's id and installs it itself, with every registry
 * entry written by Windows' installer. A device that already runs our driver
 * and works is left alone: only the file and the INF are replaced. */
static int has_ci(const char *hay, const char *needle);
static int starts_ci(const char *s, const char *with);
static void remove_any(const char *dev_key);
#define DEV_KEY 300                 /* room for a device's key under Enum */
static int find_devices(const char *inf, const char *sys, char out[][DEV_KEY], int max);

static int dev_fine(const struct dev *d)
{
    return d->present && !d->problem && d->verdict != V_PROBLEM && d->verdict != V_DISABLED &&
           d->verdict != V_MISSING_FILE && d->verdict != V_NO_DRIVER;
}

/* does the device run this driver file of ours, and work? */
static int runs(const struct dev *d, const char *file)
{
    return dev_fine(d) && (has_ci(d->port, file) || has_ci(d->ntmp, file) || has_ci(d->vxds, file));
}

/* the driver database Windows keeps of the INF files: it builds a new one at
 * the next driver search, with the INFs just written */
static void drop_driver_index(void)
{
    char dir[MAX_PATH], p[MAX_PATH];
    GetWindowsDirectoryA(dir, MAX_PATH);
    cat(dir, "\\INF", MAX_PATH);
    lstrcpyA(p, dir);
    cat(p, "\\DRVIDX.BIN", MAX_PATH);
    DeleteFileA(p);
    lstrcpyA(p, dir);
    cat(p, "\\DRVDATA.BIN", MAX_PATH);
    DeleteFileA(p);
}

static void windows_installs(const struct dev *d)
{
    enable_in_profiles(d->key);     /* "disabled in this hardware profile" outlives a Remove */
    remove_any(d->key);
    drop_driver_index();
}

/* a USB device as a whole: the device and the interfaces Windows' composite
 * driver split it into ("USB\VID_04F2&PID_B172&MI_00\..."), which nobody
 * enumerates any more once one driver takes the whole device */
static void windows_installs_usb(const struct dev *d)
{
    static char keys[16][300];
    HKEY usb, id;
    char base[200], dn[200], in[200], k[600];
    DWORD i, j;
    int n = 0, slash = 0, b;
    for (b = 0; d->key[b] && b < (int)sizeof(base) - 1; b++) {
        if (d->key[b] == '\\' && ++slash == 2)
            break;
        base[b] = d->key[b];
    }
    base[b] = 0;
    for (b = 0; base[b]; b++)
        if (starts_ci(base + b, "&MI_"))
            base[b] = 0;
    b = lstrlenA(base);
    join(k, REG_ENUM, "USB");
    if (b > 4 && RegOpenKeyExA(HKEY_LOCAL_MACHINE, k, 0, KEY_READ, &usb) == ERROR_SUCCESS) {
        for (i = 0; RegEnumKeyA(usb, i, dn, sizeof(dn)) == ERROR_SUCCESS; i++) {
            char idk[600];
            if (!starts_ci(dn, base + 4) || (dn[b - 4] && !starts_ci(dn + b - 4, "&MI_")))
                continue;
            join(idk, k, dn);
            if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, idk, 0, KEY_READ, &id) != ERROR_SUCCESS)
                continue;
            for (j = 0; n < 16 && RegEnumKeyA(id, j, in, sizeof(in)) == ERROR_SUCCESS; j++)
                if (lstrlenA(dn) + lstrlenA(in) + 6 < 300)
                    wsprintfA(keys[n++], "USB\\%s\\%s", dn, in);
            RegCloseKey(id);
        }
        RegCloseKey(usb);
    }
    enable_in_profiles(d->key);
    while (n > 0)
        remove_any(keys[--n]);
    remove_any(d->key);
    drop_driver_index();
}

#define BY_WINDOWS "Windows installs it at the restart"

/* a device that needs no driver: a System device with its proper name */
static int fix_name_only(const struct dev *d, char *result)
{
    char ids[20];
    dev_bus_ids(d->key, ids);
    if (!fix_null_name(ids))
        return 0;
    if (!put_inf(RES_SYSNUL_INF, "SYSNUL98.INF")) {
        lstrcpyA(result, "SYSNUL98.INF could not be written to INF\\OTHER");
        return 0;
    }
    if (dev_fine(d) && !lstrcmpiA(d->cls, "System") &&
        !lstrcmpiA(d->provider, PROVIDER)) {
        lstrcpyA(result, "named");          /* named already: nothing to set up again */
        return 1;
    }

    /* the second display function: its monitor goes with the display driver */
    if (fix_second_head(ids)) {
        HKEY m, id;
        char dev[200], inst[200], mk[600], ik[600], dk[300];
        DWORD i, j;
        join(mk, REG_ENUM, "MONITOR");
        if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, mk, 0, KEY_READ, &m) == ERROR_SUCCESS) {
            for (i = 0; RegEnumKeyA(m, i, dev, sizeof(dev)) == ERROR_SUCCESS; i++) {
                join(ik, mk, dev);
                if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, ik, 0, KEY_READ, &id) != ERROR_SUCCESS)
                    continue;
                for (j = 0; RegEnumKeyA(id, j, inst, sizeof(inst)) == ERROR_SUCCESS;) {
                    /* this function's own monitor: "...DEV_27A6..." for "PCI 8086:27A6" */
                    char *p = inst;
                    int hit = 0, c;
                    for (; *p && !hit; p++) {
                        if (!((p[0] | 32) == 'd' && (p[1] | 32) == 'e' && (p[2] | 32) == 'v' && p[3] == '_'))
                            continue;
                        for (c = 0; c < 4 && p[4 + c] && (p[4 + c] | 32) == (ids[9 + c] | 32); c++)
                            ;
                        hit = c == 4;
                    }
                    if (!hit) {
                        j++;
                        continue;
                    }
                    wsprintfA(dk, "MONITOR\\%s\\%s", dev, inst);
                    remove_device(dk);      /* enumeration restarts at the same index */
                }
                RegCloseKey(id);
            }
            RegCloseKey(m);
        }
    }
    windows_installs(d);
    lstrcpyA(result, BY_WINDOWS);
    return 1;
}

/* the VAIO's touchpad: only its name (Microsoft's PS/2 mouse driver stays) */
static int fix_touchpad(const struct dev *d, char *result)
{
    char ek[600], drv[128], ck[600];
    static const char *name = "PS/2 Touchpad";
    enum_key(ek, d->key);
    if (!key_exists(ek)) {
        lstrcpyA(result, "its registry entry was not found");
        return 0;
    }
    reg_set(ek, "DeviceDesc", name);
    if (reg_str(ek, "Driver", drv, sizeof(drv)) && drv[0]) {
        class_key(ck, drv);
        reg_set(ck, "DriverDesc", name);
    }
    lstrcpyA(result, "named");
    return 1;
}

static int fix_panel(const struct dev *d, char *result)
{
    char ek[600], drv[128], ck[600], modes[600];
    static const char *name = "Sony VAIO W LCD panel (1366x768)";
    enum_key(ek, d->key);
    if (!reg_str(ek, "Driver", drv, sizeof(drv))) {
        lstrcpyA(result, "the monitor has no driver entry");
        return 0;
    }
    class_key(ck, drv);
    join(modes, ck, "MODES");
    delete_tree(modes);
    reg_set(ck, "DriverDesc", name);
    reg_set(ck, "ProviderName", PROVIDER);
    reg_set(ck, "DriverDate", "11-23-2026");
    reg_set(ck, "InfPath", "VAIOLCD.INF");
    reg_set(ck, "InfSection", "VAIOLCD");
    reg_set(ck, "MaxResolution", "1366,768");
    reg_set(ck, "DPMS", "1");
    join(modes, ck, "MODES\\1366,768");
    reg_set(modes, "Mode1", "30.0-50.0,56.0-61.0,+,+");
    reg_set(ek, "DeviceDesc", name);
    reg_set(ek, "Mfg", "Sony");
    put_inf(RES_VAIOLCD_INF, "VAIOLCD.INF");
    lstrcpyA(result, "set");
    return 1;
}

static int fix_ricoh_sd(const struct dev *d, char *result)
{
    char dir[MAX_PATH];
    GetSystemDirectoryA(dir, MAX_PATH);
    cat(dir, "\\IOSUBSYS", MAX_PATH);
    if (!put_file(RES_RICOHSD_MPD, dir, "RICOHSD.MPD")) {
        lstrcpyA(result, "RICOHSD.MPD could not be copied to SYSTEM\\IOSUBSYS");
        return 0;
    }
    if (!put_inf(RES_RICOHSD_INF, "RICOHSD.INF")) {
        lstrcpyA(result, "RICOHSD.INF could not be written to INF\\OTHER");
        return 0;
    }
    if (runs(d, "RICOHSD.MPD")) {
        lstrcpyA(result, "installed");
        return 1;
    }
    windows_installs(d);
    lstrcpyA(result, BY_WINDOWS);
    return 1;
}

/* is any Bindings value anywhere under Enum\Network (other than in
 * skip_owner) naming this component instance ("VREDIR\0001")? */
static int bound_elsewhere(const char *inst, const char *skip_owner)
{
    HKEY n, c, b;
    char comp[100], num[100], ck[600], bk[600], owner[200], val[200];
    DWORD i, j, k, vl;
    int found = 0;
    join(ck, REG_ENUM, "Network");
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, ck, 0, KEY_READ, &n) != ERROR_SUCCESS)
        return 0;
    for (i = 0; !found && RegEnumKeyA(n, i, comp, sizeof(comp)) == ERROR_SUCCESS; i++) {
        char cpath[600];
        join(cpath, ck, comp);
        if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, cpath, 0, KEY_READ, &c) != ERROR_SUCCESS)
            continue;
        for (j = 0; !found && RegEnumKeyA(c, j, num, sizeof(num)) == ERROR_SUCCESS; j++) {
            wsprintfA(owner, "%s\\%s", comp, num);
            if (!lstrcmpiA(owner, skip_owner))
                continue;
            wsprintfA(bk, "%s\\%s\\Bindings", cpath, num);
            if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, bk, 0, KEY_READ, &b) != ERROR_SUCCESS)
                continue;
            for (k = 0;; k++) {
                vl = sizeof(val);
                if (RegEnumValueA(b, k, val, &vl, 0, 0, 0, 0) != ERROR_SUCCESS)
                    break;
                if (!lstrcmpiA(val, inst)) {
                    found = 1;
                    break;
                }
            }
            RegCloseKey(b);
        }
        RegCloseKey(c);
    }
    RegCloseKey(n);
    return found;
}

/* the values of <enum key>\Bindings ("MSTCP\0001", ...), up to max */
static int bindings_of(const char *ek, char list[][100], int max)
{
    HKEY b;
    char bk[600];
    DWORD i, vl;
    int n = 0;
    join(bk, ek, "Bindings");
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, bk, 0, KEY_READ, &b) != ERROR_SUCCESS)
        return 0;
    for (i = 0; n < max; i++) {
        vl = sizeof(list[0]);
        if (RegEnumValueA(b, i, list[n], &vl, 0, 0, 0, 0) != ERROR_SUCCESS)
            break;
        n++;
    }
    RegCloseKey(b);
    return n;
}

/* a network adapter, the protocol instances bound to it, and the client /
 * service instances that only those protocols used */
static int fix_remove_net(const struct dev *d, char *result)
{
    char ek[600], protos[16][100], clients[16][100], pk[600], nk[300];
    int np, nc, i, j, removed = 0;
    enum_key(ek, d->key);
    np = bindings_of(ek, protos, 16);
    for (i = 0; i < np; i++) {
        wsprintfA(nk, "Network\\%s", protos[i]);
        enum_key(pk, nk);
        nc = bindings_of(pk, clients, 16);
        for (j = 0; j < nc; j++) {
            char cn[300];
            if (bound_elsewhere(clients[j], protos[i]))
                continue;
            wsprintfA(cn, "Network\\%s", clients[j]);
            remove_device(cn);
            removed++;
        }
        remove_device(nk);
        removed++;
    }
    remove_device(d->key);
    wsprintfA(result, "removed, with %d network component%s bound only to it", removed, removed == 1 ? "" : "s");
    return 1;
}

/* RICOHMS.MPD for the Memory Stick reader: an NT miniport like RICOHSD.MPD */
static int fix_ricoh_ms(const struct dev *d, char *result)
{
    char dir[MAX_PATH];
    GetSystemDirectoryA(dir, MAX_PATH);
    cat(dir, "\\IOSUBSYS", MAX_PATH);
    if (!put_file(RES_RICOHMS_MPD, dir, "RICOHMS.MPD")) {
        lstrcpyA(result, "RICOHMS.MPD could not be copied to SYSTEM\\IOSUBSYS");
        return 0;
    }
    if (!put_inf(RES_RICOHMS_INF, "RICOHMS.INF")) {
        lstrcpyA(result, "RICOHMS.INF could not be written to INF\\OTHER");
        return 0;
    }
    if (runs(d, "RICOHMS.MPD")) {
        lstrcpyA(result, "installed");
        return 1;
    }
    windows_installs(d);
    lstrcpyA(result, BY_WINDOWS);
    return 1;
}

/* a fixed letter for a card reader's disk: the values Device Manager's
 * "Reserved drive letters" writes (start + end letter, and the current one) */
static int fix_drive_letter(const struct dev *d, char *result)
{
    char ek[600], range[3], cur[2];
    char want = fix_reader_letter(d);
    if (!want) {
        lstrcpyA(result, "not a card reader's disk");
        return 0;
    }
    enum_key(ek, d->key);
    range[0] = range[1] = want;
    range[2] = 0;
    cur[0] = want;
    cur[1] = 0;
    reg_set(ek, "UserDriveLetterAssignment", range);
    reg_set(ek, "CurrentDriveLetterAssignment", cur);
    wsprintfA(result, "%c: reserved", want);
    return 1;
}

/* the camera test driver W98CAM.SYS on the whole USB camera */
/* runs one section of a Windows INF (C:\WINDOWS\INF\<inf>) with Windows'
 * own installer, as an INF's Needs= would; waits for it, keeping our window
 * alive (Windows may show its "insert the Windows 98 CD" dialog) */
static int run_inf_section(const char *inf, const char *section)
{
    char path[MAX_PATH], cmd[700];
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    DWORD t0 = GetTickCount();
    GetWindowsDirectoryA(path, MAX_PATH);
    cat(path, "\\INF\\", MAX_PATH);
    cat(path, inf, MAX_PATH);
    if (GetFileAttributesA(path) == 0xFFFFFFFFu)
        return 0;
    wsprintfA(cmd, "RUNDLL.EXE SETUPX.DLL,InstallHinfSection %s 0 %s", section, path);
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    if (!CreateProcessA(0, cmd, 0, 0, FALSE, 0, 0, 0, &si, &pi))
        return 0;
    while (GetTickCount() - t0 < 600000 &&
           MsgWaitForMultipleObjects(1, &pi.hProcess, FALSE, 600000, QS_ALLINPUT) == WAIT_OBJECT_0 + 1) {
        MSG m;
        while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessageA(&m);
        }
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return 1;
}

/* the camera driver: W98CAM.SYS (stream class) on the whole USB camera,
 * Windows' video capture support (KS.INF, KSCAPTUR.INF) when it is missing.
 * The driver registers its capture interfaces itself (KsProxy CLSID, name),
 * which is the rest of what W98CAM.INF would do (webcam/docs/KS-NOTES.md). */
static int fix_webcam(const struct dev *d, const struct scan_result *r, char *result)
{
    char dir[MAX_PATH];
    int ks = 1, cap = 1;
    GetWindowsDirectoryA(dir, MAX_PATH);
    cat(dir, "\\SYSTEM32\\DRIVERS", MAX_PATH);
    if (!put_file(RES_W98CAM_SYS, dir, "W98CAM.SYS") && GetFileAttributesA(dir) == 0xFFFFFFFFu) {
        lstrcpyA(result, "W98CAM.SYS could not be copied to SYSTEM32\\DRIVERS");
        return 0;
    }   /* in use: VAIOSETUP already swapped it in for the next start (WININIT.INI) */
    if (!put_inf(RES_W98CAM_INF, "W98CAM.INF")) {
        lstrcpyA(result, "W98CAM.INF could not be written to INF\\OTHER");
        return 0;
    }
    /* Windows' own video capture support, which the INF asks for (Needs=):
     * set up now, so its "insert the Windows 98 CD" comes while Setup is on
     * the screen and not during the restart */
    if (r->ks_missing)
        ks = run_inf_section("KS.INF", "KS.Registration");
    if (r->kscap_missing)
        cap = run_inf_section("KSCAPTUR.INF", "KSCAPTUR.Registration");
    if (!runs(d, "W98CAM.SYS"))
        windows_installs_usb(d);
    if (!ks || !cap)
        wsprintfA(result, "%s; Windows' %s could not be run (missing from C:\\WINDOWS\\INF?)",
                  runs(d, "W98CAM.SYS") ? "installed" : BY_WINDOWS, !ks ? "KS.INF" : "KSCAPTUR.INF");
    else
        lstrcpyA(result, runs(d, "W98CAM.SYS") ? "installed" : BY_WINDOWS);
    return 1;
}

/* ------------------------------------------------------------ audio */

/* WDMHDA (HDA.SYS, Andrew Hoffman's HD Audio driver, unchanged) for the
 * sound: the file and its INF, and Windows installs the controller from it.
 * The INF asks for Windows' WDM audio support (AlsoInstall=): set up now, so
 * "insert the Windows 98 CD" comes while Setup is on the screen. */
static int fix_audio(const struct dev *d, const struct scan_result *r, char *result)
{
    char dir[MAX_PATH];
    GetWindowsDirectoryA(dir, MAX_PATH);
    cat(dir, "\\SYSTEM32\\DRIVERS", MAX_PATH);
    if (!install_file(RES_HDA_SYS, dir, "HDA.SYS", "audio driver")) {
        lstrcpyA(result, "HDA.SYS could not be copied to SYSTEM32\\DRIVERS");
        return 0;
    }
    if (!put_inf(RES_HDA_INF, "HDA.INF")) {
        lstrcpyA(result, "HDA.INF could not be written to INF\\OTHER");
        return 0;
    }
    if (runs(d, "HDA.SYS")) {
        lstrcpyA(result, "installed");
        return 1;
    }
    if (r->ks_missing)
        run_inf_section("KS.INF", "KS.Registration");
    run_inf_section("WDMAUDIO.INF", "WDMAUDIO.Registration");
    windows_installs(d);
    lstrcpyA(result, BY_WINDOWS);
    return 1;
}

/* ------------------------------------------------------------ display */

/* Velocity9x (Michael Dale's display driver, GPL 3, unchanged) for the
 * graphics chip: the files its INF copies to SYSTEM, the INF, and Windows
 * installs the adapter from it. */
static const struct { int res; const char *name; int keep_newer; } v9x_files[] = {
    { RES_V9X_DISP,   "V9XDISP.DRV",  0 }, { RES_V9X_MINI,   "V9XMINI.VXD",  0 },
    { RES_V9X_SETP,   "V9XSETP.DLL",  0 }, { RES_V9X_HAL,    "V9XHAL.DLL",   0 },
    { RES_V9X_GL,     "V9XGL.DLL",    0 }, { RES_V9X_3DCIF,  "ATI3DCIF.DLL", 0 },
    { RES_V9X_TRACE,  "V9XTRACE.EXE", 0 }, { RES_V9X_UPD,    "V9XUPD.EXE",   0 },
    /* as the INF has it: a newer Glide, such as a 3dfx card's own, is kept */
    { RES_V9X_GLIDE2, "GLIDE2X.DLL",  1 }, { RES_V9X_GLIDE3, "GLIDE3X.DLL",  1 },
};
#define NV9X ((int)(sizeof(v9x_files) / sizeof(v9x_files[0])))

static int low(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

static int mem_find(const BYTE *b, DWORD n, const BYTE *what, DWORD len)
{
    DWORD i, j;
    for (i = 0; i + len <= n; i++) {
        for (j = 0; j < len && b[i + j] == what[j]; j++)
            ;
        if (j == len)
            return (int)i;
    }
    return -1;
}

/* the file version in a program's version resource (VS_FIXEDFILEINFO); 0 = none */
static int file_ver(const BYTE *b, DWORD n, DWORD *ms, DWORD *ls)
{
    static const BYTE sig[4] = { 0xBD, 0x04, 0xEF, 0xFE };
    int i = mem_find(b, n, sig, 4);
    if (i < 0 || (DWORD)i + 16 > n)
        return 0;
    *ms = b[i + 8] | b[i + 9] << 8 | b[i + 10] << 16 | (DWORD)b[i + 11] << 24;
    *ls = b[i + 12] | b[i + 13] << 8 | b[i + 14] << 16 | (DWORD)b[i + 15] << 24;
    return 1;
}

static BYTE *read_whole(const char *path, DWORD *size)
{
    HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
    BYTE *b = 0;
    DWORD n = 0;
    if (f == INVALID_HANDLE_VALUE)
        return 0;
    *size = GetFileSize(f, 0);
    if (*size && *size < 0x1000000u && (b = (BYTE *)GlobalAlloc(GMEM_FIXED, *size)) != 0 &&
        (!ReadFile(f, b, *size, &n, 0) || n != *size)) {
        GlobalFree((HGLOBAL)b);
        b = 0;
    }
    CloseHandle(f);
    return b;
}

/* what a Glide DLL in SYSTEM is: 0 none there, 1 Velocity9x's, 2 someone
 * else's and not newer than ours, 3 someone else's and newer */
static int glide_there(const char *name, int res)
{
    static const BYTE v9x[] = { 'V',0,'e',0,'l',0,'o',0,'c',0,'i',0,'t',0,'y',0,'9',0,'x',0 };
    char path[MAX_PATH];
    DWORD n, pn, ms, ls, pms, pls;
    const BYTE *ours = res ? payload(res, &pn) : 0;
    BYTE *b;
    int what = 2;
    GetSystemDirectoryA(path, MAX_PATH);
    cat(path, "\\", MAX_PATH);
    cat(path, name, MAX_PATH);
    b = read_whole(path, &n);
    if (!b)
        return 0;
    if (mem_find(b, n, v9x, sizeof(v9x)) >= 0)
        what = 1;
    else if (ours && file_ver(b, n, &ms, &ls) && file_ver(ours, pn, &pms, &pls) &&
             (ms > pms || (ms == pms && ls > pls)))
        what = 3;
    GlobalFree((HGLOBAL)b);
    return what;
}

/* an INF of the same driver that a Have Disk install left in INF\OTHER
 * ("<provider>VELOCITY9X.INF"): it still copies files, so Windows would ask
 * for a disk if it picked that one */
static void drop_have_disk_infs(const char *inf)
{
    char dir[MAX_PATH], pat[MAX_PATH], p[MAX_PATH];
    WIN32_FIND_DATAA fd;
    HANDLE h;
    GetWindowsDirectoryA(dir, MAX_PATH);
    cat(dir, "\\INF\\OTHER\\", MAX_PATH);
    lstrcpyA(pat, dir);
    cat(pat, "*", MAX_PATH);
    cat(pat, inf, MAX_PATH);
    h = FindFirstFileA(pat, &fd);
    if (h == INVALID_HANDLE_VALUE)
        return;
    do {
        if (lstrcmpiA(fd.cFileName, inf)) {
            lstrcpyA(p, dir);
            cat(p, fd.cFileName, MAX_PATH);
            DeleteFileA(p);
        }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
}

/* The INF's entries that are not the adapter's own (the Display Properties
 * page, OpenGL, what runs at the start): for an adapter that runs the driver
 * already and is not installed again. Windows' installer writes them, from
 * the INF's own lines. */
static void v9x_global_entries(void)
{
    static char out[8192];
    static const char head[] = "[Version]\r\nSignature=\"$CHICAGO$\"\r\n[Global]\r\nAddReg=Global.Reg\r\n[Global.Reg]\r\n";
    static const char sect[] = "[velocity9x.registry]";
    char path[MAX_PATH];
    DWORD size, i = 0, o, w;
    const BYTE *inf = payload(RES_V9X_INF, &size);
    HANDLE f;
    int in = 0, lines = 0;
    if (!inf)
        return;
    lstrcpyA(out, head);
    o = sizeof(head) - 1;
    while (i < size) {
        DWORD start = i, k, n;
        while (i < size && inf[i] != '\n')
            i++;
        if (i < size)
            i++;
        for (k = start; k < i && (inf[k] == ' ' || inf[k] == '\t'); k++)
            ;
        if (k < i && inf[k] == '[') {
            for (n = 0; sect[n] && k + n < i && low(inf[k + n]) == sect[n]; n++)
                ;
            in = !sect[n];
            continue;
        }
        if (!in || i - k < 5 || (inf[k] | 0x20) != 'h' || (inf[k + 1] | 0x20) != 'k' ||
            ((inf[k + 2] | 0x20) != 'l' && (inf[k + 2] | 0x20) != 'c') || o + (i - start) + 3 > sizeof(out))
            continue;
        while (start < i)
            out[o++] = (char)inf[start++];
        if (out[o - 1] != '\n') {
            out[o++] = '\r';
            out[o++] = '\n';
        }
        lines++;
    }
    if (!lines)
        return;
    GetWindowsDirectoryA(path, MAX_PATH);
    cat(path, "\\INF\\V9XGLOB.INF", MAX_PATH);
    f = CreateFileA(path, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
    if (f == INVALID_HANDLE_VALUE)
        return;
    WriteFile(f, out, o, &w, 0);
    CloseHandle(f);
    run_inf_section("V9XGLOB.INF", "Global");
    DeleteFileA(path);
}

static int fix_display(const struct dev *d, char *result)
{
    char sys[MAX_PATH];
    int i, ours = dev_fine(d) && has_ci(d->desc, "Velocity9x");
    GetSystemDirectoryA(sys, MAX_PATH);
    for (i = 0; i < NV9X; i++) {
        if (v9x_files[i].keep_newer && glide_there(v9x_files[i].name, v9x_files[i].res) == 3)
            continue;
        if (!install_file(v9x_files[i].res, sys, v9x_files[i].name, "display driver")) {
            wsprintfA(result, "%s could not be copied to SYSTEM", v9x_files[i].name);
            return 0;
        }
    }
    if (!ours)
        drop_have_disk_infs("VELOCITY9X.INF");
    if (!put_inf(RES_V9X_INF, "VELOCITY9X.INF")) {
        lstrcpyA(result, "VELOCITY9X.INF could not be written to INF\\OTHER");
        return 0;
    }
    if (ours) {
        v9x_global_entries();
        lstrcpyA(result, "installed");
        return 1;
    }
    windows_installs(d);
    lstrcpyA(result, BY_WINDOWS);
    return 1;
}

/* what Velocity9x's INF wrote outside the adapter's own keys */
static void v9x_undo(void)
{
    static const char *clsid = "{91925DA2-2EF0-4E20-B4E9-A53ED37E14B1}";
    static const struct { const char *key, *value; } vals[] = {
        { "Software\\Microsoft\\Windows\\CurrentVersion\\Shell Extensions\\Approved", 0 },
        { "Software\\Microsoft\\Windows\\CurrentVersion\\Run", "V9xSyncModes" },
        { "Software\\Microsoft\\Windows\\CurrentVersion\\RunOnce", "V9xSettingsPage" },
        { "Software\\Microsoft\\Windows\\CurrentVersion\\OpenGLDrivers", "Velocity9x" },
    };
    char key[300];
    HKEY k;
    int i;
    join(key, "Software\\Classes\\CLSID", clsid);
    delete_tree(key);
    delete_tree("Software\\Microsoft\\Windows\\CurrentVersion\\Controls Folder\\Display\\shellex\\"
                "PropertySheetHandlers\\Velocity9x");
    for (i = 0; i < (int)(sizeof(vals) / sizeof(vals[0])); i++)
        if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, vals[i].key, 0, KEY_ALL_ACCESS, &k) == ERROR_SUCCESS) {
            RegDeleteValueA(k, vals[i].value ? vals[i].value : clsid);
            RegCloseKey(k);
        }
}

/* ------------------------------------------------------------ AUTOEXEC.BAT */

static int up(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }

static int starts_ci(const char *s, const char *with)
{
    for (; *with; s++, with++)
        if (up(*s) != up(*with))
            return 0;
    return 1;
}

/* "net start" on the line (any path in front, as C:\WINDOWS\NET START) */
static int is_net_start(const char *s, const char *end)
{
    for (; s + 9 <= end; s++)
        if (starts_ci(s, "NET START") || starts_ci(s, "NET.EXE START"))
            return 1;
    return 0;
}

/* AUTOEXEC.BAT's "net start" loads the DOS driver, which must not run next to
 * the Windows 98 one: each such line becomes "REM [L1C98] <line>". Returns 1
 * when the file changed. An uninstall finds its lines by the mark, which
 * every version has written. */
#define ETH_REM "REM [L1C98] "
static char ae_in[32768], ae_out[sizeof(ae_in) + 2048];

static int autoexec_net_start(void)
{
    char path[MAX_PATH];
    HANDLE f;
    DWORD n = 0, i, start, o = 0, w;
    int existed;
    GetWindowsDirectoryA(path, MAX_PATH);
    path[3] = 0;                                    /* "C:\" */
    cat(path, "AUTOEXEC.BAT", MAX_PATH);
    existed = GetFileAttributesA(path) != 0xFFFFFFFFu;
    if (existed) {
        f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
        if (f == INVALID_HANDLE_VALUE)
            return 0;
        if (!ReadFile(f, ae_in, sizeof(ae_in) - 1, &n, 0) || n >= sizeof(ae_in) - 1) {
            CloseHandle(f);
            return 0;
        }
        CloseHandle(f);
    }
    ae_in[n] = 0;                                   /* the prefix checks stop here */
    for (i = start = 0; i <= n; i++) {
        const char *ln, *end;
        DWORD k, skip = 0;
        if (i < n && ae_in[i] != '\n')
            continue;
        ln = ae_in + start;
        end = ae_in + i;
        while (ln + skip < end && (ln[skip] == ' ' || ln[skip] == '\t' || ln[skip] == '@'))
            skip++;
        if (!starts_ci(ln + skip, "REM") && is_net_start(ln, end))
            for (k = 0; ETH_REM[k]; k++)
                ae_out[o++] = ETH_REM[k];
        for (k = start; k < i + (i < n); k++)
            ae_out[o++] = ae_in[k];
        start = i + 1;
    }
    if (o == n && !memcmp(ae_in, ae_out, n))
        return 0;
    SetFileAttributesA(path, FILE_ATTRIBUTE_NORMAL);
    f = CreateFileA(path, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
    if (f == INVALID_HANDLE_VALUE)
        return 0;
    WriteFile(f, ae_out, o, &w, 0);
    CloseHandle(f);
    return w == o;
}

/* ------------------------------------------------------------ the network adapters */

static void net_res(const struct net_adapter *a, int *sys, int *inf)
{
    *sys = a->kind == FX_WIFI ? RES_W98ATH_SYS : RES_W98ALC_SYS;
    *inf = a->kind == FX_WIFI ? RES_W98ATH_INF : RES_W98ALC_INF;
}

/* the adapter's full device ids, which is how its keys under Enum\PCI are
 * named ("PCI\VEN_168C&DEV_002B&SUBSYS_E034105B&REV_01"): up to max */
#define NET_IDS 4
static int net_exact_ids(const struct net_adapter *a, char ids[][200], int max)
{
    HKEY pci;
    char name[200];
    DWORD i;
    int n = 0, lp = lstrlenA(a->pci);
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, REG_ENUM "\\PCI", 0, KEY_READ, &pci) != ERROR_SUCCESS)
        return 0;
    for (i = 0; n < max && RegEnumKeyA(pci, i, name, sizeof(name)) == ERROR_SUCCESS; i++)
        if (starts_ci(name, a->pci) && name[lp] == '&' && lstrlenA(name) < 190)
            wsprintfA(ids[n++], "PCI\\%s", name);
    RegCloseKey(pci);
    return n;
}

/* the adapter's INF to INF\OTHER under this name, as net_inf_prepare makes
 * it: no CopyFiles lines, and this computer's adapter named by its full id,
 * so Windows takes this INF and not one that only knows the chip. While the
 * adapter has no key under Enum\PCI (an install removed it and Windows has
 * not restarted yet) an INF that is there stays as it is: it names the id,
 * which nothing can tell now. */
static int put_net_inf(const struct net_adapter *a, const char *name)
{
    static char buf[32768];
    static char ids[NET_IDS][200];
    const char *list[NET_IDS];
    char path[MAX_PATH];
    DWORD size, w;
    unsigned o;
    int n, i, sys, inf;
    const BYTE *data;
    HANDLE f;
    net_res(a, &sys, &inf);
    data = payload(inf, &size);
    if (!data)
        return 0;
    n = net_exact_ids(a, ids, NET_IDS);
    for (i = 0; i < n; i++)
        list[i] = ids[i];
    o = net_inf_prepare(a, (const char *)data, size, buf, sizeof(buf), list, n);
    if (!o)
        return 0;
    GetWindowsDirectoryA(path, MAX_PATH);
    cat(path, "\\INF\\OTHER", MAX_PATH);
    CreateDirectoryA(path, 0);
    cat(path, "\\", MAX_PATH);
    cat(path, name, MAX_PATH);
    if (!n && GetFileAttributesA(path) != 0xFFFFFFFFu)
        return 1;
    SetFileAttributesA(path, FILE_ATTRIBUTE_NORMAL);
    f = CreateFileA(path, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
    if (f == INVALID_HANDLE_VALUE)
        return 0;
    WriteFile(f, buf, o, &w, 0);
    CloseHandle(f);
    return w == o;
}

/* INF\OTHER without other copies of the open driver's INF (net_inf_role
 * says which files those are). Have Disk saves one as "<provider>W98ATH.INF" with
 * its CopyFiles lines, so Windows would ask for a disk if it took that one.
 * keep names the copy a working adapter was set up from: its driver key
 * points at it (InfPath), so it stays and is written anew. all: the INF
 * itself goes too (uninstall). Returns the number of files deleted. */
static int net_infs_clean(const struct net_adapter *a, const char *keep, int all)
{
    static char text[65536];
    char dir[MAX_PATH], p[MAX_PATH];
    WIN32_FIND_DATAA fd;
    HANDLE h, f;
    DWORD n;
    int role, gone = 0, kept = 0;
    GetWindowsDirectoryA(dir, MAX_PATH);
    cat(dir, "\\INF\\OTHER\\", MAX_PATH);
    lstrcpyA(p, dir);
    cat(p, "*.INF", MAX_PATH);
    h = FindFirstFileA(p, &fd);
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            continue;
        lstrcpyA(p, dir);
        cat(p, fd.cFileName, MAX_PATH);
        n = 0;
        f = CreateFileA(p, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
        if (f != INVALID_HANDLE_VALUE) {
            if (!ReadFile(f, text, sizeof(text), &n, 0))
                n = 0;
            CloseHandle(f);
        }
        role = net_inf_role(a, fd.cFileName, text, n);
        /* whatever its name: the working adapter was set up from it */
        if (role == INF_COPY && keep && !lstrcmpiA(fd.cFileName, keep)) {
            kept = 1;
            continue;
        }
        if (role == INF_COPY || (role == INF_OURS && all)) {
            SetFileAttributesA(p, FILE_ATTRIBUTE_NORMAL);
            gone += DeleteFileA(p) != 0;
        }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    if (kept)
        put_net_inf(a, keep);
    return gone;
}

/* the devices that use this driver file or were set up from this INF, each
 * removed as Device Manager's Remove does. with_inf: the INF a device was
 * really set up from goes too (Have Disk keeps it under another name in
 * INF\OTHER): with it left, Windows would install the driver again at the
 * restart. */
static void remove_users(const char *inf, const char *sys, int with_inf)
{
    static char keys[16][DEV_KEY];
    char ek[600], ck[600], path[MAX_PATH], v[128];
    int n;
    for (n = find_devices(inf, sys, keys, 16); n > 0;) {
        enum_key(ek, keys[--n]);
        if (with_inf && reg_str(ek, "Driver", v, sizeof(v))) {
            class_key(ck, v);
            if (reg_str(ck, "InfPath", v, sizeof(v)) && !has_ci(v, "\\")) {
                GetWindowsDirectoryA(path, MAX_PATH);
                cat(path, "\\INF\\OTHER\\", MAX_PATH);
                cat(path, v, MAX_PATH);
                remove_file(path);
            }
        }
        remove_any(keys[n]);
    }
}

/* The open driver for the Wi-Fi card (W98ATH.SYS) or the network cable port
 * (W98ALC.SYS), by one path.
 *
 * An adapter that runs it already and works (an update, "install again", a
 * driver installed by hand from its folder) keeps its entry: only the file
 * and the INF are replaced. Removing a working adapter takes its TCP/IP and
 * the network client bound to it along, and Windows does not always put
 * those back.
 *
 * Every other adapter is removed as Device Manager's Remove does, with the
 * protocols bound only to it (fix_remove_net), and Windows sets it up again
 * at the restart from our INF; that also clears a Code 11 or 12. For Windows
 * to choose the open driver then, other copies of its INF leave INF\OTHER,
 * the driver database is dropped (windows_installs), and our INF names the
 * adapter's full id, which outranks one that only names the chip. */
static int fix_net(const struct dev *d, const struct net_adapter *a, char *result)
{
    char dir[MAX_PATH];
    int keep = net_keep(a, d), sys, inf;
    net_res(a, &sys, &inf);
    GetSystemDirectoryA(dir, MAX_PATH);
    /* the new driver first: if it cannot be put in place, nothing is taken away */
    if (!install_file(sys, dir, a->sys, "network driver")) {
        wsprintfA(result, "%s could not be copied to the SYSTEM folder", a->sys);
        return 0;
    }
    if (!put_net_inf(a, a->inf)) {
        wsprintfA(result, "%s could not be written to INF\\OTHER", a->inf);
        return 0;
    }
    if (keep) {
        if (net_infs_clean(a, d->inf, 0))
            drop_driver_index();
    } else {
        net_infs_clean(a, 0, 0);
        windows_installs(d);
    }
    if (a->kind == FX_ETH)
        autoexec_net_start();
    lstrcpyA(result, keep ? "installed" : BY_WINDOWS);
    return 1;
}

int fix_apply(const struct fix *f, const struct scan_result *r, char *result, int len)
{
    static char res[300];
    const struct dev *d = f->dev >= 0 ? &r->devs[f->dev] : 0;
    int ok = 0;
    res[0] = 0;
    switch (f->kind) {
    case FX_NAME_ONLY:      ok = fix_name_only(d, res); break;
    case FX_TOUCHPAD:       ok = fix_touchpad(d, res); break;
    case FX_PANEL:          ok = fix_panel(d, res); break;
    case FX_RICOH_SD:       ok = fix_ricoh_sd(d, res); break;
    case FX_WEBCAM:         ok = fix_webcam(d, r, res); break;
    case FX_RICOH_MS:       ok = fix_ricoh_ms(d, res); break;
    case FX_DRIVE_LETTER:   ok = fix_drive_letter(d, res); break;
    case FX_ETH:
    case FX_WIFI:           ok = fix_net(d, net_adapter_kind(f->kind), res); break;
    case FX_AUDIO:          ok = fix_audio(d, r, res); break;
    case FX_DISPLAY:        ok = fix_display(d, res); break;
    default:                lstrcpyA(res, "nothing to do"); break;
    }
    lstrcpynA(result, res, len);
    return ok;
}

/* What Device Manager shows for the devices our own drivers run, for every
 * device set up from one of our INFs (by Setup or by Windows at a restart):
 * the provider, and for USB devices the hardware version. Windows 98 fills
 * "Hardware version" (HWRevision in the device's Enum key) for PCI devices
 * only; a USB device's release number is in its HardwareID (&REV_0227). */
void drivers_details(void)
{
    /* the two network drivers say "NET98" in their INFs, and so does Device
     * Manager for an adapter Windows set up from them; an adapter on a build
     * installed by hand earlier may still show that build's text */
    static const struct { const char *inf, *provider; } infs[] = {
        { "W98BT.INF", PROVIDER }, { "W98CAM.INF", PROVIDER }, { "RICOHSD.INF", PROVIDER },
        { "RICOHMS.INF", PROVIDER }, { "VAIOLCD.INF", PROVIDER }, { "SYSNUL98.INF", PROVIDER },
        { "W98ATH.INF", PROVIDER_NET }, { "W98ALC.INF", PROVIDER_NET } };
    const char *provider;
    HKEY e, bus, id;
    char bn[100], dn[200], in[200], busk[600], idk[600], ik[600], drv[128], ck[600], v[300], rev[8];
    DWORD i, j, k;
    int n, ours;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, REG_ENUM, 0, KEY_READ, &e) != ERROR_SUCCESS)
        return;
    for (i = 0; RegEnumKeyA(e, i, bn, sizeof(bn)) == ERROR_SUCCESS; i++) {
        join(busk, REG_ENUM, bn);
        if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, busk, 0, KEY_READ, &bus) != ERROR_SUCCESS)
            continue;
        for (j = 0; RegEnumKeyA(bus, j, dn, sizeof(dn)) == ERROR_SUCCESS; j++) {
            join(idk, busk, dn);
            if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, idk, 0, KEY_READ, &id) != ERROR_SUCCESS)
                continue;
            for (k = 0; RegEnumKeyA(id, k, in, sizeof(in)) == ERROR_SUCCESS; k++) {
                join(ik, idk, in);
                if (!reg_str(ik, "Driver", drv, sizeof(drv)))
                    continue;
                class_key(ck, drv);
                if (!reg_str(ck, "InfPath", v, sizeof(v)))
                    continue;
                /* Have Disk saves an INF as "<provider>W98BT.INF": match the end */
                for (n = 0, ours = 0, provider = 0; n < (int)(sizeof(infs) / sizeof(infs[0])); n++) {
                    int lv = lstrlenA(v), li = lstrlenA(infs[n].inf);
                    if (!ours && lv >= li && !lstrcmpiA(v + lv - li, infs[n].inf)) {
                        ours = 1;
                        provider = infs[n].provider;
                    }
                }
                if (!ours)
                    continue;
                if (!reg_str(ck, "ProviderName", v, sizeof(v)) || lstrcmpA(v, provider))
                    reg_set(ck, "ProviderName", provider);
                if (!lstrcmpiA(bn, "USB") && reg_str(ik, "HardwareID", v, sizeof(v)) && usb_revision(v, rev)) {
                    char cur[16];
                    if (!reg_str(ik, "HWRevision", cur, sizeof(cur)) || lstrcmpA(cur, rev))
                        reg_set(ik, "HWRevision", rev);
                }
            }
            RegCloseKey(id);
        }
        RegCloseKey(bus);
    }
    RegCloseKey(e);
}

/* Bindings values naming network components that no longer exist */
void fixes_end(void)
{
    HKEY e, bus, id, b;
    char bn[100], dn[200], in[200], bk[600], val[200], target[300], tk[600];
    DWORD i, j, k, v, vl;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, REG_ENUM, 0, KEY_READ, &e) == ERROR_SUCCESS) {
        for (i = 0; RegEnumKeyA(e, i, bn, sizeof(bn)) == ERROR_SUCCESS; i++) {
            char busk[600];
            join(busk, REG_ENUM, bn);
            if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, busk, 0, KEY_READ, &bus) != ERROR_SUCCESS)
                continue;
            for (j = 0; RegEnumKeyA(bus, j, dn, sizeof(dn)) == ERROR_SUCCESS; j++) {
                char idk[600];
                join(idk, busk, dn);
                if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, idk, 0, KEY_READ, &id) != ERROR_SUCCESS)
                    continue;
                for (k = 0; RegEnumKeyA(id, k, in, sizeof(in)) == ERROR_SUCCESS; k++) {
                    wsprintfA(bk, "%s\\%s\\Bindings", idk, in);
                    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, bk, 0, KEY_ALL_ACCESS, &b) != ERROR_SUCCESS)
                        continue;
                    for (v = 0;;) {
                        vl = sizeof(val);
                        if (RegEnumValueA(b, v, val, &vl, 0, 0, 0, 0) != ERROR_SUCCESS)
                            break;
                        wsprintfA(target, "Network\\%s", val);
                        enum_key(tk, target);
                        if (!key_exists(tk)) {
                            RegDeleteValueA(b, val);     /* same index: next value moved up */
                            continue;
                        }
                        v++;
                    }
                    RegCloseKey(b);
                }
                RegCloseKey(id);
            }
            RegCloseKey(bus);
        }
        RegCloseKey(e);
    }
}

/* ------------------------------------------------------------ the records */

/* HKLM\Software\VAIO98\Drivers\<id>, written when a driver is installed:
 *   Version    the Setup version that installed it
 *   Files      its files, full paths, separated by ";"
 *   Sys, Inf   the names its devices are found by (a device uses the driver
 *              file, or was set up from the INF)
 *   Devices    devices it changed that have neither (Enum keys, ";" between)
 *   Undo       what else to put back: "autoexec", "disks", "touchpad", "display"
 * drivers_uninstall() undoes an install from its record alone, so a later
 * Setup removes what an earlier one installed without knowing that version;
 * driver_record() deletes the files a new record no longer lists. */
#define REG_DRV "Software\\VAIO98\\Drivers"

static const struct drvdef {
    const char *id;                 /* the record's key name: never change it */
    const char *sys;                /* the driver file, or 0 */
    char dir;                       /* its folder: S SYSTEM, I SYSTEM\IOSUBSYS, D SYSTEM32\DRIVERS */
    const char *inf;                /* its INF in INF\OTHER, or 0 */
    const char *undo;
    const char *more;               /* its other files, all in SYSTEM (";" between), or 0 */
} defs[] = {
    { "SD",          "RICOHSD.MPD", 'I', "RICOHSD.INF",  "disks" },
    { "MemoryStick", "RICOHMS.MPD", 'I', "RICOHMS.INF",  "disks" },
    { "Camera",      "W98CAM.SYS",  'D', "W98CAM.INF",   0 },
    { "Ethernet",    "W98ALC.SYS",  'S', "W98ALC.INF",   "autoexec" },
    { "Audio",       "HDA.SYS",     'D', "HDA.INF",      0 },
    { "Display",     "V9XDISP.DRV", 'S', "VELOCITY9X.INF", "display",
      "V9XMINI.VXD;V9XSETP.DLL;V9XHAL.DLL;V9XGL.DLL;ATI3DCIF.DLL;V9XTRACE.EXE;V9XUPD.EXE;GLIDE2X.DLL;GLIDE3X.DLL" },
    { "WiFi",        "W98ATH.SYS",  'S', "W98ATH.INF",   0 },
    { "Bluetooth",   "W98BT.SYS",   'D', "W98BT.INF",    0 },
    { "Panel",       0,             0,   "VAIOLCD.INF",  0 },
    { "Names",       0,             0,   "SYSNUL98.INF", 0 },
    { "Touchpad",    0,             0,   0,              "touchpad" },
    { "Letters",     0,             0,   0,              0 },
};
#define NDEFS ((int)(sizeof(defs) / sizeof(defs[0])))

static const char *kind_id(int kind)
{
    switch (kind) {
    case FX_RICOH_SD:       return "SD";
    case FX_RICOH_MS:       return "MemoryStick";
    case FX_WEBCAM:         return "Camera";
    case FX_ETH:            return "Ethernet";
    case FX_WIFI:           return "WiFi";
    case FX_AUDIO:          return "Audio";
    case FX_DISPLAY:        return "Display";
    case FX_PANEL:          return "Panel";
    case FX_NAME_ONLY:      return "Names";
    case FX_TOUCHPAD:       return "Touchpad";
    case FX_DRIVE_LETTER:   return "Letters";
    }
    return 0;
}

static int has_ci(const char *hay, const char *needle)
{
    for (; *hay; hay++)
        if (starts_ci(hay, needle))
            return 1;
    return 0;
}

/* the next entry of a ";"-separated list; 0 at its end */
static const char *list_next(const char *list, char *one, int max)
{
    int n;
    if (!*list)
        return 0;
    for (n = 0; list[n] && list[n] != ';'; n++)
        ;
    lstrcpynA(one, list, n + 1 < max ? n + 1 : max);
    return list + n + (list[n] == ';');
}

static int in_list(const char *list, const char *item)
{
    char one[300];
    while ((list = list_next(list, one, sizeof(one))) != 0)
        if (!lstrcmpiA(one, item))
            return 1;
    return 0;
}

/* a driver's files where this version puts them: "<dir>\<sys>;<windir>\INF\OTHER\<inf>" */
static void def_files(const struct drvdef *d, char *out)
{
    char p[MAX_PATH];
    out[0] = 0;
    if (d->sys) {
        if (d->dir == 'D') {
            GetWindowsDirectoryA(p, MAX_PATH);
            cat(p, "\\SYSTEM32\\DRIVERS", MAX_PATH);
        } else {
            GetSystemDirectoryA(p, MAX_PATH);
            if (d->dir == 'I')
                cat(p, "\\IOSUBSYS", MAX_PATH);
        }
        cat(out, p, 1024);
        cat(out, "\\", 1024);
        cat(out, d->sys, 1024);
    }
    if (d->more) {
        const char *q;
        char one[64];
        GetSystemDirectoryA(p, MAX_PATH);
        for (q = d->more; (q = list_next(q, one, sizeof(one))) != 0;) {
            /* a Glide DLL only when it is Velocity9x's: another card's stays where it is */
            if (starts_ci(one, "GLIDE") && glide_there(one, 0) != 1)
                continue;
            cat(out, ";", 1024);
            cat(out, p, 1024);
            cat(out, "\\", 1024);
            cat(out, one, 1024);
        }
    }
    if (d->inf) {
        GetWindowsDirectoryA(p, MAX_PATH);
        if (out[0])
            cat(out, ";", 1024);
        cat(out, p, 1024);
        cat(out, "\\INF\\OTHER\\", 1024);
        cat(out, d->inf, 1024);
    }
}

void driver_record(const char *id, const char *version, const char *dev_key)
{
    char key[200], files[1024], old[1024], one[300];
    const char *p;
    int i;
    for (i = 0; i < NDEFS && lstrcmpA(defs[i].id, id); i++)
        ;
    if (i == NDEFS)
        return;
    join(key, REG_DRV, id);
    def_files(&defs[i], files);
    /* a file an earlier version had under another name or in another place */
    reg_str(key, "Files", old, sizeof(old));
    for (p = old; (p = list_next(p, one, sizeof(one))) != 0;)
        if (!in_list(files, one))
            remove_file(one);
    reg_set(key, "Version", version);
    reg_set(key, "Files", files);
    reg_set(key, "Sys", defs[i].sys ? defs[i].sys : "");
    reg_set(key, "Inf", defs[i].inf ? defs[i].inf : "");
    reg_set(key, "Undo", defs[i].undo ? defs[i].undo : "");
    if (dev_key) {
        reg_str(key, "Devices", old, sizeof(old));
        if (!in_list(old, dev_key) && lstrlenA(old) + lstrlenA(dev_key) + 2 < (int)sizeof(old)) {
            if (old[0])
                cat(old, ";", sizeof(old));
            cat(old, dev_key, sizeof(old));
            reg_set(key, "Devices", old);
        }
    }
}

int driver_version(const char *id, char *out, int size)
{
    char key[200];
    out[0] = 0;
    join(key, REG_DRV, id);
    return reg_str(key, "Version", out, size) && out[0];
}

/* the kinds one record covers several devices of: each is in its Devices */
static int per_device(int kind)
{
    return kind == FX_NAME_ONLY || kind == FX_TOUCHPAD || kind == FX_DRIVE_LETTER;
}

int fix_recorded(const struct fix *f, const struct scan_result *r, char *ver, int size)
{
    const char *id = kind_id(f->kind);
    char key[200], list[1024];
    ver[0] = 0;
    if (!id || !driver_version(id, ver, size))
        return 0;
    if (per_device(f->kind)) {
        join(key, REG_DRV, id);
        reg_str(key, "Devices", list, sizeof(list));
        if (f->dev < 0 || !in_list(list, r->devs[f->dev].key)) {
            ver[0] = 0;
            return 0;
        }
    }
    return 1;
}

void device_remove(const char *dev_key)
{
    remove_any(dev_key);
}

void fix_record(const struct fix *f, const struct scan_result *r, const char *version)
{
    const char *id = kind_id(f->kind);
    if (id)
        driver_record(id, version, per_device(f->kind) && f->dev >= 0 ? r->devs[f->dev].key : 0);
}

/* the devices that use the driver file sys or were set up from the INF inf:
 * their Enum keys ("PCI\VEN_...\BUS_..."), up to max */
static int find_devices(const char *inf, const char *sys, char out[][DEV_KEY], int max)
{
    static const char *const vals[] = { "NTMPDriver", "DeviceVxDs", "PortDriver", "MiniPortDriver" };
    HKEY e, bus, id;
    char bn[100], dn[200], in[200], busk[600], idk[600], ik[600], drv[128], ck[600], v[300];
    DWORD i, j, k;
    int n = 0, m, hit;
    if ((!inf || !inf[0]) && (!sys || !sys[0]))
        return 0;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, REG_ENUM, 0, KEY_READ, &e) != ERROR_SUCCESS)
        return 0;
    for (i = 0; RegEnumKeyA(e, i, bn, sizeof(bn)) == ERROR_SUCCESS; i++) {
        join(busk, REG_ENUM, bn);
        if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, busk, 0, KEY_READ, &bus) != ERROR_SUCCESS)
            continue;
        for (j = 0; RegEnumKeyA(bus, j, dn, sizeof(dn)) == ERROR_SUCCESS; j++) {
            join(idk, busk, dn);
            if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, idk, 0, KEY_READ, &id) != ERROR_SUCCESS)
                continue;
            for (k = 0; n < max && RegEnumKeyA(id, k, in, sizeof(in)) == ERROR_SUCCESS; k++) {
                join(ik, idk, in);
                if (!reg_str(ik, "Driver", drv, sizeof(drv)))
                    continue;
                class_key(ck, drv);
                hit = 0;
                if (inf && inf[0] && reg_str(ck, "InfPath", v, sizeof(v))) {
                    int lv = lstrlenA(v), li = lstrlenA(inf);       /* Have Disk: "<provider>W98BT.INF" */
                    hit = lv >= li && !lstrcmpiA(v + lv - li, inf);
                }
                for (m = 0; !hit && sys && sys[0] && m < 4; m++)
                    hit = reg_str(ck, vals[m], v, sizeof(v)) && has_ci(v, sys);
                if (hit && lstrlenA(ik) - 5 < DEV_KEY)
                    lstrcpyA(out[n++], ik + 5);                     /* without "Enum\" */
            }
            RegCloseKey(id);
        }
        RegCloseKey(bus);
    }
    RegCloseKey(e);
    return n;
}

void drivers_adopt(const struct scan_result *r, const char *version)
{
    static char keys[1][DEV_KEY];
    char key[200];
    int i, vaio = 0;
    for (i = 0; i < NDEFS; i++) {
        join(key, REG_DRV, defs[i].id);
        if (!key_exists(key) && find_devices(defs[i].inf, defs[i].sys, keys, 1))
            driver_record(defs[i].id, version, 0);
    }
    for (i = 0; i < r->count; i++)
        if (has_ci(r->devs[i].key, "SUBSYS_9064104D"))
            vaio = 1;
    for (i = 0; i < r->count; i++) {
        const struct dev *d = &r->devs[i];
        const char *id = vaio && !lstrcmpiA(d->cls, "Mouse") && !lstrcmpA(d->desc, "PS/2 Touchpad") ? "Touchpad"
                       : fix_reader_letter(d) && has_ci(d->letters, "UserDriveLetterAssignment") ? "Letters" : 0;
        char v[32], ids[20];
        dev_bus_ids(d->key, ids);
        if (!id && ids[0] && fix_null_name(ids) && !lstrcmpiA(d->cls, "System") &&
            !lstrcmpiA(d->provider, PROVIDER))
            id = "Names";
        if (id)         /* a record that is there keeps its version */
            driver_record(id, driver_version(id, v, sizeof(v)) ? v : version, d->key);
    }
}

/* "REM [L1C98] <line>" in AUTOEXEC.BAT becomes <line> again */
static void autoexec_net_restore(void)
{
    char path[MAX_PATH];
    HANDLE f;
    DWORD n = 0, i, o = 0, w, len = (DWORD)lstrlenA(ETH_REM);
    GetWindowsDirectoryA(path, MAX_PATH);
    path[3] = 0;
    cat(path, "AUTOEXEC.BAT", MAX_PATH);
    f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
    if (f == INVALID_HANDLE_VALUE)
        return;
    if (!ReadFile(f, ae_in, sizeof(ae_in) - 1, &n, 0) || n >= sizeof(ae_in) - 1)
        n = 0;
    CloseHandle(f);
    ae_in[n] = 0;
    for (i = 0; i < n;) {
        if ((i == 0 || ae_in[i - 1] == '\n') && starts_ci(ae_in + i, ETH_REM))
            i += len;
        else
            ae_out[o++] = ae_in[i++];
    }
    if (!n || o == n)
        return;
    SetFileAttributesA(path, FILE_ATTRIBUTE_NORMAL);
    f = CreateFileA(path, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
    if (f == INVALID_HANDLE_VALUE)
        return;
    WriteFile(f, ae_out, o, &w, 0);
    CloseHandle(f);
}

/* the disks the card reader drivers made (Enum\SCSI, "Ricoh ..."): without
 * the reader they would stay behind as devices that are not there */
static void remove_reader_disks(void)
{
    static char found[8][DEV_KEY];
    HKEY s, id;
    char dn[200], in[200], idk[600], ik[600], v[128];
    DWORD i, j;
    int n = 0;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Enum\\SCSI", 0, KEY_READ, &s) != ERROR_SUCCESS)
        return;
    for (i = 0; RegEnumKeyA(s, i, dn, sizeof(dn)) == ERROR_SUCCESS; i++) {
        join(idk, "Enum\\SCSI", dn);
        if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, idk, 0, KEY_READ, &id) != ERROR_SUCCESS)
            continue;
        for (j = 0; n < 8 && RegEnumKeyA(id, j, in, sizeof(in)) == ERROR_SUCCESS; j++) {
            join(ik, idk, in);
            if (reg_str(ik, "Class", v, sizeof(v)) && !lstrcmpiA(v, "DiskDrive") &&
                reg_str(ik, "DeviceDesc", v, sizeof(v)) && has_ci(v, "Ricoh") && lstrlenA(ik) - 5 < DEV_KEY)
                lstrcpyA(found[n++], ik + 5);
        }
        RegCloseKey(id);
    }
    RegCloseKey(s);
    while (n > 0)
        remove_device(found[--n]);
}

/* The device interfaces a WDM driver registered for the device (the camera's
 * capture interfaces): Control\DeviceClasses\{category}\<link>, where the
 * link's name holds the device's Enum key with "#" for "\". Device Manager's
 * Remove leaves them. */
static void remove_interfaces(const char *dev_key)
{
    static const char root[] = "System\\CurrentControlSet\\Control\\DeviceClasses";
    HKEY r, c;
    char guid[100], link[400], ck[600], lk[1100], want[DEV_KEY];
    DWORD i, j;
    int n;
    for (n = 0; dev_key[n] && n < DEV_KEY - 1; n++)
        want[n] = dev_key[n] == '\\' ? '#' : dev_key[n];
    want[n] = 0;
    if (n < 8 || RegOpenKeyExA(HKEY_LOCAL_MACHINE, root, 0, KEY_READ, &r) != ERROR_SUCCESS)
        return;
    for (i = 0; RegEnumKeyA(r, i, guid, sizeof(guid)) == ERROR_SUCCESS; i++) {
        join(ck, root, guid);
        if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, ck, 0, KEY_READ, &c) != ERROR_SUCCESS)
            continue;
        for (j = 0; RegEnumKeyA(c, j, link, sizeof(link)) == ERROR_SUCCESS;) {
            if (!has_ci(link, want)) {
                j++;
                continue;
            }
            lstrcpyA(lk, ck);
            lstrcatA(lk, "\\");
            lstrcatA(lk, link);
            delete_tree(lk);                    /* the next one is at the same index */
            if (key_exists(lk))
                j++;
        }
        RegCloseKey(c);
    }
    RegCloseKey(r);
}

/* as Device Manager's Remove; a network adapter with the protocols bound to it */
static void remove_any(const char *dev_key)
{
    static struct dev d;
    char ek[600], cls[40], tmp[200];
    enum_key(ek, dev_key);
    if (!key_exists(ek))
        return;
    remove_interfaces(dev_key);
    if (reg_str(ek, "Class", cls, sizeof(cls)) && !lstrcmpiA(cls, "Net")) {
        lstrcpynA(d.key, dev_key, sizeof(d.key));
        fix_remove_net(&d, tmp);
    } else
        remove_device(dev_key);
}

static void record_undo(const char *id)
{
    char key[200], sys[64], inf[64], undo[32], list[1024], one[DEV_KEY], ek[600], v[128];
    const char *p;
    join(key, REG_DRV, id);
    reg_str(key, "Sys", sys, sizeof(sys));
    reg_str(key, "Inf", inf, sizeof(inf));
    reg_str(key, "Undo", undo, sizeof(undo));
    remove_users(inf, sys, 1);
    reg_str(key, "Devices", list, sizeof(list));
    for (p = list; (p = list_next(p, one, sizeof(one))) != 0;) {
        if (lstrcmpA(undo, "touchpad")) {
            remove_any(one);
            continue;
        }
        enum_key(ek, one);                      /* only its name was changed: Windows' own back */
        if (reg_str(ek, "DeviceDesc", v, sizeof(v)) && !lstrcmpA(v, "PS/2 Touchpad")) {
            reg_set(ek, "DeviceDesc", "Standard PS/2 Port Mouse");
            if (reg_str(ek, "Driver", v, sizeof(v))) {
                char ck[600];
                class_key(ck, v);
                reg_set(ck, "DriverDesc", "Standard PS/2 Port Mouse");
            }
        }
    }
    if (!lstrcmpA(undo, "autoexec"))
        autoexec_net_restore();
    if (!lstrcmpA(undo, "disks"))
        remove_reader_disks();
    if (!lstrcmpA(undo, "display"))
        v9x_undo();
    reg_str(key, "Files", list, sizeof(list));
    for (p = list; (p = list_next(p, one, sizeof(one))) != 0;)
        remove_file(one);
    delete_tree(key);
}

void drivers_uninstall(void)
{
    static char ids[32][64];
    char p[1024], one[300];
    const char *q;
    HKEY k;
    int n = 0, i;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, REG_DRV, 0, KEY_READ, &k) == ERROR_SUCCESS) {
        while (n < 32 && RegEnumKeyA(k, (DWORD)n, ids[n], sizeof(ids[0])) == ERROR_SUCCESS)
            n++;
        RegCloseKey(k);
    }
    for (i = 0; i < n; i++)
        record_undo(ids[i]);
    /* The network adapters, whatever the records name (the open driver may
     * have been installed by hand): every adapter on a driver of ours is
     * removed, and every INF of those drivers: with one left in INF\OTHER
     * Windows would install it again at the restart. */
    for (i = 0; i < NET_ADAPTERS; i++) {
        const struct net_adapter *a = net_adapter(i);
        remove_users(a->inf, a->sys, 1);
        net_infs_clean(a, 0, 1);
    }
    autoexec_net_restore();     /* also where no record asks for it: only lines Setup marked change */
    /* Setup puts the INFs and the card reader drivers in at every start,
     * whether a record was written or not: this version's files go too */
    for (i = 0; i < NDEFS; i++) {
        def_files(&defs[i], p);
        for (q = p; (q = list_next(q, one, sizeof(one))) != 0;)
            remove_file(one);
    }
    delete_tree(REG_DRV);
    fixes_end();
    GetWindowsDirectoryA(p, MAX_PATH);          /* the driver database: Windows builds it again */
    cat(p, "\\INF\\DRVIDX.BIN", MAX_PATH);
    DeleteFileA(p);
    GetWindowsDirectoryA(p, MAX_PATH);
    cat(p, "\\INF\\DRVDATA.BIN", MAX_PATH);
    DeleteFileA(p);
}

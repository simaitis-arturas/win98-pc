/* scan.c - Device Manager's view of the computer, read from the registry the
 * way Windows 98's Device Manager itself builds it:
 *   HKEY_DYN_DATA\Config Manager\Enum\<devnode>   live devices: HardwareKey,
 *                                                 Problem (Code N), Status
 *   HKLM\Enum\<bus>\<id>\<instance>               every device Windows knows
 *   HKLM\System\CurrentControlSet\Services\Class  classes and driver settings
 * plus a check that the driver files named there are on disk. */
#define COBJMACROS
#include <windows.h>
#include <objbase.h>
#include <oleauto.h>
#include <strmif.h>
#include <vfw.h>
#include "scan.h"

#define REG_DYN     "Config Manager\\Enum"
#define REG_ENUM    "Enum"
#define REG_CLASS   "System\\CurrentControlSet\\Services\\Class"
#define ORPHAN_MAX  64

static struct dev devs[DEV_MAX];
static struct orphan orphans[ORPHAN_MAX];

static void cat(char *d, const char *s, int max)
{
    lstrcpynA(d + lstrlenA(d), s, max - lstrlenA(d));
}

static int reg_str(HKEY root, const char *key, const char *name, char *out, DWORD size)
{
    HKEY k;
    DWORD type, sz = size;
    out[0] = 0;
    if (RegOpenKeyExA(root, key, 0, KEY_READ, &k) != ERROR_SUCCESS)
        return 0;
    if (RegQueryValueExA(k, name, 0, &type, (BYTE *)out, &sz) != ERROR_SUCCESS || type != REG_SZ)
        out[0] = 0;
    else
        out[size - 1] = 0;
    RegCloseKey(k);
    return out[0] != 0;
}

/* Win9x keeps flags as 4-byte REG_BINARY or REG_DWORD */
static int reg_num(HKEY root, const char *key, const char *name, unsigned long *out)
{
    HKEY k;
    BYTE b[8];
    DWORD type, sz = sizeof(b);
    int ok = 0;
    *out = 0;
    if (RegOpenKeyExA(root, key, 0, KEY_READ, &k) != ERROR_SUCCESS)
        return 0;
    if (RegQueryValueExA(k, name, 0, &type, b, &sz) == ERROR_SUCCESS && sz >= 1) {
        *out = b[0] | (sz > 1 ? b[1] << 8 : 0) | (sz > 2 ? (unsigned long)b[2] << 16 : 0) |
               (sz > 3 ? (unsigned long)b[3] << 24 : 0);
        ok = 1;
    }
    RegCloseKey(k);
    return ok;
}

static int reg_has(HKEY root, const char *key, const char *name)
{
    HKEY k;
    int has;
    if (RegOpenKeyExA(root, key, 0, KEY_READ, &k) != ERROR_SUCCESS)
        return 0;
    has = RegQueryValueExA(k, name, 0, 0, 0, 0) == ERROR_SUCCESS;
    RegCloseKey(k);
    return has;
}

static int file_in(const char *dir, const char *name)
{
    char p[MAX_PATH];
    if (name[1] == ':' || name[0] == '\\')
        lstrcpynA(p, name, MAX_PATH);           /* a full path */
    else {
        lstrcpyA(p, dir);
        cat(p, "\\", MAX_PATH);
        cat(p, name, MAX_PATH);
    }
    return GetFileAttributesA(p) != 0xFFFFFFFF;
}

static void trim(char *s)
{
    int n = lstrlenA(s), i = 0;
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t'))
        s[--n] = 0;
    while (s[i] == ' ' || s[i] == '\t')
        i++;
    if (i)
        lstrcpyA(s, s + i);
}

static void note(char *list, const char *name, int max)
{
    if (list[0])
        cat(list, " ", max);
    cat(list, name, max);
}

/* "NAME 12345 bytes 11-23-2026" for the Installed: line */
static void note_file(struct dev *d, const char *dir, const char *name)
{
    char p[MAX_PATH], t[80];
    WIN32_FIND_DATAA fd;
    HANDLE h;
    FILETIME lt;
    SYSTEMTIME st;
    if (name[1] == ':' || name[0] == '\\')
        lstrcpynA(p, name, MAX_PATH);
    else {
        lstrcpyA(p, dir);
        cat(p, "\\", MAX_PATH);
        cat(p, name, MAX_PATH);
    }
    h = FindFirstFileA(p, &fd);
    if (h == INVALID_HANDLE_VALUE)
        return;
    FindClose(h);
    FileTimeToLocalFileTime(&fd.ftLastWriteTime, &lt);
    FileTimeToSystemTime(&lt, &st);
    wsprintfA(t, "%s%s %lu bytes %02u-%02u-%04u %02u:%02u", d->installed[0] ? ", " : "", name, fd.nFileSizeLow,
              st.wMonth, st.wDay, st.wYear, st.wHour, st.wMinute);
    cat(d->installed, t, sizeof(d->installed));
}

/* each name of a comma-separated list ("HDA.sys,sbemul.sys") that is in none
 * of the directories goes to *missing, or to *builtin when the provider is
 * Microsoft and builtin is given (VxDs that live inside VMM32.VXD) */
static void check_list(struct dev *d, const char *list, const char *dirs[], int ndirs, int vmm32)
{
    char item[MAX_PATH];
    const char *p;
    for (p = list; *p;) {
        int n = 0, i, found = 0;
        while (*p && *p != ',' && n < MAX_PATH - 1)
            item[n++] = *p++;
        item[n] = 0;
        if (*p == ',')
            p++;
        trim(item);
        if (!item[0])
            continue;
        for (i = 0; i < ndirs && !found; i++) {
            found = file_in(dirs[i], item);
            if (found)
                note_file(d, dirs[i], item);
        }
        if (found)
            continue;
        if (vmm32 && lstrcmpiA(d->provider, "Microsoft") == 0)
            note(d->builtin, item, sizeof(d->builtin));
        else
            note(d->missing, item, sizeof(d->missing));
    }
}

/* the driver files the class key names: are they on disk? */
static void check_files(struct dev *d)
{
    char win[MAX_PATH], sys[MAX_PATH], drivers[MAX_PATH], vmm32[MAX_PATH], iosubsys[MAX_PATH];
    const char *wdm[] = { drivers, sys }, *port[] = { iosubsys, sys }, *vxd[] = { sys, vmm32, iosubsys };
    GetWindowsDirectoryA(win, MAX_PATH);
    GetSystemDirectoryA(sys, MAX_PATH);
    lstrcpyA(drivers, win);
    cat(drivers, "\\SYSTEM32\\DRIVERS", MAX_PATH);
    lstrcpyA(vmm32, sys);
    cat(vmm32, "\\VMM32", MAX_PATH);
    lstrcpyA(iosubsys, sys);
    cat(iosubsys, "\\IOSUBSYS", MAX_PATH);
    d->missing[0] = d->builtin[0] = d->installed[0] = 0;
    check_list(d, d->ntmp, wdm, 2, 0);
    check_list(d, d->port, port, 2, 0);
    /* DeviceVxDs: Microsoft's own are mostly built into VMM32.VXD */
    check_list(d, d->vxds, vxd, 3, 1);
}

/* every value of the device's Enum key whose name mentions "Letter"
 * (CurrentDriveLetterAssignment, UserDriveLetterAssignment, ...), shown as
 * stored: strings quoted, anything else in hex */
static void read_letters(const char *key, char *out, int max)
{
    HKEY k;
    char name[64], t[80];
    BYTE v[32];
    DWORD i, nl, vl, type, j;
    out[0] = 0;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, key, 0, KEY_READ, &k) != ERROR_SUCCESS)
        return;
    for (i = 0;; i++) {
        nl = sizeof(name);
        vl = sizeof(v);
        if (RegEnumValueA(k, i, name, &nl, 0, &type, v, &vl) != ERROR_SUCCESS)
            break;
        {
            int has = 0, a;
            for (a = 0; name[a] && !has; a++)
                has = (name[a] | 32) == 'l' && (name[a + 1] | 32) == 'e' && (name[a + 2] | 32) == 't' &&
                      (name[a + 3] | 32) == 't' && (name[a + 4] | 32) == 'e' && (name[a + 5] | 32) == 'r';
            if (!has)
                continue;
        }
        if (out[0])
            cat(out, " ", max);
        cat(out, name, max);
        if (type == REG_SZ) {
            v[vl < sizeof(v) ? vl : sizeof(v) - 1] = 0;
            wsprintfA(t, "=\"%s\"", (char *)v);
            cat(out, t, max);
        } else {
            wsprintfA(t, "=(type %lu)", type);
            cat(out, t, max);
            for (j = 0; j < vl && j < 8; j++) {
                wsprintfA(t, " %02x", v[j]);
                cat(out, t, max);
            }
        }
    }
    RegCloseKey(k);
}

/* the DWORD values our drivers write (W98CAM.Step, ...), added to out: a
 * WDM driver's IoOpenDeviceRegistryKey(PLUGPLAY_REGKEY_DEVICE) may land in
 * the Enum key or in its "Device Parameters" subkey, so both are read */
static void read_drvstat(const char *key, char *out, int max)
{
    HKEY k;
    char name[64], t[96];
    DWORD i, nl, vl, type, v;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, key, 0, KEY_READ, &k) != ERROR_SUCCESS)
        return;
    for (i = 0;; i++) {
        nl = sizeof(name);
        vl = sizeof(v);
        v = 0;
        if (RegEnumValueA(k, i, name, &nl, 0, &type, (BYTE *)&v, &vl) != ERROR_SUCCESS)
            break;
        if (CompareStringA(LOCALE_SYSTEM_DEFAULT, NORM_IGNORECASE, name, 7, "W98CAM.", 7) != CSTR_EQUAL)
            continue;
        if ((type == REG_DWORD || type == REG_BINARY) && v >= 0x80000000u)    /* an error status */
            wsprintfA(t, "%s%s=%08lx", out[0] ? " " : "", name + 7, (unsigned long)v);
        else if (type == REG_DWORD || type == REG_BINARY)
            wsprintfA(t, "%s%s=%lu", out[0] ? " " : "", name + 7, (unsigned long)v);
        else
            wsprintfA(t, "%s%s=?", out[0] ? " " : "", name + 7);
        cat(out, t, max);
    }
    RegCloseKey(k);
}

static void read_device(struct dev *d)
{
    char key[300], cls[300];
    lstrcpyA(key, REG_ENUM "\\");
    cat(key, d->key, sizeof(key));
    reg_str(HKEY_LOCAL_MACHINE, key, "DeviceDesc", d->desc, sizeof(d->desc));
    reg_str(HKEY_LOCAL_MACHINE, key, "Class", d->cls, sizeof(d->cls));
    reg_str(HKEY_LOCAL_MACHINE, key, "Driver", d->driver, sizeof(d->driver));
    reg_str(HKEY_LOCAL_MACHINE, key, "HardwareID", d->hwid, sizeof(d->hwid));
    reg_str(HKEY_LOCAL_MACHINE, key, "CompatibleIDs", d->compat, sizeof(d->compat));
    reg_str(HKEY_LOCAL_MACHINE, key, "Mfg", d->mfg, sizeof(d->mfg));
    reg_num(HKEY_LOCAL_MACHINE, key, "ConfigFlags", &d->config_flags);
    read_letters(key, d->letters, sizeof(d->letters));
    d->drvstat[0] = 0;
    read_drvstat(key, d->drvstat, sizeof(d->drvstat));
    lstrcpyA(cls, key);
    cat(cls, "\\Device Parameters", sizeof(cls));
    read_drvstat(cls, d->drvstat, sizeof(d->drvstat));

    if (d->cls[0]) {
        lstrcpyA(cls, REG_CLASS "\\");
        cat(cls, d->cls, sizeof(cls));
        reg_str(HKEY_LOCAL_MACHINE, cls, "", d->cls_name, sizeof(d->cls_name));
        d->cls_hidden = reg_has(HKEY_LOCAL_MACHINE, cls, "NoDisplayClass") ||
                        !lstrcmpiA(d->cls, "NetTrans") || !lstrcmpiA(d->cls, "NetClient") ||
                        !lstrcmpiA(d->cls, "NetService");
    }
    if (d->driver[0]) {
        HKEY k;
        lstrcpyA(cls, REG_CLASS "\\");
        cat(cls, d->driver, sizeof(cls));
        if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, cls, 0, KEY_READ, &k) == ERROR_SUCCESS) {
            d->has_driver_key = 1;
            RegCloseKey(k);
            read_drvstat(cls, d->drvstat, sizeof(d->drvstat));   /* PLUGPLAY_REGKEY_DRIVER */
        }
        reg_str(HKEY_LOCAL_MACHINE, cls, "DriverDesc", d->drv_desc, sizeof(d->drv_desc));
        reg_str(HKEY_LOCAL_MACHINE, cls, "ProviderName", d->provider, sizeof(d->provider));
        reg_str(HKEY_LOCAL_MACHINE, cls, "DriverDate", d->date, sizeof(d->date));
        trim(d->date);
        reg_str(HKEY_LOCAL_MACHINE, cls, "InfPath", d->inf, sizeof(d->inf));
        reg_str(HKEY_LOCAL_MACHINE, cls, "DevLoader", d->devloader, sizeof(d->devloader));
        reg_str(HKEY_LOCAL_MACHINE, cls, "DeviceVxDs", d->vxds, sizeof(d->vxds));
        reg_str(HKEY_LOCAL_MACHINE, cls, "NTMPDriver", d->ntmp, sizeof(d->ntmp));
        reg_str(HKEY_LOCAL_MACHINE, cls, "PortDriver", d->port, sizeof(d->port));
        if (!d->port[0])
            d->port_is_mini = reg_str(HKEY_LOCAL_MACHINE, cls, "MiniPortDriver", d->port, sizeof(d->port));
        check_files(d);
    }
}

static int find(int n, const char *key)
{
    int i;
    for (i = 0; i < n; i++)
        if (!lstrcmpiA(devs[i].key, key))
            return i;
    return -1;
}

/* live devices */
static int scan_present(void)
{
    HKEY dyn;
    char sub[64], key[300];
    DWORD i;
    int n = 0;
    if (RegOpenKeyExA(HKEY_DYN_DATA, REG_DYN, 0, KEY_READ, &dyn) != ERROR_SUCCESS)
        return 0;
    for (i = 0; RegEnumKeyA(dyn, i, sub, sizeof(sub)) == ERROR_SUCCESS && n < DEV_MAX; i++) {
        struct dev *d = &devs[n];
        lstrcpyA(key, REG_DYN "\\");
        cat(key, sub, sizeof(key));
        ZeroMemory(d, sizeof(*d));
        if (!reg_str(HKEY_DYN_DATA, key, "HardwareKey", d->key, sizeof(d->key)))
            continue;
        if (find(n, d->key) >= 0)
            continue;
        if ((d->key[0] | 32) == 'h' && (d->key[1] | 32) == 't' && (d->key[2] | 32) == 'r' &&
            (d->key[3] | 32) == 'e' && (d->key[4] | 32) == 'e')
            continue;                           /* HTREE\...: the tree's own root nodes */
        d->present = 1;
        reg_num(HKEY_DYN_DATA, key, "Problem", &d->problem);
        reg_num(HKEY_DYN_DATA, key, "Status", &d->status);
        n++;
    }
    RegCloseKey(dyn);
    return n;
}

/* everything Windows remembers that is not live now */
static int scan_absent(int n)
{
    HKEY e, b, id;
    char bus[64], dev[200], inst[200], key[300];
    DWORD i, j, k;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, REG_ENUM, 0, KEY_READ, &e) != ERROR_SUCCESS)
        return n;
    for (i = 0; RegEnumKeyA(e, i, bus, sizeof(bus)) == ERROR_SUCCESS; i++) {
        /* HTREE: the tree's own nodes; SW: kernel-streaming software devices,
         * created only while a program uses them. Kept (their driver keys are
         * in use) but marked as Windows' own. */
        int system = !lstrcmpiA(bus, "HTREE") || !lstrcmpiA(bus, "SW");
        lstrcpyA(key, REG_ENUM "\\");
        cat(key, bus, sizeof(key));
        if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, key, 0, KEY_READ, &b) != ERROR_SUCCESS)
            continue;
        for (j = 0; RegEnumKeyA(b, j, dev, sizeof(dev)) == ERROR_SUCCESS; j++) {
            char dkey[300];
            lstrcpyA(dkey, key);
            cat(dkey, "\\", sizeof(dkey));
            cat(dkey, dev, sizeof(dkey));
            if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, dkey, 0, KEY_READ, &id) != ERROR_SUCCESS)
                continue;
            for (k = 0; RegEnumKeyA(id, k, inst, sizeof(inst)) == ERROR_SUCCESS && n < DEV_MAX; k++) {
                char hk[200];
                lstrcpyA(hk, bus);
                cat(hk, "\\", sizeof(hk));
                cat(hk, dev, sizeof(hk));
                cat(hk, "\\", sizeof(hk));
                cat(hk, inst, sizeof(hk));
                if (find(n, hk) >= 0)
                    continue;
                ZeroMemory(&devs[n], sizeof(devs[n]));
                lstrcpyA(devs[n].key, hk);
                devs[n].system = system;
                n++;
            }
            RegCloseKey(id);
        }
        RegCloseKey(b);
    }
    RegCloseKey(e);
    return n;
}

/* driver (Class) keys no device points to */
static int scan_orphans(int n)
{
    HKEY root, c;
    char cls[64], inst[64], key[300];
    DWORD i, j;
    int count = 0;
    /* with the device list full, some driver keys in use would look unused:
     * report none rather than wrong ones (they may be deleted) */
    if (n >= DEV_MAX)
        return 0;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, REG_CLASS, 0, KEY_READ, &root) != ERROR_SUCCESS)
        return 0;
    for (i = 0; RegEnumKeyA(root, i, cls, sizeof(cls)) == ERROR_SUCCESS; i++) {
        lstrcpyA(key, REG_CLASS "\\");
        cat(key, cls, sizeof(key));
        if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, key, 0, KEY_READ, &c) != ERROR_SUCCESS)
            continue;
        for (j = 0; RegEnumKeyA(c, j, inst, sizeof(inst)) == ERROR_SUCCESS && count < ORPHAN_MAX; j++) {
            char drv[64], ikey[300];
            int d, used = 0;
            /* driver keys are numbered 0000, 0001, ... */
            if (lstrlenA(inst) != 4 || inst[0] < '0' || inst[0] > '9')
                continue;
            lstrcpyA(drv, cls);
            cat(drv, "\\", sizeof(drv));
            cat(drv, inst, sizeof(drv));
            for (d = 0; d < n && !used; d++)
                used = !lstrcmpiA(devs[d].driver, drv);
            if (used)
                continue;
            lstrcpyA(ikey, key);
            cat(ikey, "\\", sizeof(ikey));
            cat(ikey, inst, sizeof(ikey));
            ZeroMemory(&orphans[count], sizeof(orphans[0]));
            lstrcpyA(orphans[count].key, drv);
            reg_str(HKEY_LOCAL_MACHINE, ikey, "DriverDesc", orphans[count].desc, sizeof(orphans[0].desc));
            reg_str(HKEY_LOCAL_MACHINE, ikey, "MatchingDeviceId", orphans[count].matching,
                    sizeof(orphans[0].matching));
            count++;
        }
        RegCloseKey(c);
    }
    RegCloseKey(root);
    return count;
}

/* lines of C:\BOOTLOG.TXT about drivers that failed or are ours, and IOS.LOG */
static int has_ci(const char *s, const char *w)
{
    int i, j;
    for (i = 0; s[i]; i++) {
        for (j = 0; w[j] && s[i + j] && ((s[i + j] | 32) == (w[j] | 32)); j++)
            ;
        if (!w[j])
            return 1;
    }
    return 0;
}

static unsigned long read_file(const char *path, char *buf, unsigned long cap, FILETIME *when)
{
    HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, 0, OPEN_EXISTING, 0, 0);
    DWORD n = 0;
    if (f == INVALID_HANDLE_VALUE)
        return 0;
    if (when)
        GetFileTime(f, 0, 0, when);
    ReadFile(f, buf, cap - 1, &n, 0);
    CloseHandle(f);
    buf[n] = 0;
    return n;
}

/* every value of the FileSystem key, as stored (the write-behind settings
 * for removable disks live here; their names are not documented) */
static void fs_notes(struct scan_result *r)
{
    HKEY k;
    char name[64], t[96];
    BYTE v[64];
    DWORD i, nl, vl, type, j;
    r->fs[0] = 0;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "System\\CurrentControlSet\\Control\\FileSystem", 0, KEY_READ, &k) !=
        ERROR_SUCCESS)
        return;
    for (i = 0;; i++) {
        nl = sizeof(name);
        vl = sizeof(v);
        if (RegEnumValueA(k, i, name, &nl, 0, &type, v, &vl) != ERROR_SUCCESS)
            break;
        wsprintfA(t, "    %s = ", name[0] ? name : "(default)");
        cat(r->fs, t, sizeof(r->fs));
        if (type == REG_SZ) {
            v[vl < sizeof(v) ? vl : sizeof(v) - 1] = 0;
            wsprintfA(t, "\"%s\"", (char *)v);
            cat(r->fs, t, sizeof(r->fs));
        } else {
            wsprintfA(t, "(type %lu)", type);
            cat(r->fs, t, sizeof(r->fs));
            for (j = 0; j < vl && j < 16; j++) {
                wsprintfA(t, " %02x", v[j]);
                cat(r->fs, t, sizeof(r->fs));
            }
        }
        cat(r->fs, "\r\n", sizeof(r->fs));
    }
    RegCloseKey(k);
}

static unsigned long le16(const unsigned char *d, unsigned long o) { return d[o] | ((unsigned long)d[o + 1] << 8); }
static unsigned long le32(const unsigned char *d, unsigned long o) { return le16(d, o) | (le16(d, o + 2) << 16); }

/* file offset of an RVA in a PE image (sections at sec, nsec of them), 0 if none */
static unsigned long rva_off(const unsigned char *d, unsigned long sec, unsigned long nsec, unsigned long rva)
{
    unsigned long j;
    for (j = 0; j < nsec; j++) {
        unsigned long s = sec + 40 * j, vs = le32(d, s + 8), va = le32(d, s + 12), rs = le32(d, s + 16),
                      raw = le32(d, s + 20);
        if (rva >= va && rva < va + (vs > rs ? vs : rs))
            return rva - va + raw;
    }
    return 0;
}

/* the names a driver file exports (PE export directory), comma separated */
static void pe_exports(const char *path, char *out, int max)
{
    static char buf[262144];
    const unsigned char *d = (const unsigned char *)buf;
    FILETIME ft;
    unsigned long n = read_file(path, buf, sizeof(buf), &ft), pe, sec, nsec, e, names, cnt, i;
    out[0] = 0;
    if (n < 0x200 || d[0] != 'M' || d[1] != 'Z')
        return;
    pe = le32(d, 0x3C);
    if (pe + 0x100 > n || d[pe] != 'P' || d[pe + 1] != 'E')
        return;
    nsec = le16(d, pe + 6);
    sec = pe + 24 + le16(d, pe + 20);
    if (sec + 40 * nsec > n)
        return;
    e = rva_off(d, sec, nsec, le32(d, pe + 24 + 96));       /* the export directory */
    if (!e || e + 40 > n)
        return;
    cnt = le32(d, e + 24);
    names = rva_off(d, sec, nsec, le32(d, e + 32));
    for (i = 0; i < cnt && names && names + 4 * i + 4 <= n; i++) {
        unsigned long s = rva_off(d, sec, nsec, le32(d, names + 4 * i));
        if (!s || s >= n)
            continue;
        if (out[0])
            cat(out, ", ", max);
        cat(out, buf + s, max);
    }
}

/* the DLLs a program file imports (PE import directory); for the Plug and
 * Play ones (SETUPAPI, CFGMGR32) also the functions: "SETUPAPI.dll(f1 f2)" */
static void pe_imports(const char *path, char *out, int max)
{
    static char buf[262144];
    const unsigned char *d = (const unsigned char *)buf;
    FILETIME ft;
    unsigned long n = read_file(path, buf, sizeof(buf), &ft), pe, sec, nsec, e, i;
    out[0] = 0;
    if (n < 0x200 || d[0] != 'M' || d[1] != 'Z')
        return;
    pe = le32(d, 0x3C);
    if (pe + 0x100 > n || d[pe] != 'P' || d[pe + 1] != 'E')
        return;
    nsec = le16(d, pe + 6);
    sec = pe + 24 + le16(d, pe + 20);
    if (sec + 40 * nsec > n)
        return;
    e = rva_off(d, sec, nsec, le32(d, pe + 24 + 104));      /* the import directory */
    for (i = 0; e && e + 20 * i + 20 <= n; i++) {
        unsigned long desc = e + 20 * i, nm = le32(d, desc + 12), th, j;
        const char *dll;
        if (!nm)
            break;
        nm = rva_off(d, sec, nsec, nm);
        if (!nm || nm >= n)
            continue;
        dll = buf + nm;
        if (out[0])
            cat(out, ", ", max);
        cat(out, dll, max);
        if (lstrcmpiA(dll, "SETUPAPI.DLL") && lstrcmpiA(dll, "CFGMGR32.DLL"))
            continue;
        th = rva_off(d, sec, nsec, le32(d, desc) ? le32(d, desc) : le32(d, desc + 16));
        cat(out, "(", max);
        for (j = 0; th && th + 4 * j + 4 <= n; j++) {
            unsigned long v = le32(d, th + 4 * j), h;
            if (!v)
                break;
            if (j)
                cat(out, " ", max);
            if (v & 0x80000000u) {
                char t[16];
                wsprintfA(t, "#%lu", v & 0xFFFF);
                cat(out, t, max);
            } else if ((h = rva_off(d, sec, nsec, v)) != 0 && h + 2 < n)
                cat(out, buf + h + 2, max);
        }
        cat(out, ")", max);
    }
}

/* Kernel Streaming + VfW mapper: the files, SYSTEM.INI lines, Windows' setup
 * files, and how STREAM.SYS names its functions (docs/KS-NOTES.md 6) */
static void cam_notes(struct scan_result *r)
{
    static const char *const files[] = {
        "SYSTEM32\\DRIVERS\\STREAM.SYS", "SYSTEM32\\DRIVERS\\KS.SYS", "SYSTEM32\\DRIVERS\\USBD.SYS",
        "SYSTEM\\KSUSER.DLL", "SYSTEM\\KSPROXY.AX", "SYSTEM\\KSWDMCAP.AX", "SYSTEM\\VFWWDM.DRV",
        "SYSTEM\\VFWWDM32.DLL", "SYSTEM\\MSYUV.DLL", "SYSTEM\\AVICAP32.DLL", "SYSTEM\\QUARTZ.DLL",
        "SYSTEM\\DEVENUM.DLL", "SYSTEM\\SETUPAPI.DLL", "SYSTEM\\CFGMGR32.DLL", "INF\\KS.INF", "INF\\KSCAPTUR.INF", "INF\\KSFILTER.INF",
        "SYSTEM32\\DRIVERS\\W98CAM.SYS", "INF\\OTHER\\W98CAM.INF" };
    char win[MAX_PATH], p[MAX_PATH], t[300], sec[4096], src[MAX_PATH];
    static char ex[2048];
    unsigned i;
    WIN32_FIND_DATAA fd;
    HANDLE h;
    DWORD n;
    char *q;
    int vfwwdm_line = 0;
    r->cam[0] = 0;
    r->ks_missing = r->kscap_missing = 0;
    GetWindowsDirectoryA(win, MAX_PATH);
    for (i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
        SYSTEMTIME st;
        FILETIME lt;
        wsprintfA(p, "%s\\%s", win, files[i]);
        h = FindFirstFileA(p, &fd);
        if (h == INVALID_HANDLE_VALUE) {
            if (!lstrcmpiA(files[i], "SYSTEM\\KSPROXY.AX") || !lstrcmpiA(files[i], "SYSTEM\\KSUSER.DLL"))
                r->ks_missing = 1;
            if (!lstrcmpiA(files[i], "SYSTEM\\VFWWDM.DRV") || !lstrcmpiA(files[i], "SYSTEM\\VFWWDM32.DLL") ||
                !lstrcmpiA(files[i], "SYSTEM\\KSWDMCAP.AX"))
                r->kscap_missing = 1;
            wsprintfA(t, "    %-34s missing\r\n", files[i]);
        } else {
            FindClose(h);
            FileTimeToLocalFileTime(&fd.ftLastWriteTime, &lt);
            FileTimeToSystemTime(&lt, &st);
            wsprintfA(t, "    %-34s %lu bytes  %02u-%02u-%04u\r\n", files[i], (unsigned long)fd.nFileSizeLow,
                      st.wMonth, st.wDay, st.wYear);
        }
        cat(r->cam, t, sizeof(r->cam));
    }
    wsprintfA(p, "%s\\SYSTEM32\\DRIVERS\\STREAM.SYS", win);
    pe_exports(p, ex, sizeof(ex));
    cat(r->cam, "    STREAM.SYS exports: ", sizeof(r->cam));
    cat(r->cam, ex[0] ? ex : "(none read)", sizeof(r->cam));
    cat(r->cam, "\r\n", sizeof(r->cam));
    {   /* how DirectShow and the VfW mapper find devices (Plug and Play calls) */
        static const char *const progs[] = { "SYSTEM\\DEVENUM.DLL", "SYSTEM\\VFWWDM32.DLL", "SYSTEM\\KSPROXY.AX" };
        for (i = 0; i < 3; i++) {
            wsprintfA(p, "%s\\%s", win, progs[i]);
            pe_imports(p, ex, sizeof(ex));
            wsprintfA(t, "    %s imports: ", progs[i] + 7);
            cat(r->cam, t, sizeof(r->cam));
            cat(r->cam, ex[0] ? ex : "(none read)", sizeof(r->cam));
            cat(r->cam, "\r\n", sizeof(r->cam));
        }
    }
    /* SYSTEM.INI: the capture drivers and the video codecs */
    wsprintfA(p, "%s\\SYSTEM.INI", win);
    for (i = 0; i < 2; i++) {
        n = GetPrivateProfileSectionA(i ? "drivers32" : "drivers", sec, sizeof(sec), p);
        for (q = sec; n && *q; q += lstrlenA(q) + 1) {
            if ((i == 0 && CompareStringA(LOCALE_SYSTEM_DEFAULT, NORM_IGNORECASE, q, 7, "msvideo", 7) == CSTR_EQUAL) ||
                (i == 1 && CompareStringA(LOCALE_SYSTEM_DEFAULT, NORM_IGNORECASE, q, 5, "VIDC.", 5) == CSTR_EQUAL)) {
                if (i == 0 && CompareStringA(LOCALE_SYSTEM_DEFAULT, NORM_IGNORECASE, q, 15, "MSVideo.VfWWDM=", 15) == CSTR_EQUAL)
                    vfwwdm_line = 1;
                wsprintfA(t, "    SYSTEM.INI [%s] %.200s\r\n", i ? "drivers32" : "drivers", q);
                cat(r->cam, t, sizeof(r->cam));
            }
        }
    }
    if (!vfwwdm_line)
        r->kscap_missing = 1;
    {   /* KsProxy registered as a COM server, the mapper as a VfW driver */
        HKEY k;
        if (RegOpenKeyExA(HKEY_CLASSES_ROOT, "CLSID\\{17CCA71B-ECD7-11D0-B908-00A0C9223196}\\InprocServer32", 0,
                          KEY_READ, &k) == ERROR_SUCCESS)
            RegCloseKey(k);
        else
            r->ks_missing = 1;
        if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "System\\CurrentControlSet\\Control\\MediaResources\\msvideo\\MSVideo.VfWWDM",
                          0, KEY_READ, &k) == ERROR_SUCCESS)
            RegCloseKey(k);
        else
            r->kscap_missing = 1;
    }
    wsprintfA(t, "    Kernel Streaming (KS.INF): %s;  VfW mapper (KSCAPTUR.INF): %s\r\n",
              r->ks_missing ? "incomplete" : "installed", r->kscap_missing ? "incomplete" : "installed");
    cat(r->cam, t, sizeof(r->cam));
    /* where Windows takes its own files from (Needs=KS.Registration copies from there) */
    src[0] = 0;
    {
        HKEY k;
        DWORD sz = sizeof(src), type;
        if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Software\\Microsoft\\Windows\\CurrentVersion\\Setup", 0, KEY_READ, &k) ==
            ERROR_SUCCESS) {
            if (RegQueryValueExA(k, "SourcePath", 0, &type, (BYTE *)src, &sz) != ERROR_SUCCESS)
                src[0] = 0;
            RegCloseKey(k);
        }
    }
    if (src[0]) {
        lstrcpyA(p, src);
        if (p[lstrlenA(p) - 1] != '\\')
            cat(p, "\\", sizeof(p));
        cat(p, "DRIVER11.CAB", sizeof(p));
        h = FindFirstFileA(p, &fd);
        if (h != INVALID_HANDLE_VALUE)
            FindClose(h);
        wsprintfA(t, "    Windows setup files: %.200s (%s)\r\n", src,
                  h != INVALID_HANDLE_VALUE ? "the CAB files are there" : "no DRIVER11.CAB there: Windows will ask for the CD");
    } else
        wsprintfA(t, "    Windows setup files: not recorded\r\n");
    cat(r->cam, t, sizeof(r->cam));
}

/* the devices DirectShow lists in a category (what the VfW mapper and
 * NetMeeting pick the camera from), by FriendlyName */
static void dshow_list(const GUID *category, const char *what, char *out, int max)
{
    static const GUID clsid_sysdevenum = { 0x62BE5D10, 0x60EB, 0x11d0, { 0xBD, 0x3B, 0x00, 0xA0, 0xC9, 0x11, 0xCE, 0x86 } };
    static const GUID iid_createdevenum = { 0x29840822, 0x5B84, 0x11D0, { 0xBD, 0x3B, 0x00, 0xA0, 0xC9, 0x11, 0xCE, 0x86 } };
    static const GUID iid_propertybag = { 0x55272A00, 0x42CB, 0x11CE, { 0x81, 0x35, 0x00, 0xAA, 0x00, 0x4B, 0xB8, 0x51 } };
    ICreateDevEnum *de = 0;
    IEnumMoniker *em = 0;
    IMoniker *m;
    char t[300];
    int n = 0;
    HRESULT hr = CoCreateInstance(&clsid_sysdevenum, 0, CLSCTX_INPROC_SERVER, &iid_createdevenum, (void **)&de);
    if (FAILED(hr)) {
        wsprintfA(t, "    DirectShow %s: the device enumerator is not available (error %08lx)\r\n", what,
                  (unsigned long)hr);
        cat(out, t, max);
        return;
    }
    hr = ICreateDevEnum_CreateClassEnumerator(de, category, &em, 0);
    if (hr == S_OK && em) {
        while (IEnumMoniker_Next(em, 1, &m, 0) == S_OK) {
            IPropertyBag *bag = 0;
            VARIANT v;
            char name[160] = "?";
            VariantInit(&v);
            if (SUCCEEDED(IMoniker_BindToStorage(m, 0, 0, &iid_propertybag, (void **)&bag)) && bag) {
                if (SUCCEEDED(IPropertyBag_Read(bag, L"FriendlyName", &v, 0)) && v.vt == VT_BSTR)
                    WideCharToMultiByte(CP_ACP, 0, v.bstrVal, -1, name, sizeof(name), 0, 0);
                VariantClear(&v);
                IPropertyBag_Release(bag);
            }
            wsprintfA(t, "    DirectShow %s: %s\r\n", what, name);
            cat(out, t, max);
            IMoniker_Release(m);
            n++;
        }
        IEnumMoniker_Release(em);
    }
    if (!n) {
        wsprintfA(t, "    DirectShow %s: none (%08lx)\r\n", what, (unsigned long)hr);
        cat(out, t, max);
    }
    ICreateDevEnum_Release(de);
}

/* string values of a registry key and its subkeys (two levels), for the
 * camera's device interface entries */
static void dump_tree(HKEY root, const char *key, const char *show, int depth, char *out, int max)
{
    HKEY k;
    char name[200], sub[600], t[500];
    BYTE v[200];
    DWORD i, nl, vl, type;
    if (RegOpenKeyExA(root, key, 0, KEY_READ, &k) != ERROR_SUCCESS)
        return;
    wsprintfA(t, "      [%.180s]", show);
    cat(out, t, max);
    for (i = 0;; i++) {
        nl = sizeof(name);
        vl = sizeof(v) - 1;
        if (RegEnumValueA(k, i, name, &nl, 0, &type, v, &vl) != ERROR_SUCCESS)
            break;
        v[vl] = 0;
        if (type == REG_SZ)
            wsprintfA(t, " %s=\"%.160s\"", name[0] ? name : "@", (char *)v);
        else if ((type == REG_DWORD || type == REG_BINARY) && vl == 4)
            wsprintfA(t, " %s=%lu", name[0] ? name : "@", (unsigned long)(v[0] | v[1] << 8 | v[2] << 16 | (DWORD)v[3] << 24));
        else
            wsprintfA(t, " %s=(type %lu, %lu bytes)", name[0] ? name : "@", (unsigned long)type, (unsigned long)vl);
        cat(out, t, max);
    }
    cat(out, "\r\n", max);
    for (i = 0; depth > 0 && RegEnumKeyA(k, i, name, sizeof(name)) == ERROR_SUCCESS; i++) {
        wsprintfA(sub, "%s\\%s", key, name);
        wsprintfA(t, "%.120s\\%.120s", show, name);
        dump_tree(root, sub, t, depth - 1, out, max);
    }
    RegCloseKey(k);
}

/* the camera's interfaces as user programs find them: SETUPAPI's device
 * interface list (what DirectShow's device enumerator is built on), each one
 * with its active flag, and whether the driver opens (a KS filter create) */
#pragma pack(push, 1)
struct sp_intf { DWORD cb; GUID cls; DWORD flags; ULONG_PTR reserved; };
struct sp_detail { DWORD cb; char path[1]; };
#pragma pack(pop)
typedef HANDLE (WINAPI *getclassdevs_t)(const GUID *, const char *, HWND, DWORD);
typedef BOOL (WINAPI *enumintf_t)(HANDLE, void *, const GUID *, DWORD, struct sp_intf *);
typedef BOOL (WINAPI *intfdetail_t)(HANDLE, struct sp_intf *, struct sp_detail *, DWORD, DWORD *, void *);
typedef BOOL (WINAPI *destroylist_t)(HANDLE);

static void pnp_list(const GUID *category, const char *what, char *out, int max)
{
    static union { struct sp_detail d; char b[600]; } det;
    HMODULE m = LoadLibraryA("SETUPAPI.DLL");
    getclassdevs_t gcd;
    enumintf_t ei;
    intfdetail_t gd;
    destroylist_t dl;
    char t[400];
    int pass;
    if (!m) {
        wsprintfA(t, "    Plug and Play %s: SETUPAPI.DLL does not load (error %lu)\r\n", what,
                  (unsigned long)GetLastError());
        cat(out, t, max);
        return;
    }
    gcd = (getclassdevs_t)(void *)GetProcAddress(m, "SetupDiGetClassDevsA");
    ei = (enumintf_t)(void *)GetProcAddress(m, "SetupDiEnumDeviceInterfaces");
    gd = (intfdetail_t)(void *)GetProcAddress(m, "SetupDiGetDeviceInterfaceDetailA");
    dl = (destroylist_t)(void *)GetProcAddress(m, "SetupDiDestroyDeviceInfoList");
    if (!gcd || !ei || !gd || !dl) {
        wsprintfA(t, "    Plug and Play %s: SETUPAPI.DLL has no device interface functions\r\n", what);
        cat(out, t, max);
        FreeLibrary(m);
        return;
    }
    for (pass = 0; pass < 2; pass++) {             /* DIGCF_DEVICEINTERFACE | DIGCF_PRESENT, then all */
        HANDLE set = gcd(category, 0, 0, pass ? 0x10 : 0x12);
        DWORD i, need;
        int n = 0;
        if (set == INVALID_HANDLE_VALUE) {
            wsprintfA(t, "    Plug and Play %s (%s): error %lu\r\n", what, pass ? "all" : "present",
                      (unsigned long)GetLastError());
            cat(out, t, max);
            continue;
        }
        for (i = 0;; i++) {
            struct sp_intf it;
            it.cb = sizeof(it);
            if (!ei(set, 0, category, i, &it))
                break;
            det.d.cb = 5;                           /* sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_A), x86 */
            det.b[4] = 0;
            if (!gd(set, &it, &det.d, sizeof(det) - 1, &need, 0))
                wsprintfA(det.b + 4, "(no path, error %lu)", (unsigned long)GetLastError());
            det.b[sizeof(det) - 1] = 0;
            wsprintfA(t, "    Plug and Play %s (%s): %.200s flags=%lx\r\n", what, pass ? "all" : "present",
                      det.b + 4, (unsigned long)it.flags);
            cat(out, t, max);
            n++;
        }
        if (!n) {
            wsprintfA(t, "    Plug and Play %s (%s): none (error %lu)\r\n", what, pass ? "all" : "present",
                      (unsigned long)GetLastError());
            cat(out, t, max);
        }
        dl(set);
    }
    FreeLibrary(m);
}

/* the SymbolicLink of the camera's interface, straight from the registry,
 * opened the way KsProxy opens it */
static void open_camera_links(const char *key, char *out, int max)
{
    HKEY k, ks;
    char sub[300], inst[300], link[300], t[400];
    DWORD i, j;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, key, 0, KEY_READ, &k) != ERROR_SUCCESS)
        return;
    for (i = 0; RegEnumKeyA(k, i, sub, sizeof(sub)) == ERROR_SUCCESS; i++) {
        if (RegOpenKeyExA(k, sub, 0, KEY_READ, &ks) != ERROR_SUCCESS)
            continue;
        inst[0] = 0;
        reg_str(ks, "", "DeviceInstance", inst, sizeof(inst));
        if (has_ci(inst, "USB\\VID_")) {            /* a USB camera, not Windows' own SW\ filters */
            for (j = 0; RegEnumKeyA(ks, j, link, sizeof(link)) == ERROR_SUCCESS; j++) {
                char lk[300];
                lk[0] = 0;
                reg_str(ks, link, "SymbolicLink", lk, sizeof(lk));
                if (!lk[0])
                    continue;
                wsprintfA(t, "    Camera link %.200s\r\n", lk);
                cat(out, t, max);
            }
        }
        RegCloseKey(ks);
    }
    RegCloseKey(k);
}

/* the camera seen from programs: VfW drivers, DirectShow, its interfaces */
static void cam_programs(struct scan_result *r)
{
    static const GUID video_input = { 0x860BB310, 0x5D01, 0x11d0, { 0xBD, 0x3B, 0x00, 0xA0, 0xC9, 0x11, 0xCE, 0x86 } };
    static const GUID ks_capture = { 0x65E8773D, 0x8F56, 0x11D0, { 0xA3, 0xB9, 0x00, 0xA0, 0xC9, 0x22, 0x31, 0x96 } };
    static const GUID ks_video = { 0x6994AD05, 0x93EF, 0x11D0, { 0xA3, 0xCC, 0x00, 0xA0, 0xC9, 0x22, 0x31, 0x96 } };
    static const char *const classes[] = { "{65E8773D-8F56-11D0-A3B9-00A0C9223196}",
                                           "{6994AD05-93EF-11D0-A3CC-00A0C9223196}" };
    char name[100], ver[100], t[300], key[300], sub[200];
    unsigned i, any = 0;
    HKEY k;
    for (i = 0; i < 10; i++)
        if (capGetDriverDescriptionA(i, name, sizeof(name), ver, sizeof(ver))) {
            wsprintfA(t, "    Video for Windows driver %u: %s (%s)\r\n", i, name, ver);
            cat(r->cam, t, sizeof(r->cam));
            any = 1;
        }
    if (!any)
        cat(r->cam, "    Video for Windows drivers: none\r\n", sizeof(r->cam));
    if (SUCCEEDED(CoInitialize(0))) {
        dshow_list(&video_input, "video capture source", r->cam, sizeof(r->cam));
        dshow_list(&ks_capture, "WDM capture device", r->cam, sizeof(r->cam));
        CoUninitialize();
    }
    pnp_list(&ks_capture, "capture interfaces", r->cam, sizeof(r->cam));
    pnp_list(&ks_video, "video interfaces", r->cam, sizeof(r->cam));
    open_camera_links("System\\CurrentControlSet\\Control\\DeviceClasses\\{65E8773D-8F56-11D0-A3B9-00A0C9223196}",
                      r->cam, sizeof(r->cam));
    /* DirectShow's categories and the device enumerator's remembered lists */
    dump_tree(HKEY_CLASSES_ROOT, "CLSID\\{DA4E3DA0-D07D-11d0-BD50-00A0C911CE86}\\Instance\\{65E8773D-8F56-11D0-A3B9-00A0C9223196}",
              "WDM capture category", 0, r->cam, sizeof(r->cam));
    dump_tree(HKEY_CLASSES_ROOT, "CLSID\\{DA4E3DA0-D07D-11d0-BD50-00A0C911CE86}\\Instance\\{860BB310-5D01-11d0-BD3B-00A0C911CE86}",
              "Video capture category", 0, r->cam, sizeof(r->cam));
    dump_tree(HKEY_CLASSES_ROOT, "CLSID\\{860BB310-5D01-11d0-BD3B-00A0C911CE86}", "Video capture category CLSID", 1,
              r->cam, sizeof(r->cam));
    dump_tree(HKEY_CURRENT_USER, "Software\\Microsoft\\ActiveMovie\\devenum", "devenum cache", 0, r->cam, sizeof(r->cam));
    dump_tree(HKEY_CURRENT_USER, "Software\\Microsoft\\ActiveMovie\\devenum\\{860BB310-5D01-11d0-BD3B-00A0C911CE86}",
              "devenum cache, video capture", 1, r->cam, sizeof(r->cam));
    for (i = 0; i < 2; i++) {
        wsprintfA(key, "System\\CurrentControlSet\\Control\\DeviceClasses\\%s", classes[i]);
        if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, key, 0, KEY_READ, &k) != ERROR_SUCCESS) {
            wsprintfA(t, "    Interfaces %s: no DeviceClasses key\r\n", classes[i]);
            cat(r->cam, t, sizeof(r->cam));
            continue;
        }
        wsprintfA(t, "    Interfaces %s:\r\n", classes[i]);
        cat(r->cam, t, sizeof(r->cam));
        for (any = 0; RegEnumKeyA(k, any, sub, sizeof(sub)) == ERROR_SUCCESS; any++) {
            char full[600];
            wsprintfA(full, "%s\\%s", key, sub);
            dump_tree(HKEY_LOCAL_MACHINE, full, sub, 2, r->cam, sizeof(r->cam));
        }
        RegCloseKey(k);
    }
}

static void boot_notes(struct scan_result *r)
{
    static char buf[131072];
    char win[MAX_PATH], path[MAX_PATH], line[160], t[80];
    unsigned long n, i = 0;
    int kept = 0;
    FILETIME ft, lt;
    SYSTEMTIME st;
    r->notes[0] = 0;
    GetWindowsDirectoryA(win, MAX_PATH);
    lstrcpynA(path, win, 4);                        /* "C:\" */
    cat(path, "BOOTLOG.TXT", MAX_PATH);
    n = read_file(path, buf, sizeof(buf), &ft);
    if (n) {
        FileTimeToLocalFileTime(&ft, &lt);
        FileTimeToSystemTime(&lt, &st);
        wsprintfA(t, "%s (%02u-%02u-%04u %02u:%02u):\r\n", path, st.wMonth, st.wDay, st.wYear, st.wHour, st.wMinute);
        cat(r->notes, t, sizeof(r->notes));
        while (i < n && kept < 40) {
            int l = 0;
            while (i < n && buf[i] != '\r' && buf[i] != '\n') {
                if (l < (int)sizeof(line) - 1)
                    line[l++] = buf[i];
                i++;
            }
            while (i < n && (buf[i] == '\r' || buf[i] == '\n'))
                i++;
            line[l] = 0;
            if (has_ci(line, "fail") || has_ci(line, ".MPD") || has_ci(line, "RICOH") || has_ci(line, "W98CAM") ||
                has_ci(line, "W98BT")) {
                cat(r->notes, "  ", sizeof(r->notes));
                cat(r->notes, line, sizeof(r->notes));
                cat(r->notes, "\r\n", sizeof(r->notes));
                kept++;
            }
        }
    }
    lstrcpyA(path, win);
    cat(path, "\\IOS.LOG", MAX_PATH);
    n = read_file(path, buf, 1500, 0);
    if (n) {
        cat(r->notes, path, sizeof(r->notes));
        cat(r->notes, ":\r\n", sizeof(r->notes));
        cat(r->notes, buf, sizeof(r->notes));
        cat(r->notes, "\r\n", sizeof(r->notes));
    }
}

/* How this Windows manages power. Windows 98 does it through the BIOS's
 * ACPI tables (ACPI.SYS, a device tree under Enum\ACPI), through APM (the
 * BIOS's older interface), or not at all; which one was decided when
 * Windows was installed (the Detect key's ACPIOption says what its hardware
 * detection may do about ACPI). "Stand by" in the Shut Down dialog is there
 * only if Windows thinks the computer can sleep. */
static int key_exists(const char *key, int *subkeys)
{
    HKEY k;
    DWORD n = 0;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, key, 0, KEY_READ, &k) != ERROR_SUCCESS)
        return 0;
    RegQueryInfoKeyA(k, 0, 0, 0, &n, 0, 0, 0, 0, 0, 0, 0);
    RegCloseKey(k);
    if (subkeys)
        *subkeys = (int)n;
    return 1;
}

static void power_notes(struct scan_result *r, int ndevs)
{
    static const char detect[] = "Software\\Microsoft\\Windows\\CurrentVersion\\Detect";
    static const char setup[] = "Software\\Microsoft\\Windows\\CurrentVersion\\Setup";
    /* SYSTEM_POWER_CAPABILITIES starts with these one-byte flags */
    static const char *const caps[] = { "power button", "sleep button", "lid switch", "S1", "S2", "S3", "S4", "S5",
                                         "hibernation file", "full wake", "video dimming", "APM", "UPS",
                                         "thermal control", "processor throttling" };
    typedef BOOLEAN (WINAPI *caps_fn)(void *);
    typedef BOOLEAN (WINAPI *allowed_fn)(void);
    char t[300], v[MAX_PATH], win[MAX_PATH], path[MAX_PATH];
    unsigned long num;
    SYSTEM_POWER_STATUS ps;
    HMODULE pp;
    int i, n, any = 0;
    char *o = r->power;
    int max = sizeof(r->power);

    o[0] = 0;
    GetWindowsDirectoryA(win, MAX_PATH);

    /* the devices that are the power management itself */
    cat(o, "  Power devices Windows has:\r\n", max);
    for (i = 0; i < ndevs; i++) {
        const struct dev *d = &devs[i];
        if (has_ci(d->desc, "ACPI") || has_ci(d->desc, "Power Management") || has_ci(d->desc, "Plug and Play BIOS") ||
            has_ci(d->key, "PNP0C0") || has_ci(d->desc, "Power Interface")) {
            wsprintfA(t, "    %s%s  [%s]\r\n", d->present ? "" : "(not present) ", d->desc[0] ? d->desc : "(no name)", d->key);
            cat(o, t, max);
            any = 1;
        }
    }
    if (!any)
        cat(o, "    none: no ACPI BIOS, no Advanced Power Management, no Plug and Play BIOS\r\n", max);
    if (key_exists("Enum\\ACPI", &n)) {
        wsprintfA(t, "  Enum\\ACPI: %d kinds of device (Windows runs on ACPI, or did)\r\n", n);
        cat(o, t, max);
    } else
        cat(o, "  Enum\\ACPI: not there (Windows has never run on ACPI)\r\n", max);
    if (key_exists("Enum\\BIOS", &n)) {
        wsprintfA(t, "  Enum\\BIOS: %d kinds of device (from the Plug and Play BIOS)\r\n", n);
        cat(o, t, max);
    } else
        cat(o, "  Enum\\BIOS: not there\r\n", max);

    /* what hardware detection may do about ACPI: 1 look for it, 2 do not */
    if (reg_str(HKEY_LOCAL_MACHINE, detect, "ACPIOption", v, sizeof(v)))
        wsprintfA(t, "  Detect\\ACPIOption = \"%s\"\r\n", v);
    else if (reg_num(HKEY_LOCAL_MACHINE, detect, "ACPIOption", &num))
        wsprintfA(t, "  Detect\\ACPIOption = %lu (a number)\r\n", num);
    else
        lstrcpyA(t, "  Detect\\ACPIOption: not set\r\n");
    cat(o, t, max);

    /* the files a change to ACPI needs, and where Windows would look for more */
    lstrcpyA(path, win); cat(path, "\\SYSTEM32\\DRIVERS", MAX_PATH);
    wsprintfA(t, "  ACPI.SYS in SYSTEM32\\DRIVERS: %s\r\n", file_in(path, "ACPI.SYS") ? "yes" : "no");
    cat(o, t, max);
    lstrcpyA(path, win); cat(path, "\\INF", MAX_PATH);
    wsprintfA(t, "  ACPI.INF in INF: %s\r\n", file_in(path, "ACPI.INF") ? "yes" : "no");
    cat(o, t, max);
    if (reg_str(HKEY_LOCAL_MACHINE, setup, "SourcePath", v, sizeof(v))) {
        lstrcpyA(path, v);
        i = lstrlenA(path);
        if (i && path[i - 1] == '\\')
            path[i - 1] = 0;
        wsprintfA(t, "  Windows' setup files (SourcePath): %s (%s)\r\n", v,
                  GetFileAttributesA(path) != 0xFFFFFFFF ? "the folder is there" : "NOT reachable now");
        cat(o, t, max);
    } else
        cat(o, "  Windows' setup files (SourcePath): not recorded\r\n", max);

    /* what Windows itself says it can do */
    pp = LoadLibraryA("POWRPROF.DLL");
    if (pp) {
        caps_fn get = (caps_fn)(void *)GetProcAddress(pp, "GetPwrCapabilities");
        allowed_fn susp = (allowed_fn)(void *)GetProcAddress(pp, "IsPwrSuspendAllowed");
        allowed_fn hib = (allowed_fn)(void *)GetProcAddress(pp, "IsPwrHibernateAllowed");
        BYTE c[128];
        memset(c, 0, sizeof(c));
        if (get && get(c)) {
            cat(o, "  Windows says the computer has:", max);
            any = 0;
            for (i = 0; i < (int)(sizeof(caps) / sizeof(caps[0])); i++)
                if (c[i]) {
                    cat(o, any ? ", " : " ", max);
                    cat(o, caps[i], max);
                    any = 1;
                }
            cat(o, any ? "\r\n" : " nothing\r\n", max);
        } else
            cat(o, "  GetPwrCapabilities: not available or failed\r\n", max);
        wsprintfA(t, "  Stand by allowed: %s; hibernation allowed: %s\r\n",
                  susp ? (susp() ? "yes" : "no") : "(no such call)", hib ? (hib() ? "yes" : "no") : "(no such call)");
        cat(o, t, max);
        FreeLibrary(pp);
    } else
        cat(o, "  POWRPROF.DLL: cannot be loaded\r\n", max);
    if (GetSystemPowerStatus(&ps)) {
        wsprintfA(t, "  Power status: AC line %u, battery flag %u, charge %u%% (255 = unknown: Windows cannot read the battery)\r\n",
                  ps.ACLineStatus, ps.BatteryFlag, ps.BatteryLifePercent);
        cat(o, t, max);
    }
}

static void header(char *out)
{
    OSVERSIONINFOA v;
    SYSTEMTIME t;
    const char *name = "Windows";
    GetLocalTime(&t);
    v.dwOSVersionInfoSize = sizeof(v);
    GetVersionExA(&v);
    if (v.dwPlatformId == VER_PLATFORM_WIN32_WINDOWS && v.dwMinorVersion == 10)
        name = (v.dwBuildNumber & 0xFFFF) >= 2222 ? "Windows 98 SE" : "Windows 98";
    else if (v.dwPlatformId == VER_PLATFORM_WIN32_WINDOWS && v.dwMinorVersion == 90)
        name = "Windows Me";
    else if (v.dwPlatformId == VER_PLATFORM_WIN32_WINDOWS)
        name = "Windows 95";
    wsprintfA(out, "%04d-%02d-%02d %02d:%02d, %s (%lu.%lu.%lu)", t.wYear, t.wMonth, t.wDay, t.wHour,
              t.wMinute, name, v.dwMajorVersion, v.dwMinorVersion, v.dwBuildNumber & 0xFFFF);
}

int scan_refresh_hardware(void)
{
    typedef DWORD (WINAPI *locate_fn)(DWORD *, const char *, ULONG);
    typedef DWORD (WINAPI *reenum_fn)(DWORD, ULONG);
    HMODULE cm = LoadLibraryA("CFGMGR32.DLL");
    locate_fn locate;
    reenum_fn reenum;
    DWORD root = 0;
    int ok = 0;
    if (!cm)
        return 0;
    locate = (locate_fn)(void *)GetProcAddress(cm, "CM_Locate_DevNodeA");
    reenum = (reenum_fn)(void *)GetProcAddress(cm, "CM_Reenumerate_DevNode");
    if (locate && reenum && locate(&root, 0, 0) == 0)       /* the root of the device tree */
        ok = reenum(root, 0) == 0;                          /* CR_SUCCESS */
    FreeLibrary(cm);
    return ok;
}

int scan_devices(struct scan_result *r)
{
    int i, n = scan_present();
    n = scan_absent(n);
    for (i = 0; i < n; i++) {
        read_device(&devs[i]);
        dev_classify(&devs[i]);
    }
    r->devs = devs;
    r->count = n;
    r->safe_mode = GetSystemMetrics(SM_CLEANBOOT) != 0;
    r->orphans = orphans;
    r->orphan_count = scan_orphans(n);
    header(r->header);
    boot_notes(r);
    fs_notes(r);
    power_notes(r, n);
    cam_notes(r);
    cam_programs(r);
    return n;
}

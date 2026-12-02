/*
 * setup.c - SETUP.EXE: the one setup for a computer's devices on
 * Windows 98 SE (the Sony VAIO VPCW11S1E, a Samsung Atom N450 netbook).
 *
 * A classic setup wizard that installs two kinds of things, each a row with
 * a check box:
 *   - drivers: card readers, camera, Ethernet, Wi-Fi, the LCD panel
 *     (drvplan.c says which this computer still needs, drvinst.c installs
 *     them) and Bluetooth (bt.c)
 *   - programs: Network Tray, BtTray, Camera, Laptop Manager, FnKeys
 * Everything is read from the Programs and Drivers folders next to
 * SETUP.EXE; the programs go to C:\Program Files\WIN98PC and
 * Start > Programs > WIN98PC.
 *
 * Every program Setup installs gets a record in the registry (apps[] and
 * "the records" below) that lists its files, and every driver one too
 * (drvinst.c), so an update or an uninstall removes exactly what was
 * installed, whatever version did it. Uninstall: Add/Remove Programs, or
 * "SETUP.EXE /uninstall"; a copy of Setup stays in the programs' folder
 * for it.
 *
 * ANSI Win32 only, no C runtime: runs on Windows 98.
 */
#include <windows.h>
#include <commctrl.h>
#include <objbase.h>
#include <shlobj.h>
#include "scan.h"
#include "drvplan.h"
#include "drvinst.h"
#include "setup.h"

#define PRODUCT_NAME "WIN98PC Devices for Windows 98"
#define APP_TITLE   PRODUCT_NAME " Setup"
#define DEF_FOLDER  "WIN98PC"            /* C:\Program Files\WIN98PC: every program */
#define MENU_GROUP  "WIN98PC"            /* Start > Programs > WIN98PC: every shortcut */
/* HKLM\Software\WIN98PC: "Version" and "InstallDir" of the last install,
 * Components\<program> and Drivers\<driver> (the records) */
#define REG_APP     "Software\\WIN98PC"
#define REG_COMPS   REG_APP "\\Components"
#define SETUP_EXE   "SETUP.EXE"     /* the copy in the programs' folder, for the uninstall */
#define REG_CV      "Software\\Microsoft\\Windows\\CurrentVersion"
#define REG_UNINST  REG_CV "\\Uninstall\\WIN98PC"           /* the Add/Remove Programs entry */
#define REG_RUN     "Software\\Microsoft\\Windows\\CurrentVersion\\Run"
#define REG_FOLDERS "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Shell Folders"

#define RES_ICON     1

static HINSTANCE hinst;
int need_reboot;
static char report[4096];

/* the devices and the drivers they still need */
static struct scan_result scan;
static struct fix fixes[FIX_MAX];
static int nfixes;
static int drivers_at_restart;      /* a driver in use was replaced for the next start */

/* progress (Setup Status page); no-ops before that page exists */
void progress_bytes(DWORD n);
void progress_step(const char *text);
static void pump(void);
void progress_file(const char *path);

/* ------------------------------------------------------------ small helpers */

void cat(char *dst, const char *s) { lstrcatA(dst, s); }

void addreport(const char *fmt, const char *a, const char *b)
{
    char line[600];
    wsprintfA(line, fmt, a, b);
    if (lstrlenA(report) + lstrlenA(line) < (int)sizeof(report) - 2)
        cat(report, line);
}

int has_text_ci(const char *hay, const char *needle)
{
    int n = lstrlenA(needle), i, j;
    for (i = 0; hay[i]; i++) {
        for (j = 0; j < n; j++) {
            char a = hay[i + j], b = needle[j];
            if (!a)
                return 0;
            if (a >= 'a' && a <= 'z') a -= 32;
            if (b >= 'a' && b <= 'z') b -= 32;
            if (a != b)
                break;
        }
        if (j == n)
            return 1;
    }
    return 0;
}

void path_join(char *out, const char *dir, const char *name)
{
    int n;
    lstrcpyA(out, dir);
    n = lstrlenA(out);
    if (n && out[n - 1] != '\\')
        cat(out, "\\");
    cat(out, name);
}

int file_exists(const char *p) { return GetFileAttributesA(p) != 0xFFFFFFFF; }

void make_dirs(const char *path)
{
    char tmp[MAX_PATH];
    int i;
    lstrcpynA(tmp, path, MAX_PATH);
    for (i = 3; tmp[i]; i++)
        if (tmp[i] == '\\') {
            tmp[i] = 0;
            CreateDirectoryA(tmp, 0);
            tmp[i] = '\\';
        }
    CreateDirectoryA(tmp, 0);
}

int reg_get(HKEY root, const char *key, const char *name, char *out, DWORD size)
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

void reg_set(HKEY root, const char *key, const char *name, const char *val)
{
    HKEY k;
    if (RegCreateKeyA(root, key, &k) == ERROR_SUCCESS) {
        RegSetValueExA(k, name, 0, REG_SZ, (const BYTE *)val, (DWORD)lstrlenA(val) + 1);
        RegCloseKey(k);
    }
}

void reg_delete_tree(HKEY root, const char *key)
{
    HKEY k;
    char sub[260];
    if (RegOpenKeyExA(root, key, 0, KEY_ALL_ACCESS, &k) == ERROR_SUCCESS) {
        while (RegEnumKeyA(k, 0, sub, sizeof(sub)) == ERROR_SUCCESS) {
            char full[600];
            path_join(full, key, sub);
            reg_delete_tree(root, full);
        }
        RegCloseKey(k);
    }
    RegDeleteKeyA(root, key);
}

/* ------------------------------------------------- WININIT.INI (Win9x) */

/* Adds "dest=src" to the [rename] section; processed by WININIT.EXE at the next
 * restart before any driver loads. dest "NUL" deletes src. Short names only. */
void wininit_add(const char *dest, const char *src)
{
    static char buf[32768];
    char ini[MAX_PATH], line[2 * MAX_PATH + 8], sd[MAX_PATH], ss[MAX_PATH];
    HANDLE f;
    DWORD n = 0, w;
    int at;
    if (lstrcmpiA(dest, "NUL") == 0)
        lstrcpyA(sd, "NUL");
    else if (!GetShortPathNameA(dest, sd, MAX_PATH))
        lstrcpyA(sd, dest);
    if (!GetShortPathNameA(src, ss, MAX_PATH))
        lstrcpyA(ss, src);
    wsprintfA(line, "%s=%s\r\n", sd, ss);
    GetWindowsDirectoryA(ini, MAX_PATH);
    path_join(ini, ini, "WININIT.INI");
    f = CreateFileA(ini, GENERIC_READ, 0, 0, OPEN_EXISTING, 0, 0);
    if (f != INVALID_HANDLE_VALUE) {
        ReadFile(f, buf, sizeof(buf) - 1, &n, 0);
        CloseHandle(f);
    }
    buf[n] = 0;
    /* insert right after an existing [rename] header, else start one */
    at = -1;
    {
        int i;
        for (i = 0; buf[i]; i++)
            if (has_text_ci(buf + i, "[rename]") && (i == 0 || buf[i - 1] == '\n')) {
                at = i + 8;
                while (buf[at] == '\r' || buf[at] == '\n')
                    at++;
                break;
            }
    }
    f = CreateFileA(ini, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
    if (f == INVALID_HANDLE_VALUE)
        return;
    if (at < 0) {
        WriteFile(f, buf, n, &w, 0);
        if (n && buf[n - 1] != '\n')
            WriteFile(f, "\r\n", 2, &w, 0);
        WriteFile(f, "[rename]\r\n", 10, &w, 0);
        WriteFile(f, line, (DWORD)lstrlenA(line), &w, 0);
    } else {
        WriteFile(f, buf, (DWORD)at, &w, 0);
        WriteFile(f, line, (DWORD)lstrlenA(line), &w, 0);
        WriteFile(f, buf + at, n - (DWORD)at, &w, 0);
    }
    CloseHandle(f);
}

/* ------------------------------------------------- embedded files */

/* What Setup installs lies next to it, in the folders it came with:
 *   Programs\   the programs and their helper VxDs
 *   Drivers\    one folder per device: the driver and its INF
 * Nothing it installs is inside SETUP.EXE itself. */
static char src_root[MAX_PATH];     /* the folder SETUP.EXE is in */

static const struct { int id; const char *path; } src_files[] = {
    { RES_README,      "README.TXT" },
    { RES_CAMERA,      "Programs\\Camera\\CAMERA.EXE" },
    { RES_LAPMGR,      "Programs\\Laptop-Manager\\LAPMGR.EXE" },
    { RES_W98CPU,      "Programs\\Laptop-Manager\\W98CPU.VXD" },
    { RES_FNKEYS,      "Programs\\FnKeys\\FNKEYS.EXE" },
    { RES_FNHOOK,      "Programs\\FnKeys\\FNHOOK.DLL" },
    { RES_W98KEYS,     "Programs\\FnKeys\\W98KEYS.VXD" },
    { RES_NETTRAY,     "Programs\\Network-Tray\\NETTRAY.EXE" },
    { RES_W98WIFI,     "Programs\\Network-Tray\\W98WIFI.VXD" },
    { RES_BTTRAY,      "Programs\\BtTray\\BTTRAY.EXE" },
    { RES_SYSNUL_INF,  "Drivers\\System-Devices\\SYSNUL98.INF" },
    { RES_VAIOLCD_INF, "Drivers\\System-Devices\\VAIOLCD.INF" },
    { RES_RICOHSD_MPD, "Drivers\\Ricoh-SD\\RICOHSD.MPD" },
    { RES_RICOHSD_INF, "Drivers\\Ricoh-SD\\RICOHSD.INF" },
    { RES_W98CAM_SYS,  "Drivers\\Webcam\\W98CAM.SYS" },
    { RES_W98CAM_INF,  "Drivers\\Webcam\\W98CAM.INF" },
    { RES_RICOHMS_MPD, "Drivers\\Memory-Stick\\RICOHMS.MPD" },
    { RES_RICOHMS_INF, "Drivers\\Memory-Stick\\RICOHMS.INF" },
    { RES_W98ALC_SYS,  "Drivers\\Ethernet\\W98ALC.SYS" },
    { RES_W98ALC_INF,  "Drivers\\Ethernet\\W98ALC.INF" },
    { RES_HDA_SYS,     "Drivers\\Audio-HDA\\HDA.SYS" },
    { RES_HDA_INF,     "Drivers\\Audio-HDA\\HDA.INF" },
    { RES_V9X_INF,     "Drivers\\Display-Velocity9x\\VELOCITY9X.INF" },
    { RES_V9X_DISP,    "Drivers\\Display-Velocity9x\\V9XDISP.DRV" },
    { RES_V9X_MINI,    "Drivers\\Display-Velocity9x\\V9XMINI.VXD" },
    { RES_V9X_SETP,    "Drivers\\Display-Velocity9x\\V9XSETP.DLL" },
    { RES_V9X_HAL,     "Drivers\\Display-Velocity9x\\V9XHAL.DLL" },
    { RES_V9X_GL,      "Drivers\\Display-Velocity9x\\V9XGL.DLL" },
    { RES_V9X_GLIDE2,  "Drivers\\Display-Velocity9x\\GLIDE2X.DLL" },
    { RES_V9X_GLIDE3,  "Drivers\\Display-Velocity9x\\GLIDE3X.DLL" },
    { RES_V9X_3DCIF,   "Drivers\\Display-Velocity9x\\ATI3DCIF.DLL" },
    { RES_V9X_TRACE,   "Drivers\\Display-Velocity9x\\V9XTRACE.EXE" },
    { RES_V9X_UPD,     "Drivers\\Display-Velocity9x\\V9XUPD.EXE" },
    { RES_W98ATH_SYS,  "Drivers\\Wi-Fi-Atheros-AR9285\\W98ATH.SYS" },
    { RES_W98ATH_INF,  "Drivers\\Wi-Fi-Atheros-AR9285\\W98ATH.INF" },
    { RES_W98BT,       "Drivers\\Bluetooth\\W98BT.SYS" },
    { RES_W98BT_INF,   "Drivers\\Bluetooth\\W98BT.INF" },
};
#define NSRC ((int)(sizeof(src_files) / sizeof(src_files[0])))

/* the first file of the release that is not where it belongs, or 0 */
static const char *src_missing(void)
{
    char p[MAX_PATH];
    int i;
    for (i = 0; i < NSRC; i++) {
        lstrcpyA(p, src_root);
        lstrcatA(p, "\\");
        lstrcatA(p, src_files[i].path);
        if (GetFileAttributesA(p) == 0xFFFFFFFFu)
            return src_files[i].path;
    }
    return 0;
}

/* a file of the release, read once and kept */
const BYTE *payload(int id, DWORD *size)
{
    static struct { BYTE *data; DWORD size; int tried; } got[NSRC];
    int i;
    for (i = 0; i < NSRC; i++)
        if (src_files[i].id == id) {
            if (!got[i].tried) {
                char p[MAX_PATH];
                HANDLE f;
                DWORD n = 0, sz;
                got[i].tried = 1;
                lstrcpyA(p, src_root);
                lstrcatA(p, "\\");
                lstrcatA(p, src_files[i].path);
                f = CreateFileA(p, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
                if (f != INVALID_HANDLE_VALUE) {
                    sz = GetFileSize(f, 0);
                    if (sz != 0xFFFFFFFFu && (got[i].data = (BYTE *)GlobalAlloc(GMEM_FIXED, sz ? sz : 1)) != 0) {
                        if (ReadFile(f, got[i].data, sz, &n, 0) && n == sz)
                            got[i].size = sz;
                        else {
                            GlobalFree((HGLOBAL)got[i].data);
                            got[i].data = 0;
                        }
                    }
                    CloseHandle(f);
                }
            }
            *size = got[i].size;
            return got[i].data;
        }
    *size = 0;
    return 0;
}

int same_content(const char *path, const BYTE *data, DWORD size)
{
    static BYTE buf[65536];
    HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, 0, OPEN_EXISTING, 0, 0);
    DWORD off = 0, n;
    int same = 1;
    if (f == INVALID_HANDLE_VALUE)
        return 0;
    if (GetFileSize(f, 0) != size)
        same = 0;
    while (same && off < size) {
        DWORD want = size - off > sizeof(buf) ? sizeof(buf) : size - off, i;
        if (!ReadFile(f, buf, want, &n, 0) || n != want)
            same = 0;
        for (i = 0; same && i < n; i++)
            if (buf[i] != data[off + i])
                same = 0;
        off += n;
    }
    CloseHandle(f);
    return same;
}

/* written in chunks so the Setup Status bar follows the copy */
int write_file(const char *path, const BYTE *data, DWORD size)
{
    HANDLE f = CreateFileA(path, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
    DWORD off = 0, w;
    if (f == INVALID_HANDLE_VALUE)
        return 0;
    while (off < size) {
        DWORD n = size - off > 32768 ? 32768 : size - off;
        if (!WriteFile(f, data + off, n, &w, 0) || w != n)
            break;
        off += n;
        progress_bytes(n);
    }
    CloseHandle(f);
    return off == size;
}

/* Install one embedded file. Files in use (a loaded driver) are written next
 * to the target as *.NEW and swapped in at the next restart. */

/* returns IF_*: unchanged, new file, existing file replaced, or replaced at
 * the next restart because it is in use */
int install_file(int id, const char *dir, const char *name, const char *what)
{
    char dst[MAX_PATH], tmp[MAX_PATH];
    DWORD size;
    const BYTE *data = payload(id, &size);
    int i, existed;
    if (!data)
        return IF_FAILED;
    make_dirs(dir);
    path_join(dst, dir, name);
    progress_file(dst);
    if (same_content(dst, data, size)) {
        progress_bytes(size);
        return IF_SAME;
    }
    existed = file_exists(dst);
    if (write_file(dst, data, size))
        return existed ? IF_UPDATED : IF_NEW;
    /* in use: W98ATH.SYS -> W98ATH.NEW, then WININIT.INI */
    lstrcpyA(tmp, dst);
    for (i = lstrlenA(tmp); i > 0 && tmp[i - 1] != '.' && tmp[i - 1] != '\\'; i--)
        ;
    if (i > 0 && tmp[i - 1] == '.')
        lstrcpyA(tmp + i, "NEW");
    else
        cat(tmp, ".NEW");
    if (!write_file(tmp, data, size)) {
        addreport("Could not write %s (%s).\r\n", dst, what);
        return IF_FAILED;
    }
    wininit_add(dst, tmp);
    need_reboot = 1;
    return IF_AT_RESTART;
}

/* ------------------------------------------------- shortcuts */

static const GUID my_CLSID_ShellLink = { 0x00021401, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };
static const GUID my_IID_IShellLinkA = { 0x000214EE, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };
static const GUID my_IID_IPersistFile = { 0x0000010B, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };

static int make_shortcut(const char *lnk, const char *target, const char *args, const char *workdir,
                         const char *desc)
{
    IShellLinkA *sl = 0;
    IPersistFile *pf = 0;
    WCHAR wpath[MAX_PATH];
    int ok = 0;
    if (FAILED(CoCreateInstance(&my_CLSID_ShellLink, 0, CLSCTX_INPROC_SERVER, &my_IID_IShellLinkA, (void **)&sl)))
        return 0;
    sl->lpVtbl->SetPath(sl, target);
    sl->lpVtbl->SetArguments(sl, args ? args : "");
    sl->lpVtbl->SetWorkingDirectory(sl, workdir);
    sl->lpVtbl->SetDescription(sl, desc);
    if (SUCCEEDED(sl->lpVtbl->QueryInterface(sl, &my_IID_IPersistFile, (void **)&pf))) {
        MultiByteToWideChar(CP_ACP, 0, lnk, -1, wpath, MAX_PATH);
        ok = SUCCEEDED(pf->lpVtbl->Save(pf, wpath, TRUE));
        pf->lpVtbl->Release(pf);
    }
    sl->lpVtbl->Release(sl);
    return ok;
}

/* Start > Programs */
static void start_programs(char *out)
{
    if (!reg_get(HKEY_CURRENT_USER, REG_FOLDERS, "Programs", out, MAX_PATH)) {
        GetWindowsDirectoryA(out, MAX_PATH);
        path_join(out, out, "Start Menu\\Programs");
    }
}

/* our group in it */
static void programs_folder(char *out)
{
    start_programs(out);
    path_join(out, out, MENU_GROUP);
}

/* asks a running program to exit and waits until its process is gone (BtTray
 * finishes a radio read first, up to 5 s), so its files can be replaced */
static void close_class(const char *cls)
{
    HWND w = FindWindowA(cls, 0);
    DWORD pid = 0;
    HANDLE p;
    int i;
    if (!w)
        return;
    GetWindowThreadProcessId(w, &pid);
    p = pid ? OpenProcess(SYNCHRONIZE, FALSE, pid) : 0;
    PostMessageA(w, WM_CLOSE, 0, 0);
    if (p) {
        WaitForSingleObject(p, 10000);
        CloseHandle(p);
    } else {
        for (i = 0; i < 80 && FindWindowA(cls, 0); i++)
            Sleep(100);
    }
    Sleep(300);
}

/* ------------------------------------------------- install options */

static struct {
    int bt_drv;                     /* W98BT.SYS */
    char dir[MAX_PATH];             /* where the programs go */
} opt;

void default_folder(char *out)
{
    if (!reg_get(HKEY_LOCAL_MACHINE, REG_CV, "ProgramFilesDir", out, MAX_PATH))
        lstrcpyA(out, "C:\\Program Files");
    path_join(out, out, DEF_FOLDER);
}

static DWORD res_size(int id)
{
    DWORD n = 0;
    payload(id, &n);
    return n;
}

/* Bluetooth: planned like the other drivers, installed by bt.c */
static int is_setup(int kind) { return kind == FX_BT_SETUP; }

/* drivers drvinst.c is to install */
static int wanted(void)
{
    int i, n = 0;
    for (i = 0; i < nfixes; i++)
        n += fixes[i].want && !is_setup(fixes[i].kind);
    return n;
}

/* ------------------------------------------------- progress */

static HWND prog_bar, prog_file, prog_step;
static DWORD prog_total, prog_done;

static void pump(void)
{
    MSG m;
    while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE)) {
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
}

void progress_bytes(DWORD n)
{
    prog_done += n;
    if (prog_bar && prog_total)
        SendMessageA(prog_bar, PBM_SETPOS, (WPARAM)(MulDiv((int)(prog_done > prog_total ? prog_total : prog_done),
                                                            1000, (int)prog_total)), 0);
    pump();
    if (prog_bar)
        Sleep(8);                       /* lets the eye follow the bar, as installers of the time did */
}

void progress_file(const char *path)
{
    if (prog_file)
        SetWindowTextA(prog_file, path);
    pump();
}

void progress_step(const char *text)
{
    if (prog_step)
        SetWindowTextA(prog_step, text);
    if (prog_file)
        SetWindowTextA(prog_file, "");
    progress_bytes(prog_total / 50 + 1);
    Sleep(150);
}

static void reg_delete_value(HKEY root, const char *key, const char *name)
{
    HKEY k;
    if (RegOpenKeyExA(root, key, 0, KEY_ALL_ACCESS, &k) == ERROR_SUCCESS) {
        RegDeleteValueA(k, name);
        RegCloseKey(k);
    }
}

void remove_file(const char *path)
{
    if (!file_exists(path))
        return;
    if (!DeleteFileA(path)) {
        wininit_add("NUL", path);
        need_reboot = 1;
    }
}

/* ------------------------------------------------- the programs */

/* what is on the computer already */
/* What is installed is what the records say (HKLM\Software\WIN98PC\Components
 * and ...\Drivers); no file or device is looked at for it. */
enum { CS_NEW,                      /* no record: offered, ticked */
       CS_UPDATE,                   /* a record of another version: offered as an update, ticked */
       CS_DONE };                   /* a record of this version: not ticked, can be installed again */

static int rec_state(int recorded, const char *ver)
{
    return !recorded ? CS_NEW : lstrcmpA(ver, VERSION) ? CS_UPDATE : CS_DONE;
}

enum { IN_DIR, IN_SYSTEM };         /* a file's place: the programs' folder, Windows' SYSTEM folder */
enum { FOR_ALL, FOR_WIFI, FOR_BT,   /* offered on every computer, or only with that hardware */
       FOR_LAPTOP };                /* only on a laptop model FnKeys and Laptop Manager know */
#define APP_FILES 3

/* One program: its files, how it starts and its shortcut. To add a program,
 * or to rename or move a file of one, change this table only: what an earlier
 * version installed is found through its record, not through code here. */
struct app {
    const char *id;                 /* the record's key name: never change it */
    const char *name, *desc;        /* as shown in the list ("" = not shown, always installed) */
    struct { int res, where; const char *name; } files[APP_FILES];     /* files[0] is what is run */
    const char *run;                /* its "starts with Windows" value, or 0 */
    int run_user;                   /* that value is under HKCU (else HKLM) */
    int run_quoted;                 /* and has the path in quotes */
    const char *lnk, *lnk_desc;     /* Start menu shortcut, or 0 */
    const char *cls;                /* its window: closed before its files change, or 0 */
    int needs;                      /* FOR_* */
    int wait_driver;                /* do not start it while its VxD waits for the restart */
    const char *settings;           /* where it keeps its own settings (HKCU), or 0 */
    /* filled in at run time */
    int want, state, was_running, later;
    char version[32];               /* the version in its record, or "" */
};

static char prev_version[32];       /* the version installed before ("" = a first install) */

static struct app apps[] = {
    { "NetworkTray", "Network Tray", "Wi-Fi and cable networks, from the icon next to the clock.",
      { { RES_NETTRAY, IN_DIR, "NETTRAY.EXE" }, { RES_W98WIFI, IN_SYSTEM, "W98WIFI.VXD" } },
      "NetTray", 1, 0, "Network Tray.lnk", "Wi-Fi and cable: choose a network", "NetTrayMain", FOR_WIFI, 0,
      "Software\\NetTray" },
    { "BtTray", "BtTray", "Bluetooth mice and keyboards: finds, pairs and connects them, from the icon next to the clock.",
      { { RES_BTTRAY, IN_DIR, "BTTRAY.EXE" } },
      "BtTray", 1, 0, "BtTray.lnk", "Search for Bluetooth devices", "BtTrayMain", FOR_BT, 0, 0 },
    { "Camera", "Camera", "Live picture, photos and video from the built-in camera.",
      { { RES_CAMERA, IN_DIR, "CAMERA.EXE" } },
      0, 0, 0, "Camera.lnk", "Live picture from the camera; take pictures and record video", "WIN98PCCamera",
      FOR_ALL, 0, "Software\\WIN98PC\\Camera" },
    { "LaptopManager", "Laptop Manager",
      "Processor speed (Auto, Eco, Performance), Fn Lock and a battery icon, next to the clock.",
      { { RES_LAPMGR, IN_DIR, "LAPMGR.EXE" }, { RES_W98CPU, IN_SYSTEM, "W98CPU.VXD" } },
      "LaptopManager", 0, 1, "Laptop Manager.lnk", "Processor speed and temperature in the tray; Fn Lock",
      "LaptopManagerMain", FOR_LAPTOP, 0, "Software\\LaptopManager" },
    { "FnKeys", "FnKeys", "Makes the Fn keys work: volume, mute and screen brightness.",
      { { RES_FNKEYS, IN_DIR, "FNKEYS.EXE" }, { RES_FNHOOK, IN_DIR, "FNHOOK.DLL" },
        { RES_W98KEYS, IN_SYSTEM, "W98KEYS.VXD" } },
      "FnKeys", 0, 1, 0, 0, "FnKeysMain", FOR_LAPTOP, 1, "Software\\FnKeys" },
    { "ReadMe", "", "",
      { { RES_README, IN_DIR, "README.TXT" } },
      0, 0, 0, "Read Me.lnk", "What WIN98PC Setup installed and how to use it", 0, FOR_ALL, 0 },
};
#define NAPPS ((int)(sizeof(apps) / sizeof(apps[0])))

static int have_wifi_card(void);
static int have_bt_radio(void);
static int same_file(const char *a, const char *b);
static const char *fix_name(const struct fix *f);

/* is this program for this computer? */
static int app_offered(const struct app *a)
{
    return a->needs == FOR_WIFI ? have_wifi_card() : a->needs == FOR_BT ? have_bt_radio() :
           a->needs == FOR_LAPTOP ? machine_of(&scan)->laptop_tools : 1;
}

/* where file f of a program goes */
static void app_path(const struct app *a, int f, char *out)
{
    char dir[MAX_PATH];
    if (a->files[f].where == IN_SYSTEM)
        GetSystemDirectoryA(dir, MAX_PATH);
    else
        lstrcpyA(dir, opt.dir);
    path_join(out, dir, a->files[f].name);
}

/* ------------------------------------------------- the records */

/* HKLM\Software\WIN98PC\Components\<id>, written when a program is installed:
 *   Version    the Setup version that installed it
 *   Files      every file, full paths, separated by ";"
 *   Run        its "starts with Windows" value (RunRoot: HKLM or HKCU)
 *   Shortcut   its Start menu shortcut, full path
 *   Window     its window class, to close it before its files are touched
 *   Settings   the key it keeps its own settings in (HKCU): only a full
 *              uninstall deletes it
 * comp_remove() undoes an install from its record alone. An update is
 * comp_remove() and then a fresh install, so a file a new version no longer
 * has, or has under another name or in another place, does not stay behind.
 * Settings the programs keep themselves (HKCU) are in no record and stay. */

static void comp_key(const char *id, char *out)
{
    lstrcpyA(out, REG_COMPS "\\");
    cat(out, id);
}

static int have_records(void)
{
    HKEY k;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, REG_COMPS, 0, KEY_READ, &k) != ERROR_SUCCESS)
        return 0;
    RegCloseKey(k);
    return 1;
}

/* is path one of the ";"-separated list? */
static int in_list(const char *list, const char *path)
{
    char one[MAX_PATH];
    int n;
    while (*list) {
        for (n = 0; list[n] && list[n] != ';'; n++)
            ;
        if (n < MAX_PATH) {
            lstrcpynA(one, list, n + 1);
            if (!lstrcmpiA(one, path))
                return 1;
        }
        list += n + (list[n] == ';');
    }
    return 0;
}

/* the file, and the log a program writes next to itself when run with /log */
static void remove_with_log(const char *path)
{
    char log[MAX_PATH];
    int n = lstrlenA(path);
    remove_file(path);
    if (n > 4 && n < MAX_PATH && !lstrcmpiA(path + n - 4, ".EXE")) {
        lstrcpyA(log, path);
        lstrcpyA(log + n - 4, ".LOG");
        remove_file(log);
    }
}

/* takes out what a record lists, and the record. keep: the files about to be
 * installed again (full paths, ";" between), which are replaced in place, or
 * 0 to remove everything. */
static void comp_remove(const char *id, const char *keep)
{
    char key[200], files[1024], v[MAX_PATH], root[8], *p, *e;
    comp_key(id, key);
    if (reg_get(HKEY_LOCAL_MACHINE, key, "Window", v, sizeof(v)))
        close_class(v);
    reg_get(HKEY_LOCAL_MACHINE, key, "Files", files, sizeof(files));
    for (p = files; *p; p = e) {
        for (e = p; *e && *e != ';'; e++)
            ;
        if (*e)
            *e++ = 0;
        if (!keep || !in_list(keep, p))
            remove_with_log(p);
    }
    if (reg_get(HKEY_LOCAL_MACHINE, key, "Run", v, sizeof(v))) {
        reg_get(HKEY_LOCAL_MACHINE, key, "RunRoot", root, sizeof(root));
        reg_delete_value(lstrcmpiA(root, "HKCU") ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER, REG_RUN, v);
    }
    if (reg_get(HKEY_LOCAL_MACHINE, key, "Shortcut", v, sizeof(v)))
        DeleteFileA(v);
    reg_delete_tree(HKEY_LOCAL_MACHINE, key);
}

/* records of programs this version no longer has (dropped, or renamed):
 * taken out with their files, shortcut, "starts with Windows" entry and
 * settings. A file one of this version's programs also has stays (a renamed
 * program keeps its VxD, which Windows holds open until the restart). */
static void remove_dropped(void)
{
    static char keep[2048];
    HKEY k;
    char id[64], key[200], s[200], p[MAX_PATH];
    DWORD i = 0;
    int j, f;
    keep[0] = 0;
    for (j = 0; j < NAPPS; j++)
        for (f = 0; f < APP_FILES && apps[j].files[f].name; f++) {
            app_path(&apps[j], f, p);
            if (lstrlenA(keep) + lstrlenA(p) + 2 < (int)sizeof(keep)) {
                if (keep[0])
                    cat(keep, ";");
                cat(keep, p);
            }
        }
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, REG_COMPS, 0, KEY_READ, &k) != ERROR_SUCCESS)
        return;
    while (RegEnumKeyA(k, i, id, sizeof(id)) == ERROR_SUCCESS) {
        for (j = 0; j < NAPPS && lstrcmpiA(apps[j].id, id); j++)
            ;
        if (j < NAPPS) {
            i++;
            continue;
        }
        comp_key(id, key);
        if (reg_get(HKEY_LOCAL_MACHINE, key, "Settings", s, sizeof(s)))
            reg_delete_tree(HKEY_CURRENT_USER, s);
        comp_remove(id, keep);      /* deletes the key: index i is the next one now */
    }
    RegCloseKey(k);
}

/* installed already? Its record says. */
static int app_state(struct app *a)
{
    char key[200];
    comp_key(a->id, key);
    return rec_state(reg_get(HKEY_LOCAL_MACHINE, key, "Version", a->version, sizeof(a->version)), a->version);
}

/* removes what the record of an earlier install lists, installs the program
 * and writes its record */
static void app_install(struct app *a)
{
    char key[200], files[1024], p[MAX_PATH], dir[MAX_PATH], exe[MAX_PATH], v[MAX_PATH + 4];
    int i, r, restart = 0;
    files[0] = 0;
    for (i = 0; i < APP_FILES && a->files[i].name; i++) {
        app_path(a, i, p);
        if (i)
            cat(files, ";");
        cat(files, p);
    }
    if (a->cls)
        close_class(a->cls);
    comp_remove(a->id, files);
    a->later = 0;
    for (i = 0; i < APP_FILES && a->files[i].name; i++) {
        app_path(a, i, p);
        lstrcpyA(dir, p);
        dir[lstrlenA(p) - lstrlenA(a->files[i].name) - 1] = 0;
        r = install_file(a->files[i].res, dir, a->files[i].name, a->name[0] ? a->name : "instructions");
        if (r == IF_AT_RESTART && a->files[i].where == IN_DIR)
            a->later = 1;
        /* a VxD stays loaded until Windows restarts: a changed one is used from then on */
        if (r == IF_AT_RESTART || (a->files[i].where == IN_SYSTEM && r == IF_UPDATED))
            restart = 1;
    }
    if (restart) {
        need_reboot = 1;
        if (a->wait_driver)
            a->later = 1;
    }
    app_path(a, 0, exe);
    comp_key(a->id, key);
    reg_set(HKEY_LOCAL_MACHINE, key, "Version", VERSION);
    reg_set(HKEY_LOCAL_MACHINE, key, "Files", files);
    if (a->cls)
        reg_set(HKEY_LOCAL_MACHINE, key, "Window", a->cls);
    if (a->settings)
        reg_set(HKEY_LOCAL_MACHINE, key, "Settings", a->settings);
    if (a->run) {
        wsprintfA(v, a->run_quoted ? "\"%s\"" : "%s", exe);
        reg_set(a->run_user ? HKEY_CURRENT_USER : HKEY_LOCAL_MACHINE, REG_RUN, a->run, v);
        reg_set(HKEY_LOCAL_MACHINE, key, "Run", a->run);
        reg_set(HKEY_LOCAL_MACHINE, key, "RunRoot", a->run_user ? "HKCU" : "HKLM");
    }
    if (a->lnk) {
        programs_folder(p);
        make_dirs(p);
        path_join(p, p, a->lnk);
        if (make_shortcut(p, exe, 0, opt.dir, a->lnk_desc))
            reg_set(HKEY_LOCAL_MACHINE, key, "Shortcut", p);
    }
}

/* ------------------------------------------------- the install */

#define FIX_WEIGHT 65536            /* progress bar share of one driver */

static void run_install(void)
{
    char result[300], exe[MAX_PATH];
    int i, f, n = wanted(), by_windows = 0;

    report[0] = 0;
    need_reboot = drivers_at_restart;
    prog_total = (n + 3) * FIX_WEIGHT + 1 + (opt.bt_drv ? res_size(RES_W98BT) : 0);
    for (i = 0; i < NAPPS; i++) {
        apps[i].was_running = apps[i].cls && FindWindowA(apps[i].cls, 0);
        apps[i].later = 0;
        for (f = 0; apps[i].want && f < APP_FILES && apps[i].files[f].name; f++)
            prog_total += res_size(apps[i].files[f].res);
    }
    prog_total += prog_total / 10;
    prog_done = 0;
    make_dirs(opt.dir);
    remove_dropped();

    for (i = 0; i < nfixes; i++) {
        struct fix *x = &fixes[i];
        if (!x->want || is_setup(x->kind))
            continue;
        progress_step(fix_name(x));
        if (fix_apply(x, &scan, result, sizeof(result))) {
            fix_record(x, &scan, VERSION);
            by_windows |= has_text_ci(result, "Windows installs it");
            if (x->kind == FX_WIFI)
                wifi_free_irq();    /* serial ports that are not there must not hold the card's IRQ */
        } else
            addreport("%s: %s.\r\n", fix_name(x), result);
        progress_bytes(FIX_WEIGHT);
    }
    if (n) {
        fixes_end();
        need_reboot = 1;            /* Windows starts a new driver at the restart */
    }
    if (by_windows)
        addreport("At the restart Windows finds the devices again (\"New hardware found\") and installs "
                  "their drivers itself. If it asks to restart once more, say yes.\r\n", "", "");
    if (opt.bt_drv) {
        progress_step("Installing the Bluetooth driver...");
        bt_install();
        driver_record("Bluetooth", VERSION, 0);
        progress_bytes(FIX_WEIGHT);
    }
    drivers_details();              /* provider, hardware version: for what was just set up too */

    progress_step("Copying program files...");
    CoInitialize(0);                /* the shortcuts */
    for (i = 0; i < NAPPS; i++)
        if (apps[i].want)
            app_install(&apps[i]);
    CoUninitialize();
    reg_set(HKEY_LOCAL_MACHINE, REG_APP, "InstallDir", opt.dir);
    reg_set(HKEY_LOCAL_MACHINE, REG_APP, "Version", VERSION);
    {   /* the uninstall: Setup itself in the programs' folder, listed in Add/Remove Programs */
        char self[MAX_PATH], cmd[MAX_PATH + 16];
        GetModuleFileNameA(0, self, MAX_PATH);
        path_join(exe, opt.dir, SETUP_EXE);
        if (!same_file(self, exe))
            CopyFileA(self, exe, FALSE);
        wsprintfA(cmd, "\"%s\" /uninstall", exe);
        reg_set(HKEY_LOCAL_MACHINE, REG_UNINST, "DisplayName", PRODUCT_NAME);
        reg_set(HKEY_LOCAL_MACHINE, REG_UNINST, "UninstallString", cmd);
    }

    /* the programs that start with Windows: now too, unless one waits for the
       restart (a file in use; or, newly installed, a driver it needs) */
    for (i = 0; i < NAPPS; i++) {
        struct app *a = &apps[i];
        if (!a->run || a->later || (a->cls && FindWindowA(a->cls, 0)))
            continue;
        if (a->want ? !a->was_running && need_reboot && a->needs != FOR_ALL : !a->was_running)
            continue;
        app_path(a, 0, exe);
        if (file_exists(exe))
            WinExec(exe, SW_SHOWNORMAL);
    }
    SendMessageA(prog_bar, PBM_SETPOS, 1000, 0);
    SetWindowTextA(prog_step, "Setup is complete.");
    SetWindowTextA(prog_file, "");
    pump();
    Sleep(400);
}

/* ------------------------------------------------- uninstall */

/* the same file, however each path is spelled (long or 8.3 names) */
static int same_file(const char *a, const char *b)
{
    char sa[MAX_PATH], sb[MAX_PATH];
    if (!GetShortPathNameA(a, sa, MAX_PATH))
        lstrcpynA(sa, a, MAX_PATH);
    if (!GetShortPathNameA(b, sb, MAX_PATH))
        lstrcpynA(sb, b, MAX_PATH);
    return !lstrcmpiA(sa, sb);
}

#define UNINST_TEMP "W98PCUNI.EXE"  /* Setup's copy in TEMP while it removes its own folder */

static int do_uninstall(HWND owner)
{
    char dir[MAX_PATH], id[100], p[MAX_PATH], self[MAX_PATH], tmp[MAX_PATH], cmd[MAX_PATH + 16];
    HKEY k;
    int i, drivers, from_temp;
    default_folder(opt.dir);
    if (reg_get(HKEY_LOCAL_MACHINE, REG_APP, "InstallDir", dir, MAX_PATH))
        lstrcpyA(opt.dir, dir);
    /* started from the programs' folder (Add/Remove Programs): a program cannot
       delete itself, so a copy in TEMP does the work and that folder can go */
    GetModuleFileNameA(0, self, MAX_PATH);
    path_join(p, opt.dir, SETUP_EXE);
    GetTempPathA(MAX_PATH, tmp);
    path_join(tmp, tmp, UNINST_TEMP);
    from_temp = same_file(self, tmp);
    if (same_file(self, p) && CopyFileA(self, tmp, FALSE)) {
        wsprintfA(cmd, "\"%s\" /uninstall", tmp);
        if (WinExec(cmd, SW_SHOWNORMAL) > 31)
            return 1;
    }
    i = MessageBoxA(owner, "Remove " PRODUCT_NAME "?\r\n\r\n"
                       "Yes:\teverything: the programs, their settings and saved Wi-Fi networks, and the "
                       "drivers. Wi-Fi, the network cable port, Bluetooth, the camera and the card readers "
                       "stop working; Windows finds those devices again at the restart and may ask for a "
                       "driver.\r\n"
                       "No:\tthe programs only. The drivers stay and the devices keep working; settings and "
                       "saved Wi-Fi networks are kept.\r\n"
                       "Cancel:\tnothing is removed.\r\n\r\n"
                       "Pictures and videos in My Documents\\Camera are never deleted.",
                    APP_TITLE, MB_YESNOCANCEL | MB_ICONQUESTION | MB_DEFBUTTON2);
    if (i != IDYES && i != IDNO)
        return 0;
    drivers = i == IDYES;
    need_reboot = 0;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, REG_COMPS, 0, KEY_READ, &k) == ERROR_SUCCESS) {
        for (i = 0; i < 64 && RegEnumKeyA(k, 0, id, sizeof(id)) == ERROR_SUCCESS; i++) {
            char key[200], s[200];
            comp_key(id, key);
            if (drivers && reg_get(HKEY_LOCAL_MACHINE, key, "Settings", s, sizeof(s)))
                reg_delete_tree(HKEY_CURRENT_USER, s);
            comp_remove(id, 0);     /* deletes the key: the next one is at index 0 again */
        }
        RegCloseKey(k);
    }
    if (drivers) {
        /* the programs' settings, and the keys around them */
        static const char *const more[] = { "Software\\BtTray", "Software\\WIN98PC" };
        for (i = 0; i < NAPPS; i++)
            if (apps[i].settings)
                reg_delete_tree(HKEY_CURRENT_USER, apps[i].settings);
        for (i = 0; i < 2; i++)
            reg_delete_tree(HKEY_CURRENT_USER, more[i]);
        /* BtTray's paired devices and their link keys */
        reg_delete_tree(HKEY_LOCAL_MACHINE, "Software\\NET98\\Bluetooth");
    }
    if (drivers) {
        HCURSOR old = SetCursor(LoadCursorA(0, (LPCSTR)IDC_WAIT));
        scan_devices(&scan);
        drivers_adopt(&scan, VERSION);      /* what was installed before there were records */
        drivers_uninstall();
        need_reboot = 1;
        SetCursor(old);
    }
    path_join(p, opt.dir, SETUP_EXE);
    remove_file(p);
    programs_folder(p);
    RemoveDirectoryA(p);
    RemoveDirectoryA(opt.dir);      /* stays if something else is in it */
    reg_delete_tree(HKEY_LOCAL_MACHINE, REG_UNINST);
    if (drivers)
        reg_delete_tree(HKEY_LOCAL_MACHINE, REG_APP);
    else {                          /* the driver records stay with the drivers, for a later uninstall */
        reg_delete_tree(HKEY_LOCAL_MACHINE, REG_COMPS);
        reg_delete_value(HKEY_LOCAL_MACHINE, REG_APP, "Version");
        reg_delete_value(HKEY_LOCAL_MACHINE, REG_APP, "InstallDir");
    }
    if (from_temp)
        wininit_add("NUL", self);   /* this copy: deleted at the next restart */
    if (drivers) {
        if (MessageBoxA(owner, "Everything was removed. Windows has to restart to finish.\r\n\r\n"
                               "Restart now?", APP_TITLE, MB_YESNO | MB_ICONQUESTION) == IDYES)
            ExitWindowsEx(EWX_REBOOT, 0);
    } else
        MessageBoxA(owner, need_reboot ? "The programs were removed. Some files are in use and will be deleted when "
                                         "Windows restarts."
                                       : "The programs were removed.", APP_TITLE, MB_ICONINFORMATION);
    return 1;
}

/* ------------------------------------------------- the wizard */

/* The classic setup wizard of Windows 98 itself, as the Bluetooth and Wi-Fi
 * setups had it: a black band with the product name, a navy screen, and the
 * wizard window on it. */

enum { PG_WELCOME, PG_COMPONENTS, PG_STATUS, PG_DONE, PG_COUNT };

#define IDC_BACK    100
#define IDC_NEXT    101
#define IDC_CANCEL  102
#define IDC_COMPS   110
#define IDC_REBOOT  116
#define IDC_LATER   117
#define IDC_REMOVE  118

#define WIZ_W 500
#define WIZ_H 344
#define PX 20                       /* page content x */
#define PW (WIZ_W - 2 * PX)         /* page content width */
#define PY 26                       /* page content y offset: below the page title */

static HWND backdrop, wiz, btn_back, btn_next, btn_cancel;
static HWND page_ctl[40];
static int page_n, page;
static HFONT font, font_bold, font_title, font_head;
static int finished;

static HWND add(const char *cls, const char *text, DWORD style, int x, int y, int w, int h, int id)
{
    HWND c = CreateWindowExA(lstrcmpA(cls, "EDIT") && lstrcmpA(cls, WC_LISTVIEWA) ? 0 : WS_EX_CLIENTEDGE, cls,
                             text, WS_CHILD | WS_VISIBLE | style, x, y + PY, w, h, wiz, (HMENU)(INT_PTR)id, hinst, 0);
    SendMessageA(c, WM_SETFONT, (WPARAM)font, 0);
    if (page_n < (int)(sizeof(page_ctl) / sizeof(page_ctl[0])))
        page_ctl[page_n++] = c;
    return c;
}

/* the page's icon and its title in large bold letters, as in Windows 98 Setup */
static HWND heading(const char *text)
{
    HWND icon = add("STATIC", "", SS_ICON, PX, 10 - PY, 32, 32, 0);
    HWND c = add("STATIC", text, SS_LEFT, PX + 44, 16 - PY, PW - 44, 26, 0);
    SendMessageA(icon, STM_SETICON, (WPARAM)LoadIconA(hinst, MAKEINTRESOURCEA(RES_ICON)), 0);
    SendMessageA(c, WM_SETFONT, (WPARAM)font_head, 0);
    return c;
}

static void clear_page(void)
{
    while (page_n)
        DestroyWindow(page_ctl[--page_n]);
}

static int checked(int id) { return IsDlgButtonChecked(wiz, id) == BST_CHECKED; }
static int confirm_exit(void)
{
    return MessageBoxA(wiz, "Setup is not complete. If you quit the Setup program now, nothing will be "
                            "changed.\r\n\r\nYou may run the Setup program again at a later time.\r\n\r\n"
                            "Quit Setup?",
                       "Exit Setup", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES;
}

/* ---- Select Components: everything Setup can install, each with a check box */

struct comp {
    char name[112];
    const char *desc;
    int *flag;
    int state;
};
static struct comp comps[FIX_MAX + NAPPS + 8];
static int ncomps, comps_filling;
static HWND comp_list, comp_desc;

/* ver: the version installed, when a record says so (or 0) */
static void add_comp(const char *name, const char *desc, int *flag, int state, const char *ver)
{
    struct comp *c;
    if (ncomps >= (int)(sizeof(comps) / sizeof(comps[0])))
        return;
    c = &comps[ncomps++];
    lstrcpynA(c->name, name, sizeof(c->name) - 40);
    if (state == CS_DONE)
        wsprintfA(c->name + lstrlenA(c->name), " - %.12s%sinstalled", ver ? ver : "", ver && ver[0] ? " " : "");
    else if (state == CS_UPDATE && ver && ver[0] && lstrcmpA(ver, VERSION))
        wsprintfA(c->name + lstrlenA(c->name), " - update %.12s to " VERSION, ver);
    else if (state == CS_UPDATE)
        cat(c->name, " - update");
    c->desc = desc;
    c->flag = flag;
    c->state = state;
}

/* ---- the drivers: installed or not, and the version, from their records */

static struct {
    int bt_drv;                     /* CS_* */
    char bt_ver[32];
    int fix[FIX_MAX];               /* CS_* of fixes[i] */
    char fix_ver[FIX_MAX][32];
} inst;

static void detect_installed(void)
{
    int i;
    inst.bt_drv = rec_state(driver_version("Bluetooth", inst.bt_ver, sizeof(inst.bt_ver)), inst.bt_ver);
    for (i = 0; i < nfixes; i++) {
        inst.fix[i] = rec_state(fix_recorded(&fixes[i], &scan, inst.fix_ver[i], sizeof(inst.fix_ver[i])),
                                inst.fix_ver[i]);
        /* The two network adapters are the exception to "the records say what
         * is installed": a record of this version does not help an adapter
         * that Windows did not set up with the driver at the restart (or that
         * someone gave another driver since). The plan saw the adapter itself;
         * where it wants the driver put in, the row is offered and ticked. */
        if ((fixes[i].kind == FX_WIFI || fixes[i].kind == FX_ETH) && fixes[i].recommended &&
            inst.fix[i] == CS_DONE)
            inst.fix[i] = CS_NEW;
        fixes[i].installed = inst.fix[i] != CS_NEW;
        fixes[i].want = inst.fix[i] != CS_DONE;
    }
}

/* is one of these devices in the computer (ids as dev_bus_ids gives them)? */
static int have_wifi_card(void)
{
    int i;
    char ids[20];
    for (i = 0; i < scan.count; i++) {
        if (!scan.devs[i].present)
            continue;
        dev_bus_ids(scan.devs[i].key, ids);
        if (!lstrcmpiA(ids, "PCI 168C:002B") || !lstrcmpiA(ids, "PCI 168C:002A") || !lstrcmpiA(ids, "PCI 168C:001C"))
            return 1;
    }
    return 0;
}

static int have_bt_radio(void)
{
    int i;
    char ids[20];
    for (i = 0; i < scan.count; i++) {
        if (!scan.devs[i].present)
            continue;
        dev_bus_ids(scan.devs[i].key, ids);
        if (!lstrcmpiA(ids, "USB 044E:3017") || has_text_ci(scan.devs[i].compat, "CLASS_E0&SUBCLASS_01&PROT_01"))
            return 1;
    }
    return 0;
}

/* a driver the plan wants installed: its row */
static const char *fix_name(const struct fix *f)
{
    switch (f->kind) {
    case FX_RICOH_SD:   return "SD card reader driver";
    case FX_RICOH_MS:   return "Memory Stick reader driver";
    case FX_WEBCAM:     return "Camera driver";
    case FX_ETH:        return "Ethernet driver";
    case FX_WIFI:       return "Wi-Fi driver";
    case FX_AUDIO:      return "Audio driver (WDMHDA 0.26)";
    case FX_DISPLAY:    return "Display driver (Velocity9x 1.2.0)";
    case FX_PANEL:      return "LCD panel (1366x768)";
    }
    return f->title;                /* "Drive letter S: for the SD card" */
}

static const char *fix_desc(const struct fix *f)
{
    /* the two network drivers: what the plan says of this adapter, since an
     * adapter on another driver is set up anew and one on ours is not */
    if (f->kind == FX_ETH || f->kind == FX_WIFI)
        return f->detail;
    if (f->installed && (f->kind == FX_RICOH_SD || f->kind == FX_RICOH_MS || f->kind == FX_WEBCAM ||
                         f->kind == FX_AUDIO || f->kind == FX_DISPLAY))
        return "Sets the driver up again; Windows starts it at the restart.";
    switch (f->kind) {
    case FX_RICOH_SD:   return "SD and SDHC cards get a drive letter.";
    case FX_RICOH_MS:   return "Memory Stick cards get a drive letter.";
    case FX_WEBCAM:     return "Makes the built-in camera work.";
    case FX_AUDIO:      return "Makes the sound work. WDMHDA, a driver by Andrew Hoffman (MIT licence).";
    case FX_DISPLAY:    return "The panel's resolution in High Colour, DirectDraw, Direct3D and OpenGL. Velocity9x, a driver "
                               "by Michael Dale (GPL 3). The first start after it is in 640x480.";
    case FX_PANEL:      return "Sets the screen up as the VAIO's own panel instead of \"Default Monitor\".";
    case FX_NAME_ONLY:  return "Needs no driver: gets its proper name, so it is no longer an unknown device.";
    case FX_TOUCHPAD:   return "Only the name Device Manager shows; the driver stays the same.";
    case FX_DRIVE_LETTER: return "The card gets the same drive letter every time.";
    }
    return f->detail;
}

static void build_comps(void)
{
    int i;
    ncomps = 0;
    /* the drivers for the devices this computer has */
    for (i = 0; i < nfixes; i++)
        if (!is_setup(fixes[i].kind))
            add_comp(fix_name(&fixes[i]), fix_desc(&fixes[i]), &fixes[i].want, inst.fix[i], inst.fix_ver[i]);
    /* the programs; Bluetooth with its driver, when the hardware is here */
    for (i = 0; i < NAPPS; i++) {
        struct app *a = &apps[i];
        if (!a->name[0] || !app_offered(a))
            continue;
        if (a->needs == FOR_BT)
            add_comp("Bluetooth driver", "Makes the Bluetooth radio work.", &opt.bt_drv, inst.bt_drv, inst.bt_ver);
        add_comp(a->name, a->desc, &a->want, a->state, a->version);
    }
}

static int comp_checked(int i)
{
    return ((SendMessageA(comp_list, LVM_GETITEMSTATE, i, LVIS_STATEIMAGEMASK) & LVIS_STATEIMAGEMASK) >> 12) == 2;
}

static void read_comps(void)
{
    int i;
    for (i = 0; page == PG_COMPONENTS && comp_list && !comps_filling && i < ncomps; i++)
        *comps[i].flag = comp_checked(i);
}

static void show_comp_info(void)
{
    static char d[1700];
    int sel;
    if (!comp_list)
        return;
    sel = (int)SendMessageA(comp_list, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_SELECTED);
    d[0] = 0;
    if (sel >= 0 && sel < ncomps) {
        if (comps[sel].state == CS_DONE)
            lstrcpyA(d, "Already installed. Tick it to install it again.\r\n");
        else if (comps[sel].state == CS_UPDATE)
            lstrcpyA(d, "Setup has a newer version.\r\n");
        lstrcpynA(d + lstrlenA(d), comps[sel].desc, (int)sizeof(d) - lstrlenA(d));
    }
    SetWindowTextA(comp_desc, d);
}

static void fill_comps(void)
{
    LVCOLUMNA col;
    LVITEMA it;
    int i;
    comps_filling = 1;
    SendMessageA(comp_list, LVM_SETEXTENDEDLISTVIEWSTYLE, 0, LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT);
    ZeroMemory(&col, sizeof(col));
    col.mask = LVCF_WIDTH | LVCF_FMT;
    col.fmt = LVCFMT_LEFT;
    col.cx = PW - 24;
    SendMessageA(comp_list, LVM_INSERTCOLUMNA, 0, (LPARAM)&col);
    for (i = 0; i < ncomps; i++) {
        ZeroMemory(&it, sizeof(it));
        it.mask = LVIF_TEXT;
        it.iItem = i;
        it.pszText = comps[i].name;
        SendMessageA(comp_list, LVM_INSERTITEMA, 0, (LPARAM)&it);
        it.stateMask = LVIS_STATEIMAGEMASK;
        it.state = (UINT)(*comps[i].flag ? 2 : 1) << 12;
        SendMessageA(comp_list, LVM_SETITEMSTATE, i, (LPARAM)&it);
    }
    it.stateMask = LVIS_SELECTED | LVIS_FOCUSED;
    it.state = LVIS_SELECTED | LVIS_FOCUSED;
    SendMessageA(comp_list, LVM_SETITEMSTATE, 0, (LPARAM)&it);
    comps_filling = 0;
}

static void show_page(int p)
{
    read_comps();
    clear_page();
    comp_list = 0;
    page = p;
    EnableWindow(btn_back, p == PG_COMPONENTS);
    EnableWindow(btn_next, p != PG_STATUS);
    EnableWindow(btn_cancel, p < PG_STATUS);
    SetWindowTextA(btn_next, p == PG_DONE ? "Finish" : p == PG_COMPONENTS ? "Install" : "Next >");
    switch (p) {
    case PG_WELCOME: {
        char v[160];
        if (!prev_version[0])
            lstrcpyA(v, "This installs version " VERSION ".");
        else if (!lstrcmpA(prev_version, VERSION))
            lstrcpyA(v, "Version " VERSION " is installed. Setup adds what is missing.");
        else
            wsprintfA(v, "Version %s is installed. Setup updates it to version " VERSION ".", prev_version);
        heading("Welcome");
        add("STATIC", v, SS_LEFT, PX, 150, PW, 18, 0);
        {   /* the computer Setup found: what it offers follows from it and its devices */
            char w[200];
            const struct machine *mc = machine_of(&scan);
            if (mc->id == MACHINE_OTHER)
                lstrcpyA(w, "Setup installs the drivers and programs this computer's devices need under Windows 98.");
            else
                wsprintfA(w, "This is a %s. Setup installs the drivers and programs it needs under Windows 98.",
                          mc->name);
            add("STATIC", w, SS_LEFT, PX, 46, PW, 40, 0);
        }
        add("STATIC", "Close other programs, then click Next.", SS_LEFT, PX, 96, PW, 48, 0);
        if (prev_version[0] || have_records()) {
            add("STATIC", "To take it off this computer instead:", SS_LEFT, PX, 190, 200, 18, 0);
            add("BUTTON", "&Remove...", BS_PUSHBUTTON | WS_TABSTOP, PX + 204, 185, 80, 24, IDC_REMOVE);
        }
        break;
    }

    case PG_COMPONENTS:
        heading("Select Components");
        add("STATIC", "Untick anything you do not want, then click Install.", SS_LEFT, PX, 32, PW, 16, 0);
        build_comps();
        comp_list = add(WC_LISTVIEWA, "", WS_TABSTOP | LVS_REPORT | LVS_NOCOLUMNHEADER | LVS_SINGLESEL |
                        LVS_SHOWSELALWAYS, PX, 52, PW, 138, IDC_COMPS);
        fill_comps();
        add("BUTTON", "Description", BS_GROUPBOX, PX, 194, PW, 72, 0);
        comp_desc = add("EDIT", "", ES_MULTILINE | ES_READONLY | WS_VSCROLL, PX + 8, 210, PW - 16, 48, 0);
        show_comp_info();
        break;

    case PG_STATUS:
        heading("Setup Status");
        add("STATIC", "Installing. This takes a moment.", SS_LEFT, PX, 46, PW, 32, 0);
        prog_step = add("STATIC", "", SS_LEFT, PX, 100, PW, 18, 0);
        prog_file = add("STATIC", "", SS_LEFT | SS_PATHELLIPSIS, PX, 120, PW, 18, 0);
        prog_bar = add(PROGRESS_CLASSA, "", 0, PX, 146, PW, 18, 0);
        SendMessageA(prog_bar, PBM_SETRANGE, 0, MAKELPARAM(0, 1000));
        UpdateWindow(wiz);
        run_install();
        prog_bar = prog_file = prog_step = 0;
        show_page(PG_DONE);
        return;

    case PG_DONE:
        heading("Setup Complete");
        add("STATIC", need_reboot ? "Setup has finished. Restart Windows to complete it."
                                  : "Setup has finished.", SS_LEFT, PX, 46, PW, 18, 0);
        if (report[0]) {            /* only what went wrong or is left to do */
            add("STATIC", "These need your attention:", SS_LEFT, PX, 72, PW, 16, 0);
            add("EDIT", report, ES_MULTILINE | ES_READONLY | WS_VSCROLL, PX, 90, PW, 90, 0);
        }
        if (need_reboot) {
            add("BUTTON", "Restart now", BS_AUTORADIOBUTTON | WS_GROUP | WS_TABSTOP, PX, 196, PW, 18, IDC_REBOOT);
            add("BUTTON", "Restart later", BS_AUTORADIOBUTTON, PX, 216, PW, 18, IDC_LATER);
            CheckDlgButton(wiz, IDC_REBOOT, BST_CHECKED);
        }
        break;
    }
}

static void on_next(void)
{
    if (page == PG_DONE) {
        if (need_reboot && checked(IDC_REBOOT))
            ExitWindowsEx(EWX_REBOOT, 0);
        finished = 1;
        DestroyWindow(wiz);
        return;
    }
    show_page(page + 1);
}

static LRESULT CALLBACK wiz_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_COMMAND:
        switch (LOWORD(w)) {
        case IDC_NEXT: on_next(); break;
        case IDC_BACK:
            if (page == PG_COMPONENTS)
                show_page(page - 1);
            break;
        case IDC_CANCEL:
            if (page < PG_STATUS && confirm_exit())
                DestroyWindow(h);
            break;
        case IDC_REMOVE:            /* the same uninstall as Add/Remove Programs */
            if (page == PG_WELCOME && do_uninstall(h)) {
                finished = 1;
                DestroyWindow(h);
            }
            break;
        }
        return 0;
    case WM_NOTIFY:
        if (comp_list && !comps_filling && ((NMHDR *)l)->idFrom == IDC_COMPS &&
            ((NMHDR *)l)->code == LVN_ITEMCHANGED && (((NMLISTVIEW *)l)->uChanged & LVIF_STATE)) {
            read_comps();
            show_comp_info();
        }
        return 0;
    case WM_CLOSE:
        if (page == PG_DONE)
            on_next();
        else if (page < PG_STATUS && confirm_exit())
            DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(h, m, w, l);
}

/* ---- the backdrop: Windows 98 Setup's screen. A black band with the product
 * name at the top, a navy screen, a black band at the foot. */

#define BAND_TOP(h)  ((h) * 155 / 1000)
#define BAND_FOOT(h) ((h) * 890 / 1000)

static LRESULT CALLBACK backdrop_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_PAINT) {
        PAINTSTRUCT ps;
        RECT r, band;
        HDC dc = BeginPaint(h, &ps);
        HBRUSH navy = CreateSolidBrush(RGB(0, 0, 128));
        SIZE sz;
        int top, foot;
        GetClientRect(h, &r);
        top = BAND_TOP(r.bottom);
        foot = BAND_FOOT(r.bottom);
        band = r;
        band.bottom = top;
        FillRect(dc, &band, (HBRUSH)GetStockObject(BLACK_BRUSH));
        band.top = top;
        band.bottom = foot;
        FillRect(dc, &band, navy);
        band.top = foot;
        band.bottom = r.bottom;
        FillRect(dc, &band, (HBRUSH)GetStockObject(BLACK_BRUSH));
        DeleteObject(navy);
        DrawIcon(dc, 28, (top - 32) / 2, LoadIconA(hinst, MAKEINTRESOURCEA(RES_ICON)));
        SetBkMode(dc, TRANSPARENT);
        SelectObject(dc, font_title);
        SetTextColor(dc, RGB(255, 255, 255));
        GetTextExtentPoint32A(dc, APP_TITLE, lstrlenA(APP_TITLE), &sz);
        TextOutA(dc, 76, (top - sz.cy) / 2, APP_TITLE, lstrlenA(APP_TITLE));
        EndPaint(h, &ps);
        return 0;
    }
    if (m == WM_ERASEBKGND)
        return 1;
    return DefWindowProcA(h, m, w, l);
}

/* centred on the navy screen between the bands (or the whole screen when it
 * does not fit there) */
static int wiz_y(int sh, int h)
{
    int top = BAND_TOP(sh), room = BAND_FOOT(sh) - top;
    return h <= room ? top + (room - h) / 2 : (sh - h) / 2 > 0 ? (sh - h) / 2 : 0;
}

static void wizard(int show)
{
    WNDCLASSEXA wc;
    INITCOMMONCONTROLSEX icc;
    MSG msg;
    RECT r;
    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN), i;

    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_PROGRESS_CLASS | ICC_LISTVIEW_CLASSES;
    InitCommonControlsEx(&icc);
    CoInitialize(0);
    font = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    font_bold = CreateFontA(-12, 0, 0, 0, FW_BOLD, 0, 0, 0, ANSI_CHARSET, 0, 0, 0, 0, "MS Sans Serif");
    font_title = CreateFontA(-(sh * 55 / 1000), 0, 0, 0, FW_BOLD, 0, 0, 0, ANSI_CHARSET, 0, 0, 0, 0, "Arial");
    font_head = CreateFontA(-20, 0, 0, 0, FW_BOLD, 0, 0, 0, ANSI_CHARSET, 0, 0, 0, 0, "Arial");

    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.hInstance = hinst;
    wc.hCursor = LoadCursorA(0, (LPCSTR)IDC_ARROW);
    wc.hIcon = LoadIconA(hinst, MAKEINTRESOURCEA(RES_ICON));
    wc.lpfnWndProc = backdrop_proc;
    wc.lpszClassName = "Win98PcSetupBackdrop";
    RegisterClassExA(&wc);
    wc.lpfnWndProc = wiz_proc;
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = "Win98PcSetupWizard";
    RegisterClassExA(&wc);

    backdrop = CreateWindowExA(0, "Win98PcSetupBackdrop", APP_TITLE, WS_POPUP | WS_VISIBLE,
                               0, 0, sw, sh, 0, 0, hinst, 0);
    r.left = 0; r.top = 0; r.right = WIZ_W; r.bottom = WIZ_H;
    AdjustWindowRect(&r, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE);
    wiz = CreateWindowExA(WS_EX_DLGMODALFRAME, "Win98PcSetupWizard", APP_TITLE " Wizard", WS_POPUP | WS_CAPTION | WS_SYSMENU,
                          (sw - (r.right - r.left)) / 2, wiz_y(sh, r.bottom - r.top),
                          r.right - r.left, r.bottom - r.top, backdrop, 0, hinst, 0);


    /* fixed parts: the buttons */
    btn_back = CreateWindowExA(0, "BUTTON", "< Back", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                               WIZ_W - 268, WIZ_H - 34, 80, 24, wiz, (HMENU)IDC_BACK, hinst, 0);
    btn_next = CreateWindowExA(0, "BUTTON", "Next >", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                               WIZ_W - 188, WIZ_H - 34, 80, 24, wiz, (HMENU)IDC_NEXT, hinst, 0);
    btn_cancel = CreateWindowExA(0, "BUTTON", "Cancel", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                                 WIZ_W - 94, WIZ_H - 34, 80, 24, wiz, (HMENU)IDC_CANCEL, hinst, 0);
    SendMessageA(btn_back, WM_SETFONT, (WPARAM)font, 0);
    SendMessageA(btn_next, WM_SETFONT, (WPARAM)font, 0);
    SendMessageA(btn_cancel, WM_SETFONT, (WPARAM)font, 0);

    /* defaults: what is missing or not this version */
    default_folder(opt.dir);
    reg_get(HKEY_LOCAL_MACHINE, REG_APP, "Version", prev_version, sizeof(prev_version));
    detect_installed();
    opt.bt_drv = have_bt_radio() && inst.bt_drv != CS_DONE;
    for (i = 0; i < NAPPS; i++) {
        apps[i].state = app_state(&apps[i]);
        apps[i].want = !apps[i].name[0] || (app_offered(&apps[i]) && apps[i].state != CS_DONE);
    }

    show_page(PG_WELCOME);
    ShowWindow(wiz, show);
    SetForegroundWindow(wiz);
    while (GetMessageA(&msg, 0, 0, 0) > 0) {
        if (!IsDialogMessageA(wiz, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
    }
    DestroyWindow(backdrop);
    CoUninitialize();
}


int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmdline, int show)
{
    const char *c = GetCommandLineA();
    (void)prev; (void)cmdline;
    hinst = inst;
    {
        int k;
        GetModuleFileNameA(0, src_root, MAX_PATH);
        for (k = lstrlenA(src_root); k > 0 && src_root[k - 1] != '\\'; k--)
            ;
        src_root[k > 0 ? k - 1 : 0] = 0;
    }
    for (; *c; c++) {
        if (*c == '/' && (c[1] | 32) == 'u' && (c[2] | 32) == 'n')
            return do_uninstall(0) ? 0 : 1;
    }
    if (src_missing()) {
        char t[400];
        wsprintfA(t, "Setup cannot find %s.\r\n\r\nKeep SETUP.EXE together with the Programs and Drivers "
                     "folders and README.TXT it came with, and run it from there.", src_missing());
        MessageBoxA(0, t, APP_TITLE, MB_ICONERROR);
        return 1;
    }
    if (GetSystemMetrics(SM_CLEANBOOT)) {   /* Safe Mode starts few devices: nothing can be judged */
        MessageBoxA(0, "Windows is in Safe Mode. Start Windows normally, then run Setup again.", APP_TITLE,
                    MB_ICONINFORMATION);
        return 1;
    }
    /* like Device Manager's Refresh, so devices someone removed are found
     * again; the driver files go on disk first, so a reader Windows installs
     * right now gets the current, boot-safe driver */
    {
        HCURSOR old = SetCursor(LoadCursorA(0, (LPCSTR)IDC_WAIT));
        char dir[MAX_PATH];
        static const struct { int res; const char *name; } mpd[] = {
            { RES_RICOHSD_MPD, "RICOHSD.MPD" }, { RES_RICOHMS_MPD, "RICOHMS.MPD" } };
        int k;
        GetSystemDirectoryA(dir, MAX_PATH);
        path_join(dir, dir, "IOSUBSYS");
        for (k = 0; k < 2; k++)             /* in use (loaded): swapped in at the next start */
            if (install_file(mpd[k].res, dir, mpd[k].name, "card reader driver") == IF_AT_RESTART)
                drivers_at_restart = 1;
        GetWindowsDirectoryA(dir, MAX_PATH);        /* the camera driver, if it is installed already: */
        path_join(dir, dir, "SYSTEM32\\DRIVERS");   /* WDM drivers live in SYSTEM32\DRIVERS, not SYSTEM */
        {
            char cur[MAX_PATH];
            path_join(cur, dir, "W98CAM.SYS");
            if (GetFileAttributesA(cur) != 0xFFFFFFFFu &&
                install_file(RES_W98CAM_SYS, dir, "W98CAM.SYS", "camera driver") == IF_AT_RESTART)
                drivers_at_restart = 1;
        }
        fixes_refresh_files();
        if (scan_refresh_hardware())
            Sleep(4000);                    /* let Windows add what it found */
        SetCursor(old);
    }
    scan_devices(&scan);
    {   /* our drivers that are in use and have no record yet get one */
        char v[32];
        if (!reg_get(HKEY_LOCAL_MACHINE, REG_APP, "Version", v, sizeof(v)))
            lstrcpyA(v, "pre-1.0");   /* from before Setup kept records: never this version */
        drivers_adopt(&scan, v);
    }
    nfixes = plan_fixes(&scan, fixes, FIX_MAX);
    wizard(show);
    return 0;
}

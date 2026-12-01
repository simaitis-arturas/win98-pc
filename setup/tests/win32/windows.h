/* windows.h - not Windows': the part of the Win32 API that drvinst.c uses,
 * for the host test (test_drvinst.c). The registry and the files are kept in
 * memory by fakewin.c, which says how far they behave like Windows 98's. */
#ifndef FAKE_WINDOWS_H
#define FAKE_WINDOWS_H
#include <string.h>

typedef unsigned char BYTE;
typedef unsigned int DWORD;
typedef unsigned int UINT;
typedef int BOOL;
typedef long LONG;
typedef void *HANDLE;
typedef void *HGLOBAL;
typedef void *HWND;
typedef struct fake_key *HKEY;
typedef const char *LPCSTR;

#define FALSE 0
#define TRUE 1
#define MAX_PATH 260
#define ERROR_SUCCESS 0L
#define ERROR_FILE_NOT_FOUND 2L
#define ERROR_NO_MORE_ITEMS 259L
#define ERROR_MORE_DATA 234L
#define HKEY_LOCAL_MACHINE ((HKEY)1)
#define KEY_READ 1
#define KEY_SET_VALUE 2
#define KEY_ALL_ACCESS 3
#define REG_SZ 1
#define REG_BINARY 3
#define INVALID_HANDLE_VALUE ((HANDLE)(long)-1)
#define GENERIC_READ 0x80000000u
#define GENERIC_WRITE 0x40000000u
#define FILE_SHARE_READ 1
#define CREATE_ALWAYS 2
#define OPEN_EXISTING 3
#define FILE_ATTRIBUTE_READONLY 0x01
#define FILE_ATTRIBUTE_DIRECTORY 0x10
#define FILE_ATTRIBUTE_NORMAL 0x80
#define GMEM_FIXED 0
#define QS_ALLINPUT 0xFF
#define PM_REMOVE 1
#define WAIT_OBJECT_0 0

typedef struct {
    DWORD dwFileAttributes;
    char cFileName[MAX_PATH];
} WIN32_FIND_DATAA;
typedef struct { DWORD cb; } STARTUPINFOA;
typedef struct { HANDLE hProcess, hThread; } PROCESS_INFORMATION;
typedef struct { int message; } MSG;

LONG RegOpenKeyExA(HKEY root, const char *path, DWORD opt, DWORD access, HKEY *out);
LONG RegCreateKeyA(HKEY root, const char *path, HKEY *out);
LONG RegCloseKey(HKEY k);
LONG RegEnumKeyA(HKEY k, DWORD index, char *name, DWORD size);
LONG RegEnumValueA(HKEY k, DWORD index, char *name, DWORD *len, DWORD *res, DWORD *type, BYTE *data, DWORD *size);
LONG RegQueryValueExA(HKEY k, const char *name, DWORD *res, DWORD *type, BYTE *data, DWORD *size);
LONG RegSetValueExA(HKEY k, const char *name, DWORD res, DWORD type, const BYTE *data, DWORD size);
LONG RegDeleteKeyA(HKEY root, const char *path);
LONG RegDeleteValueA(HKEY k, const char *name);

UINT GetWindowsDirectoryA(char *out, UINT size);
UINT GetSystemDirectoryA(char *out, UINT size);
HANDLE CreateFileA(const char *path, DWORD access, DWORD share, void *sec, DWORD how, DWORD attr, HANDLE tmpl);
BOOL ReadFile(HANDLE f, void *buf, DWORD size, DWORD *got, void *ov);
BOOL WriteFile(HANDLE f, const void *buf, DWORD size, DWORD *put, void *ov);
BOOL CloseHandle(HANDLE f);
DWORD GetFileSize(HANDLE f, DWORD *high);
BOOL DeleteFileA(const char *path);
DWORD GetFileAttributesA(const char *path);
BOOL SetFileAttributesA(const char *path, DWORD attr);
BOOL CreateDirectoryA(const char *path, void *sec);
HANDLE FindFirstFileA(const char *pattern, WIN32_FIND_DATAA *fd);
BOOL FindNextFileA(HANDLE h, WIN32_FIND_DATAA *fd);
BOOL FindClose(HANDLE h);

HGLOBAL GlobalAlloc(UINT flags, DWORD size);
HGLOBAL GlobalFree(HGLOBAL p);
DWORD GetTickCount(void);
BOOL CreateProcessA(const char *app, char *cmd, void *pa, void *ta, BOOL inherit, DWORD flags, void *env,
                    const char *dir, STARTUPINFOA *si, PROCESS_INFORMATION *pi);
DWORD MsgWaitForMultipleObjects(DWORD n, const HANDLE *h, BOOL all, DWORD ms, DWORD mask);
BOOL PeekMessageA(MSG *m, HWND w, UINT lo, UINT hi, UINT how);
BOOL TranslateMessage(const MSG *m);
LONG DispatchMessageA(const MSG *m);

char *lstrcpyA(char *d, const char *s);
char *lstrcpynA(char *d, const char *s, int n);     /* at most n - 1 characters and the 0 */
char *lstrcatA(char *d, const char *s);
int lstrlenA(const char *s);
int lstrcmpA(const char *a, const char *b);
int lstrcmpiA(const char *a, const char *b);
int wsprintfA(char *out, const char *fmt, ...);

#endif

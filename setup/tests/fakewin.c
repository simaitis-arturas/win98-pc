/* fakewin.c - a registry and a disk in memory behind the Win32 calls of
 * win32/windows.h, so drvinst.c can run on the host (test_drvinst.c).
 *
 * How far it is Windows 98: key, value and file names ignore case; keys and
 * values are enumerated by index in the order they were made, and deleting
 * one moves the later ones up; RegDeleteKey takes a key's subkeys with it (as
 * Windows 95 and 98 do, and NT does not); a key deleted while a handle to it
 * is open makes every later call on that handle fail (counted in
 * fake_stale_handle_uses, which a test wants to be 0); a file marked as in
 * use cannot be written or deleted. Folders exist as soon as they are named.
 * What it is not: Windows. It says nothing about what Windows does with the
 * registry and the files at the restart.
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>
#include <windows.h>
#include "fakewin.h"

/* ------------------------------------------------------------ strings */

char *lstrcpyA(char *d, const char *s) { return strcpy(d, s); }
char *lstrcatA(char *d, const char *s) { return strcat(d, s); }
int lstrlenA(const char *s) { return (int)strlen(s); }
int lstrcmpA(const char *a, const char *b) { return strcmp(a, b); }
int lstrcmpiA(const char *a, const char *b) { return strcasecmp(a, b); }

char *lstrcpynA(char *d, const char *s, int n)
{
    int i;
    if (n <= 0)
        return d;
    for (i = 0; i < n - 1 && s[i]; i++)
        d[i] = s[i];
    d[i] = 0;
    return d;
}

int wsprintfA(char *out, const char *fmt, ...)
{
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = vsnprintf(out, 1025, fmt, ap);      /* wsprintf writes at most 1024 characters */
    va_end(ap);
    return n;
}

/* ------------------------------------------------------------ the registry */

struct fake_val {
    char name[200];
    DWORD type, size;
    BYTE data[1100];
    struct fake_val *next;
};
struct fake_key {
    char name[260];
    struct fake_key *parent, *child, *next;
    struct fake_val *vals;
    int dead;
};
static struct fake_key root;
int fake_stale_handle_uses;
int fake_processes;

static struct fake_key *alive(HKEY k)
{
    if (k == HKEY_LOCAL_MACHINE)
        return &root;
    if (!k || k->dead) {
        fake_stale_handle_uses++;
        return 0;
    }
    return k;
}

static struct fake_key *child_of(struct fake_key *k, const char *name, int len)
{
    struct fake_key *c;
    for (c = k->child; c; c = c->next)
        if ((int)strlen(c->name) == len && !strncasecmp(c->name, name, (size_t)len))
            return c;
    return 0;
}

static struct fake_key *walk(struct fake_key *k, const char *path, int create)
{
    while (k && *path) {
        int len = (int)strcspn(path, "\\");
        struct fake_key *c;
        if (!len) {
            path++;
            continue;
        }
        c = child_of(k, path, len);
        if (!c && create) {
            struct fake_key **at = &k->child;
            c = calloc(1, sizeof(*c));
            memcpy(c->name, path, (size_t)len);
            c->parent = k;
            while (*at)
                at = &(*at)->next;
            *at = c;
        }
        k = c;
        path += len;
    }
    return k;
}

static void kill_key(struct fake_key *k)
{
    struct fake_key **at;
    while (k->child)
        kill_key(k->child);
    while (k->vals) {
        struct fake_val *v = k->vals;
        k->vals = v->next;
        free(v);
    }
    for (at = &k->parent->child; *at != k; at = &(*at)->next)
        ;
    *at = k->next;
    k->dead = 1;                /* never freed: a handle to it may still be open */
}

static struct fake_val *val_of(struct fake_key *k, const char *name)
{
    struct fake_val *v;
    for (v = k->vals; v; v = v->next)
        if (!strcasecmp(v->name, name))
            return v;
    return 0;
}

LONG RegOpenKeyExA(HKEY r, const char *path, DWORD opt, DWORD access, HKEY *out)
{
    struct fake_key *k = alive(r);
    (void)opt; (void)access;
    k = k ? walk(k, path ? path : "", 0) : 0;
    if (!k)
        return ERROR_FILE_NOT_FOUND;
    *out = k;
    return ERROR_SUCCESS;
}

LONG RegCreateKeyA(HKEY r, const char *path, HKEY *out)
{
    struct fake_key *k = alive(r);
    if (!k)
        return ERROR_FILE_NOT_FOUND;
    *out = walk(k, path, 1);
    return ERROR_SUCCESS;
}

LONG RegCloseKey(HKEY k)
{
    (void)k;                    /* closing a handle to a deleted key is fine */
    return ERROR_SUCCESS;
}

LONG RegEnumKeyA(HKEY h, DWORD index, char *name, DWORD size)
{
    struct fake_key *k = alive(h), *c;
    if (!k)
        return ERROR_FILE_NOT_FOUND;
    for (c = k->child; c && index; c = c->next)
        index--;
    if (!c)
        return ERROR_NO_MORE_ITEMS;
    if (strlen(c->name) >= size)
        return ERROR_MORE_DATA;
    strcpy(name, c->name);
    return ERROR_SUCCESS;
}

LONG RegEnumValueA(HKEY h, DWORD index, char *name, DWORD *len, DWORD *res, DWORD *type, BYTE *data, DWORD *size)
{
    struct fake_key *k = alive(h);
    struct fake_val *v;
    (void)res; (void)type; (void)data; (void)size;
    if (!k)
        return ERROR_FILE_NOT_FOUND;
    for (v = k->vals; v && index; v = v->next)
        index--;
    if (!v)
        return ERROR_NO_MORE_ITEMS;
    if (strlen(v->name) >= *len)
        return ERROR_MORE_DATA;
    strcpy(name, v->name);
    *len = (DWORD)strlen(v->name);
    return ERROR_SUCCESS;
}

LONG RegQueryValueExA(HKEY h, const char *name, DWORD *res, DWORD *type, BYTE *data, DWORD *size)
{
    struct fake_key *k = alive(h);
    struct fake_val *v = k ? val_of(k, name) : 0;
    (void)res;
    if (!v)
        return ERROR_FILE_NOT_FOUND;
    if (type)
        *type = v->type;
    if (data && size) {
        if (*size < v->size) {
            *size = v->size;
            return ERROR_MORE_DATA;
        }
        memcpy(data, v->data, v->size);
    }
    if (size)
        *size = v->size;
    return ERROR_SUCCESS;
}

LONG RegSetValueExA(HKEY h, const char *name, DWORD res, DWORD type, const BYTE *data, DWORD size)
{
    struct fake_key *k = alive(h);
    struct fake_val *v, **at;
    (void)res;
    if (!k || size > sizeof(v->data) || strlen(name) >= sizeof(v->name))
        return ERROR_FILE_NOT_FOUND;
    v = val_of(k, name);
    if (!v) {
        v = calloc(1, sizeof(*v));
        strcpy(v->name, name);
        for (at = &k->vals; *at; at = &(*at)->next)
            ;
        *at = v;
    }
    v->type = type;
    v->size = size;
    memcpy(v->data, data, size);
    return ERROR_SUCCESS;
}

LONG RegDeleteKeyA(HKEY r, const char *path)
{
    struct fake_key *k = alive(r);
    k = k ? walk(k, path, 0) : 0;
    if (!k || k == &root)
        return ERROR_FILE_NOT_FOUND;
    kill_key(k);
    return ERROR_SUCCESS;
}

LONG RegDeleteValueA(HKEY h, const char *name)
{
    struct fake_key *k = alive(h);
    struct fake_val **at, *v;
    if (!k)
        return ERROR_FILE_NOT_FOUND;
    for (at = &k->vals; *at; at = &(*at)->next)
        if (!strcasecmp((*at)->name, name)) {
            v = *at;
            *at = v->next;
            free(v);
            return ERROR_SUCCESS;
        }
    return ERROR_FILE_NOT_FOUND;
}

void fake_reg_key(const char *key) { walk(&root, key, 1); }
int fake_reg_has(const char *key) { return walk(&root, key, 0) != 0; }

void fake_reg_set(const char *key, const char *name, const char *value)
{
    RegSetValueExA(walk(&root, key, 1), name, 0, REG_SZ, (const BYTE *)value, (DWORD)strlen(value) + 1);
}

const char *fake_reg_get(const char *key, const char *name)
{
    struct fake_key *k = walk(&root, key, 0);
    struct fake_val *v = k ? val_of(k, name) : 0;
    return v && v->type == REG_SZ ? (const char *)v->data : "";
}

static int by_text(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

static void dump(struct fake_key *k, const char *path, char **lines, int *n, int max)
{
    struct fake_key *c;
    struct fake_val *v;
    char line[2048];
    if (*n < max)
        lines[(*n)++] = strdup(path);
    for (v = k->vals; v; v = v->next) {
        if (v->type == REG_SZ)
            snprintf(line, sizeof(line), "%s : %s = %s", path, v->name, (const char *)v->data);
        else
            snprintf(line, sizeof(line), "%s : %s = (%u bytes, first %02X)", path, v->name, v->size, v->data[0]);
        if (*n < max)
            lines[(*n)++] = strdup(line);
    }
    for (c = k->child; c; c = c->next) {
        snprintf(line, sizeof(line), "%s\\%s", path, c->name);
        dump(c, line, lines, n, max);
    }
}

void fake_reg_dump(const char *key, char *out, unsigned max)
{
    static char *lines[4000];
    struct fake_key *k = walk(&root, key, 0);
    int n = 0, i;
    unsigned o = 0;
    out[0] = 0;
    if (!k)
        return;
    dump(k, key, lines, &n, 4000);
    qsort(lines, (size_t)n, sizeof(lines[0]), by_text);
    for (i = 0; i < n; i++) {
        if (o + strlen(lines[i]) + 2 < max)
            o += (unsigned)sprintf(out + o, "%s\n", lines[i]);
        free(lines[i]);
    }
}

/* ------------------------------------------------------------ the files */

struct fake_file {
    char path[MAX_PATH];
    char *data;
    unsigned size;
    DWORD attr;
    int locked, there;
};
#define FILES 200
static struct fake_file files[FILES];

struct fake_handle {            /* an open file, or a search */
    struct fake_file *f;
    unsigned pos;
    int writing, search;
    char dir[MAX_PATH], pattern[MAX_PATH];
};

static struct fake_file *file_of(const char *path, int create)
{
    int i, free_one = -1;
    for (i = 0; i < FILES; i++) {
        if (files[i].there && !strcasecmp(files[i].path, path))
            return &files[i];
        if (!files[i].there && free_one < 0)
            free_one = i;
    }
    if (!create || free_one < 0 || strlen(path) >= MAX_PATH)
        return 0;
    memset(&files[free_one], 0, sizeof(files[0]));
    strcpy(files[free_one].path, path);
    files[free_one].there = 1;
    files[free_one].attr = FILE_ATTRIBUTE_NORMAL;
    return &files[free_one];
}

UINT GetWindowsDirectoryA(char *out, UINT size) { (void)size; strcpy(out, "C:\\WINDOWS"); return 10; }
UINT GetSystemDirectoryA(char *out, UINT size) { (void)size; strcpy(out, "C:\\WINDOWS\\SYSTEM"); return 17; }

HANDLE CreateFileA(const char *path, DWORD access, DWORD share, void *sec, DWORD how, DWORD attr, HANDLE tmpl)
{
    struct fake_file *f = file_of(path, 0);
    struct fake_handle *h;
    (void)share; (void)sec; (void)attr; (void)tmpl;
    if (access & GENERIC_WRITE) {
        if (how != CREATE_ALWAYS || (f && (f->locked || (f->attr & FILE_ATTRIBUTE_READONLY))))
            return INVALID_HANDLE_VALUE;
        if (!f && !(f = file_of(path, 1)))
            return INVALID_HANDLE_VALUE;
        free(f->data);
        f->data = 0;
        f->size = 0;
    } else if (!f)
        return INVALID_HANDLE_VALUE;
    h = calloc(1, sizeof(*h));
    h->f = f;
    h->writing = (access & GENERIC_WRITE) != 0;
    return h;
}

BOOL ReadFile(HANDLE hf, void *buf, DWORD size, DWORD *got, void *ov)
{
    struct fake_handle *h = hf;
    unsigned n = h->f->size - h->pos;
    (void)ov;
    if (n > size)
        n = size;
    if (n)
        memcpy(buf, h->f->data + h->pos, n);
    h->pos += n;
    *got = n;
    return TRUE;
}

BOOL WriteFile(HANDLE hf, const void *buf, DWORD size, DWORD *put, void *ov)
{
    struct fake_handle *h = hf;
    (void)ov;
    if (!h->writing)
        return FALSE;
    h->f->data = realloc(h->f->data, h->f->size + size + 1);
    memcpy(h->f->data + h->f->size, buf, size);
    h->f->size += size;
    h->f->data[h->f->size] = 0;
    *put = size;
    return TRUE;
}

BOOL CloseHandle(HANDLE h)
{
    if (h && h != INVALID_HANDLE_VALUE && h != (HANDLE)&fake_processes)
        free(h);
    return TRUE;
}

DWORD GetFileSize(HANDLE hf, DWORD *high)
{
    (void)high;
    return ((struct fake_handle *)hf)->f->size;
}

BOOL DeleteFileA(const char *path)
{
    struct fake_file *f = file_of(path, 0);
    if (!f || f->locked || (f->attr & FILE_ATTRIBUTE_READONLY))
        return FALSE;
    free(f->data);
    f->data = 0;
    f->there = 0;
    return TRUE;
}

static int is_dir(const char *path)
{
    size_t n = strlen(path);
    int i;
    for (i = 0; i < FILES; i++)
        if (files[i].there && !strncasecmp(files[i].path, path, n) && files[i].path[n] == '\\')
            return 1;
    return 0;
}

DWORD GetFileAttributesA(const char *path)
{
    struct fake_file *f = file_of(path, 0);
    return f ? f->attr : is_dir(path) ? FILE_ATTRIBUTE_DIRECTORY : 0xFFFFFFFFu;
}

BOOL SetFileAttributesA(const char *path, DWORD attr)
{
    struct fake_file *f = file_of(path, 0);
    if (!f)
        return FALSE;
    f->attr = attr;
    return TRUE;
}

BOOL CreateDirectoryA(const char *path, void *sec) { (void)path; (void)sec; return TRUE; }

/* "*" and "?" as the file system matches them, whatever the case */
static int match(const char *pat, const char *s)
{
    for (; *pat; pat++, s++) {
        if (*pat == '*') {
            for (;; s++) {
                if (match(pat + 1, s))
                    return 1;
                if (!*s)
                    return 0;
            }
        }
        if (!*s || (*pat != '?' && (*pat | 32) != (*s | 32) && *pat != *s))
            return 0;
    }
    return !*s;
}

BOOL FindNextFileA(HANDLE hf, WIN32_FIND_DATAA *fd)
{
    struct fake_handle *h = hf;
    size_t n = strlen(h->dir);
    for (; h->search < FILES; h->search++) {
        struct fake_file *f = &files[h->search];
        if (!f->there || strncasecmp(f->path, h->dir, n) || strchr(f->path + n, '\\') ||
            !match(h->pattern, f->path + n))
            continue;
        strcpy(fd->cFileName, f->path + n);
        fd->dwFileAttributes = f->attr;
        h->search++;
        return TRUE;
    }
    return FALSE;
}

HANDLE FindFirstFileA(const char *pattern, WIN32_FIND_DATAA *fd)
{
    struct fake_handle *h = calloc(1, sizeof(*h));
    const char *name = strrchr(pattern, '\\');
    name = name ? name + 1 : pattern;
    memcpy(h->dir, pattern, (size_t)(name - pattern));
    strcpy(h->pattern, name);
    if (!FindNextFileA(h, fd)) {
        free(h);
        return INVALID_HANDLE_VALUE;
    }
    return h;
}

BOOL FindClose(HANDLE h)
{
    free(h);
    return TRUE;
}

void fake_file_put(const char *path, const char *data, unsigned size)
{
    struct fake_file *f = file_of(path, 1);
    if (!f) {
        fprintf(stderr, "fakewin: no room for %s\n", path);
        exit(2);
    }
    free(f->data);
    f->data = malloc(size + 1);
    memcpy(f->data, data, size);
    f->data[size] = 0;
    f->size = size;
}

int fake_file_has(const char *path) { return file_of(path, 0) != 0; }

const char *fake_file_text(const char *path, unsigned *size)
{
    struct fake_file *f = file_of(path, 0);
    if (f && size)
        *size = f->size;
    return f ? f->data : 0;
}

void fake_file_lock(const char *path, int locked)
{
    struct fake_file *f = file_of(path, 0);
    if (f)
        f->locked = locked;
}

int fake_file_count(const char *dir)
{
    size_t n = strlen(dir);
    int i, c = 0;
    for (i = 0; i < FILES; i++)
        c += files[i].there && !strncasecmp(files[i].path, dir, n) && files[i].path[n] == '\\' &&
             !strchr(files[i].path + n + 1, '\\');
    return c;
}

void fake_reset(void)
{
    int i;
    while (root.child)
        kill_key(root.child);
    for (i = 0; i < FILES; i++) {
        free(files[i].data);
        memset(&files[i], 0, sizeof(files[0]));
    }
    fake_stale_handle_uses = 0;
    fake_processes = 0;
}

/* ------------------------------------------------------------ the rest */

HGLOBAL GlobalAlloc(UINT flags, DWORD size) { (void)flags; return malloc(size); }
HGLOBAL GlobalFree(HGLOBAL p) { free(p); return 0; }
DWORD GetTickCount(void) { return 0; }

/* Windows' own installer run on an INF section: counted, nothing is done */
BOOL CreateProcessA(const char *app, char *cmd, void *pa, void *ta, BOOL inherit, DWORD flags, void *env,
                    const char *dir, STARTUPINFOA *si, PROCESS_INFORMATION *pi)
{
    (void)app; (void)cmd; (void)pa; (void)ta; (void)inherit; (void)flags; (void)env; (void)dir; (void)si;
    fake_processes++;
    pi->hProcess = pi->hThread = (HANDLE)&fake_processes;
    return TRUE;
}

DWORD MsgWaitForMultipleObjects(DWORD n, const HANDLE *h, BOOL all, DWORD ms, DWORD mask)
{
    (void)n; (void)h; (void)all; (void)ms; (void)mask;
    return WAIT_OBJECT_0;       /* the process has ended */
}

BOOL PeekMessageA(MSG *m, HWND w, UINT lo, UINT hi, UINT how) { (void)m; (void)w; (void)lo; (void)hi; (void)how; return FALSE; }
BOOL TranslateMessage(const MSG *m) { (void)m; return FALSE; }
LONG DispatchMessageA(const MSG *m) { (void)m; return 0; }

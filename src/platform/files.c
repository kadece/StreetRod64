/* files.c - DOS file names to host files.
 *
 * The game folder holds the original files and is never written. Anything
 * the game writes goes to the save folder; reads look there first, so a
 * saved file shadows the original of the same name. Names are matched
 * case-insensitively, one path component at a time. */
#include "hw_internal.h"

#include <ctype.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#include <io.h>
#include <windows.h>
#define mkdir_one(p) _mkdir(p)
#else
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#define mkdir_one(p) mkdir((p), 0755)
#endif

#define PATHMAX 2048

void files_init(void) {}

static int file_exists(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fclose(f);
    return 1;
}

static void mkdirs(const char *path)
{
    char tmp[PATHMAX];
    snprintf(tmp, sizeof tmp, "%s", path);
    for (char *p = tmp + 1; *p; p++)
        if (*p == '/' || *p == '\\') {
            char c = *p;
            *p = 0;
            mkdir_one(tmp);
            *p = c;
        }
    mkdir_one(tmp);
}

/* DOS name to a relative path with '/' separators: drop the drive letter
 * and leading separators, collapse "." components. */
static void normalise(const char *dos, char *out, size_t n)
{
    const char *s = dos;
    if (s[0] && s[1] == ':') s += 2;
    while (*s == '\\' || *s == '/') s++;
    size_t o = 0;
    while (*s && o + 1 < n) {
        char c = *s++;
        if (c == '\\') c = '/';
        if (c == '/' && o > 0 && out[o - 1] == '/') continue;
        out[o++] = c;
    }
    out[o] = 0;
    /* strip trailing spaces and dots, which DOS ignores */
    while (o > 0 && (out[o - 1] == ' ')) out[--o] = 0;
}

/* Find "name" in dir ignoring case; writes the real name. */
static int find_ci(const char *dir, const char *name, char *real, size_t n)
{
#ifdef _WIN32
    /* NTFS is case-insensitive already. */
    snprintf(real, n, "%s", name);
    (void)dir;
    return 1;
#else
    DIR *d = opendir(dir[0] ? dir : ".");
    if (!d) return 0;
    struct dirent *e;
    int found = 0;
    while ((e = readdir(d)) != NULL) {
        if (strcasecmp(e->d_name, name) == 0) {
            snprintf(real, n, "%s", e->d_name);
            found = 1;
            if (strcmp(e->d_name, name) == 0) break; /* exact match wins */
        }
    }
    closedir(d);
    return found;
#endif
}

/* Resolve rel under base, matching each component case-insensitively.
 * Returns 1 and the full path if the file exists. If create_dirs, missing
 * components are kept as given (upper-case DOS names) for creation. */
static int resolve_in(const char *base, const char *rel, char *out, size_t n, int for_write)
{
    char cur[PATHMAX];
    snprintf(cur, sizeof cur, "%s", base);
    const char *p = rel;
    int exists = 1;
    while (*p) {
        const char *slash = strchr(p, '/');
        size_t len = slash ? (size_t)(slash - p) : strlen(p);
        char comp[256], real[256];
        if (len >= sizeof comp) len = sizeof comp - 1;
        memcpy(comp, p, len);
        comp[len] = 0;
        p += len;
        if (*p == '/') p++;
        if (strcmp(comp, ".") == 0 || comp[0] == 0) continue;
        if (exists && find_ci(cur, comp, real, sizeof real)) {
            /* found */
        } else {
            exists = 0;
            /* New files get the upper-case name DOS would have given. */
            for (size_t i = 0; i <= len; i++) real[i] = (char)toupper((unsigned char)comp[i]);
            if (!for_write) return 0;
        }
        size_t cl = strlen(cur);
        snprintf(cur + cl, sizeof cur - cl, "%s%s", cl && cur[cl - 1] != '/' ? "/" : "", real);
    }
    snprintf(out, n, "%s", cur);
    return exists && file_exists(cur);
}

static const char *basename_of(const char *rel)
{
    const char *b = strrchr(rel, '/');
    return b ? b + 1 : rel;
}

const char *hw_resolve_path(const char *dos_name)
{
    static char out[PATHMAX];
    char rel[PATHMAX];
    normalise(dos_name, rel, sizeof rel);
    if (!rel[0]) return NULL;
    if (resolve_in(g_cfg.save_dir, rel, out, sizeof out, 0)) return out;
    if (resolve_in(g_cfg.game_dir, rel, out, sizeof out, 0)) return out;
    /* An absolute DOS path from the original install ("C:\SR\CAR"): try
     * the bare file name. */
    const char *b = basename_of(rel);
    if (b != rel) {
        if (resolve_in(g_cfg.save_dir, b, out, sizeof out, 0)) return out;
        if (resolve_in(g_cfg.game_dir, b, out, sizeof out, 0)) return out;
    }
    return NULL;
}

static int copy_file(const char *from, const char *to)
{
    FILE *a = fopen(from, "rb");
    if (!a) return -1;
    FILE *b = fopen(to, "wb");
    if (!b) { fclose(a); return -1; }
    char buf[16384];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, a)) > 0) fwrite(buf, 1, n, b);
    fclose(a);
    return fclose(b);
}

FILE *hw_fopen(const char *dos_name, const char *mode)
{
    char m[8];
    size_t mi = 0;
    int write = 0;
    for (const char *c = mode; *c && mi < 5; c++) {
        if (*c == 'b' || *c == 't') continue;
        if (*c == 'w' || *c == 'a' || *c == '+') write = 1;
        m[mi++] = *c;
    }
    m[mi++] = 'b';
    m[mi] = 0;

    if (!write) {
        const char *p = hw_resolve_path(dos_name);
        if (!p) { errno = ENOENT; return NULL; }
        return fopen(p, m);
    }

    char rel[PATHMAX], dst[PATHMAX];
    normalise(dos_name, rel, sizeof rel);
    if (!rel[0]) { errno = ENOENT; return NULL; }
    /* Saves keep their directory structure under the save folder, but an
     * absolute DOS path is reduced to its file name. */
    const char *target = (dos_name[0] && dos_name[1] == ':') || dos_name[0] == '\\' || dos_name[0] == '/'
                             ? basename_of(rel) : rel;
    int exists = resolve_in(g_cfg.save_dir, target, dst, sizeof dst, 1);
    if (!exists) {
        char dir[PATHMAX];
        snprintf(dir, sizeof dir, "%s", dst);
        char *s = strrchr(dir, '/');
#ifdef _WIN32
        char *s2 = strrchr(dir, '\\');
        if (s2 > s) s = s2;
#endif
        if (s) { *s = 0; mkdirs(dir); }
        /* Update modes need the current contents: copy the original. */
        if (m[0] == 'a' || (m[0] == 'r' && m[1] == '+')) {
            const char *orig = hw_resolve_path(dos_name);
            if (orig) copy_file(orig, dst);
            else if (m[0] == 'r') { errno = ENOENT; return NULL; }
        }
    }
    return fopen(dst, m);
}

int hw_remove(const char *dos_name)
{
    char rel[PATHMAX], p[PATHMAX];
    normalise(dos_name, rel, sizeof rel);
    if (resolve_in(g_cfg.save_dir, rel, p, sizeof p, 0) ||
        resolve_in(g_cfg.save_dir, basename_of(rel), p, sizeof p, 0))
        return remove(p);
    /* Files in the game folder are never deleted. */
    errno = hw_resolve_path(dos_name) ? EACCES : ENOENT;
    return -1;
}

const char *hw_game_dir(void) { return g_cfg.game_dir; }

static int is_absolute(const char *p)
{
    return p[0] == '/' || p[0] == '\\' || (p[0] && p[1] == ':');
}

void hw_set_game_dir(const char *host_dir)
{
    char tmp[sizeof g_cfg.game_dir];
    if (is_absolute(host_dir)) snprintf(tmp, sizeof tmp, "%s", host_dir);
    else {
        size_t n = strlen(g_cfg.game_dir);
        int sep = n && (g_cfg.game_dir[n - 1] == '/' || g_cfg.game_dir[n - 1] == '\\');
        snprintf(tmp, sizeof tmp, "%s%s%s", g_cfg.game_dir, sep ? "" : "/", host_dir);
    }
    memcpy(g_cfg.game_dir, tmp, sizeof tmp);
}

void hw_set_save_subdir(const char *name)
{
    char tmp[sizeof g_cfg.save_dir];
    snprintf(tmp, sizeof tmp, "%s/%s", g_cfg.save_dir, name);
    memcpy(g_cfg.save_dir, tmp, sizeof tmp);
    mkdirs(g_cfg.save_dir);
}

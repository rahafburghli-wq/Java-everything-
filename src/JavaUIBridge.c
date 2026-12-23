// Java UI Bridge — Android ARM64 preload helper.
// Installs the bundled VDX resource pack into this LeviLauncher instance,
// enables it globally, then loads the bundled ForceCloseOreUI native hook.
typedef unsigned long size_t;
typedef long ssize_t;
typedef long off_t;
typedef unsigned int mode_t;
typedef struct __dirstream DIR;

struct dirent {
    unsigned long long d_ino;
    long long d_off;
    unsigned short d_reclen;
    unsigned char d_type;
    char d_name[256];
};

typedef struct {
    const char* dli_fname;
    void* dli_fbase;
    const char* dli_sname;
    void* dli_saddr;
} Dl_info;

extern int open(const char*, int, ...);
extern ssize_t read(int, void*, size_t);
extern ssize_t write(int, const void*, size_t);
extern int close(int);
extern int mkdir(const char*, mode_t);
extern int rmdir(const char*);
extern int unlink(const char*);
extern int rename(const char*, const char*);
extern int chmod(const char*, mode_t);
extern int access(const char*, int);
extern DIR* opendir(const char*);
extern struct dirent* readdir(DIR*);
extern int closedir(DIR*);
extern size_t strlen(const char*);
extern int strcmp(const char*, const char*);
extern char* strchr(const char*, int);
extern char* strrchr(const char*, int);
extern char* strstr(const char*, const char*);
extern void* memmove(void*, const void*, size_t);
extern int snprintf(char*, size_t, const char*, ...);
extern int dladdr(const void*, Dl_info*);
extern void* dlopen(const char*, int);
extern char* dlerror(void);
extern int __android_log_write(int, const char*, const char*);

#define O_RDONLY 0
#define O_WRONLY 1
#define O_CREAT 64
#define O_TRUNC 512
#define R_OK 4
#define RTLD_NOW 2
#define RTLD_GLOBAL 0x100
#define LOG_INFO 4
#define LOG_ERROR 6
#define PATH_CAP 4096
#define TEXT_CAP (1024 * 1024)

static const char kTag[] = "JavaUIBridge";
static const char kPackFolder[] = "VDX-DesktopUI";
static const char kPackUuid[] = "da38509f-def0-4d53-a6a1-a1d903479560";
static const char kPackVersion[] = "[3, 3, 0]";
static char g_text[TEXT_CAP];

static void log_info(const char* message) {
    __android_log_write(LOG_INFO, kTag, message);
}
static void log_error(const char* message) {
    __android_log_write(LOG_ERROR, kTag, message);
}
static void make_path(char out[PATH_CAP], const char* a, const char* b) {
    const size_t alen = strlen(a);
    snprintf(out, PATH_CAP, "%s%s%s", a, (alen && a[alen - 1] == '/') ? "" : "/", b);
}
static int parent_path(const char* path, char out[PATH_CAP]) {
    size_t n = strlen(path);
    if (n >= PATH_CAP) return 0;
    while (n > 1 && path[n - 1] == '/') --n;
    while (n > 0 && path[n - 1] != '/') --n;
    if (n == 0) {
        out[0] = '.';
        out[1] = 0;
        return 1;
    }
    if (n == 1) {
        out[0] = '/';
        out[1] = 0;
        return 1;
    }
    --n;
    for (size_t i = 0; i < n; ++i) out[i] = path[i];
    out[n] = 0;
    return 1;
}
static int ensure_directory(const char* path) {
    char tmp[PATH_CAP];
    const size_t n = strlen(path);
    if (!n || n >= sizeof(tmp)) return 0;
    for (size_t i = 0; i <= n; ++i) tmp[i] = path[i];
    for (size_t i = 1; i < n; ++i) {
        if (tmp[i] != '/') continue;
        tmp[i] = 0;
        if (mkdir(tmp, 0755) != 0) {
            DIR* check = opendir(tmp);
            if (!check) { tmp[i] = '/'; return 0; }
            closedir(check);
        }
        tmp[i] = '/';
    }
    if (mkdir(tmp, 0755) != 0) {
        DIR* check = opendir(tmp);
        if (!check) return 0;
        closedir(check);
    }
    return 1;
}
static ssize_t read_text(const char* path, char* out, size_t cap) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    size_t used = 0;
    while (used + 1 < cap) {
        ssize_t n = read(fd, out + used, cap - used - 1);
        if (n < 0) { close(fd); return -1; }
        if (n == 0) break;
        used += (size_t)n;
    }
    close(fd);
    out[used] = 0;
    return (ssize_t)used;
}
static int write_all(int fd, const char* data, size_t len) {
    size_t off = 0;
    while (off < len) {
        ssize_t n = write(fd, data + off, len - off);
        if (n <= 0) return 0;
        off += (size_t)n;
    }
    return 1;
}
static int write_text_atomic(const char* path, const char* value, size_t len) {
    char parent[PATH_CAP], temp[PATH_CAP];
    if (!parent_path(path, parent) || !ensure_directory(parent)) return 0;
    if (snprintf(temp, sizeof(temp), "%s.jui-tmp", path) < 0) return 0;
    int fd = open(temp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return 0;
    int ok = write_all(fd, value, len);
    if (close(fd) != 0) ok = 0;
    if (!ok || rename(temp, path) != 0) {
        unlink(temp);
        return 0;
    }
    chmod(path, 0644);
    return 1;
}
static int copy_file(const char* from, const char* to) {
    char temp[PATH_CAP];
    if (snprintf(temp, sizeof(temp), "%s.jui-tmp", to) < 0) return 0;
    int in = open(from, O_RDONLY);
    if (in < 0) return 0;
    int out = open(temp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (out < 0) { close(in); return 0; }
    char buffer[65536];
    int ok = 1;
    for (;;) {
        ssize_t n = read(in, buffer, sizeof(buffer));
        if (n < 0) { ok = 0; break; }
        if (n == 0) break;
        if (!write_all(out, buffer, (size_t)n)) { ok = 0; break; }
    }
    if (close(in) != 0) ok = 0;
    if (close(out) != 0) ok = 0;
    if (!ok || rename(temp, to) != 0) {
        unlink(temp);
        return 0;
    }
    chmod(to, 0644);
    return 1;
}
static int copy_directory(const char* from, const char* to) {
    DIR* dir = opendir(from);
    if (!dir) return 0;
    if (!ensure_directory(to)) { closedir(dir); return 0; }
    int ok = 1;
    struct dirent* item;
    while ((item = readdir(dir)) != 0) {
        if (!strcmp(item->d_name, ".") || !strcmp(item->d_name, "..")) continue;
        char src[PATH_CAP], dst[PATH_CAP];
        make_path(src, from, item->d_name);
        make_path(dst, to, item->d_name);
        DIR* child = opendir(src);
        if (child) {
            closedir(child);
            if (!copy_directory(src, dst)) ok = 0;
        } else {
            char parent[PATH_CAP];
            if (!parent_path(dst, parent) || !ensure_directory(parent) || !copy_file(src, dst)) ok = 0;
        }
    }
    closedir(dir);
    return ok;
}
static int remove_directory(const char* path) {
    DIR* dir = opendir(path);
    if (!dir) return 0;
    int ok = 1;
    struct dirent* item;
    while ((item = readdir(dir)) != 0) {
        if (!strcmp(item->d_name, ".") || !strcmp(item->d_name, "..")) continue;
        char child[PATH_CAP];
        make_path(child, path, item->d_name);
        DIR* nested = opendir(child);
        if (nested) {
            closedir(nested);
            if (!remove_directory(child)) ok = 0;
        } else if (unlink(child) != 0) {
            ok = 0;
        }
    }
    closedir(dir);
    if (rmdir(path) != 0) ok = 0;
    return ok;
}
static int pack_is_current(const char* destination) {
    char path[PATH_CAP];
    make_path(path, destination, "manifest.json");
    if (read_text(path, g_text, sizeof(g_text)) < 0) return 0;
    return strstr(g_text, kPackUuid) != 0 && strstr(g_text, kPackVersion) != 0;
}
static int activate_global_pack(const char* games_root) {
    char path[PATH_CAP];
    make_path(path, games_root, "global_resource_packs.json");
    ssize_t len = read_text(path, g_text, sizeof(g_text));
    if (len < 0) {
        g_text[0] = '[';
        g_text[1] = ']';
        g_text[2] = 0;
        len = 2;
    }
    if (strstr(g_text, kPackUuid)) return 1;

    char* first = strchr(g_text, '[');
    char* last = strrchr(g_text, ']');
    if (!first || !last || last < first) return 0;
    char* p = first + 1;
    while (p < last && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')) ++p;
    const int empty = p == last;

    char entry[256];
    int entry_len = snprintf(entry, sizeof(entry),
        "{\"pack_id\":\"%s\",\"version\":%s,\"subpack_name\":\"normal\"}", kPackUuid, kPackVersion);
    if (entry_len <= 0 || (size_t)entry_len >= sizeof(entry)) return 0;
    char insertion[260];
    int n = snprintf(insertion, sizeof(insertion), empty ? "\n  %s\n" : "\n  %s,", entry);
    if (n <= 0 || (size_t)n >= sizeof(insertion)) return 0;
    const size_t insert_len = (size_t)n;
    if ((size_t)len + insert_len + 1 >= sizeof(g_text)) return 0;

    const size_t tail_len = (size_t)(len - (ssize_t)(first - g_text + 1));
    memmove(first + 1 + insert_len, first + 1, tail_len + 1);
    for (size_t i = 0; i < insert_len; ++i) first[1 + i] = insertion[i];
    return write_text_atomic(path, g_text, (size_t)len + insert_len);
}
static void install_resource_pack(const char* mod_dir) {
    char source[PATH_CAP], manifest[PATH_CAP], app_root[PATH_CAP];
    char games_root[PATH_CAP], resource_root[PATH_CAP], destination[PATH_CAP];
    make_path(source, mod_dir, kPackFolder);
    make_path(manifest, source, "manifest.json");
    if (access(manifest, R_OK) != 0) {
        log_error("Bundled VDX-DesktopUI/manifest.json is missing.");
        return;
    }
    if (!parent_path(mod_dir, app_root)) return; // .../mods
    char parent[PATH_CAP];
    if (!parent_path(app_root, parent)) return; // .../Android/data/<package>
    make_path(games_root, parent, "files/games/com.mojang");
    make_path(resource_root, games_root, "resource_packs");
    make_path(destination, resource_root, kPackFolder);

    if (!pack_is_current(destination)) {
        DIR* old = opendir(destination);
        if (old) {
            closedir(old);
            if (!remove_directory(destination)) {
                log_error("Could not replace the previous VDX resource pack.");
                return;
            }
        }
        if (!ensure_directory(resource_root) || !copy_directory(source, destination) ||
            access(manifest, R_OK) != 0) {
            log_error("Could not copy the bundled VDX resource pack.");
            return;
        }
        // Validate the copied manifest at its final location.
        make_path(manifest, destination, "manifest.json");
        if (access(manifest, R_OK) != 0) {
            log_error("VDX manifest missing after copy.");
            return;
        }
        log_info("Bundled VDX resource pack installed.");
    } else {
        log_info("Bundled VDX resource pack is already current.");
    }
    if (activate_global_pack(games_root)) {
        log_info("VDX resource pack enabled in global_resource_packs.json.");
    } else {
        log_error("VDX pack copied, but global activation failed.");
    }
}
static void load_force_close_oreui(const char* mod_dir) {
    char path[PATH_CAP];
    make_path(path, mod_dir, "libForceCloseOreUI.so");
    void* handle = dlopen(path, RTLD_NOW | RTLD_GLOBAL);
    if (!handle) {
        char message[512];
        const char* error = dlerror();
        snprintf(message, sizeof(message), "ForceCloseOreUI dlopen failed: %s",
                 error ? error : "unknown error");
        log_error(message);
        return;
    }
    log_info("ForceCloseOreUI native hook loaded.");
}
__attribute__((constructor))
static void JavaUIBridgeInit(void) {
    Dl_info info;
    if (!dladdr((const void*)&JavaUIBridgeInit, &info) || !info.dli_fname) {
        log_error("Cannot resolve JavaUIBridge library path.");
        return;
    }
    char mod_dir[PATH_CAP];
    if (!parent_path(info.dli_fname, mod_dir)) {
        log_error("Cannot resolve JavaUIBridge mod directory.");
        return;
    }
    install_resource_pack(mod_dir);
    load_force_close_oreui(mod_dir);
}

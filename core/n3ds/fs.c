/* Spark Play 3DS core: fs, the file system service.
 *
 * Games reach their files through archives: their own RomFS (archive 3, "SelfNCCH"),
 * their save data (4) and extra data (6, shared between games of a series). An open file
 * or directory is its own session with its own commands. Command layouts are from 3dbrew
 * ("Filesystem services", "FS:OpenFile", "File service", "Directory service").
 *
 * Save and extra data are kept in memory as a flat list of paths; the frontend writes
 * them out as one blob each, so nothing here touches the host's file system. */
#include "n3ds.h"
#include <stdlib.h>
#include <string.h>

#define ARCH_SELFNCCH 3
#define ARCH_SAVEDATA 4
#define ARCH_EXTSAVEDATA 6
#define ARCH_SHAREDEXT 7          /* shared extra data, there on every console from the start */
#define ARCH_SYSDATA 0x2345678A   /* the RomFS of a system data title */

#define R_FS_NOT_FOUND 0xC8804470u
#define R_FS_EXISTS 0xC82044BEu
#define R_FS_NOT_FORMATTED 0xC8A04554u
#define R_FS_EXTDATA_NOT_FOUND 0xC8A04478u
#define R_FS_BAD_PATH 0xE0E046BEu
#define R_FS_BAD_ARCHIVE 0xC8804465u
#define R_FS_DIR_NOT_EMPTY 0xC82044F0u
#define R_FS_TOO_MANY 0xC86044D2u

/* Session state (ses.data): word 0 says what the session is */
enum { SES_NONE, SES_ROM, SES_NODE, SES_DIR, SES_SYS };

/* Path types in requests */
enum { PATH_INVALID, PATH_EMPTY, PATH_BINARY, PATH_ASCII, PATH_UTF16 };

static void reply(u32 *cmd, u32 id, int normal, int translate, u32 rc) {
    cmd[0] = IPC_HDR(id, normal, translate);
    cmd[1] = rc;
}

/* ───────────── paths ───────────── */

/* Reads a path the game passed (type, size in bytes, where) into UTF-8 with a leading
 * '/', no trailing '/' and no empty parts. Binary paths are copied raw into bin. Returns
 * 0, or -1 if it isn't a usable path. */
static int read_path(n3ds *s, u32 type, u32 size, u32 va, char *out, u32 outlen, u8 *bin,
                     u32 *binlen) {
    u8 raw[512];
    if (size > sizeof raw) return -1;
    if (size && mem_copy_in(s, raw, va, size) != size) return -1;
    out[0] = 0;
    if (type == PATH_EMPTY) return 0;
    if (type == PATH_BINARY) {
        if (bin) memcpy(bin, raw, size);
        if (binlen) *binlen = size;
        return 0;
    }
    if (type != PATH_ASCII && type != PATH_UTF16) return -1;
    u32 o = 0, n = type == PATH_ASCII ? size : size / 2;
    for (u32 i = 0; i < n; i++) {
        u32 c = type == PATH_ASCII ? raw[i] : (u32)(raw[2 * i] | raw[2 * i + 1] << 8);
        if (!c) break;
        if (c == '\\') c = '/';
        if (c == '/' && (o == 0 || out[o - 1] == '/')) {
            if (o == 0) out[o++] = '/';
            continue;
        }
        if (o + 4 >= outlen) return -1;
        if (o == 0) out[o++] = '/';
        if (c < 0x80) {
            out[o++] = (char)c;
        } else if (c < 0x800) {
            out[o++] = (char)(0xC0 | c >> 6);
            out[o++] = (char)(0x80 | (c & 0x3F));
        } else {
            out[o++] = (char)(0xE0 | c >> 12);
            out[o++] = (char)(0x80 | (c >> 6 & 0x3F));
            out[o++] = (char)(0x80 | (c & 0x3F));
        }
    }
    if (o > 1 && out[o - 1] == '/') o--;
    if (o == 1) o = 0;   /* "/" is the root: "" */
    out[o] = 0;
    /* no "." or ".." parts: games never need them and they'd let a path leave a store */
    for (const char *p = out; *p; p++)
        if (p[0] == '/' && p[1] == '.' && (p[2] == 0 || p[2] == '/' ||
                                           (p[2] == '.' && (p[3] == 0 || p[3] == '/'))))
            return -1;
    return 0;
}

/* The parent directory of path ("" for the root's children) */
static void parent_of(const char *path, char *out) {
    const char *slash = strrchr(path, '/');
    size_t n = slash ? (size_t)(slash - path) : 0;
    memcpy(out, path, n);
    out[n] = 0;
}

/* ───────────── stores (save data, extra data) ───────────── */

static n3ds_fs_store *store_for(n3ds *s, u32 kind, u32 key, int create) {
    for (int i = 0; i < s->fs.nstores; i++)
        if (s->fs.stores[i].kind == kind && s->fs.stores[i].key == key) return &s->fs.stores[i];
    if (!create || s->fs.nstores >= 8) return NULL;
    n3ds_fs_store *st = &s->fs.stores[s->fs.nstores++];
    memset(st, 0, sizeof *st);
    st->kind = kind;
    st->key = key;
    return st;
}

static int store_index(n3ds *s, n3ds_fs_store *st) { return (int)(st - s->fs.stores); }

static int node_find(n3ds_fs_store *st, const char *path) {
    for (int i = 0; i < st->count; i++)
        if (st->nodes[i].path[0] && !strcmp(st->nodes[i].path, path)) return i;
    return -1;
}

/* A directory that exists: the root ("") or a directory node */
static int dir_exists(n3ds_fs_store *st, const char *path) {
    if (!path[0]) return 1;
    int i = node_find(st, path);
    return i >= 0 && st->nodes[i].is_dir;
}

static int node_add(n3ds_fs_store *st, const char *path, int is_dir) {
    int i;
    for (i = 0; i < st->count; i++)
        if (!st->nodes[i].path[0]) break;
    if (i == st->count) {
        if (st->count >= 4096) return -1;
        n3ds_fs_node *n = realloc(st->nodes, (size_t)(st->count + 1) * sizeof *n);
        if (!n) return -1;
        st->nodes = n;
        st->count++;
    }
    n3ds_fs_node *n = &st->nodes[i];
    memset(n, 0, sizeof *n);
    strcpy(n->path, path);
    n->is_dir = (u8)is_dir;
    st->dirty = 1;
    return i;
}

static void node_remove(n3ds_fs_store *st, int i) {
    free(st->nodes[i].data);
    memset(&st->nodes[i], 0, sizeof st->nodes[i]);
    st->dirty = 1;
}

static int node_resize(n3ds_fs_node *n, u64 size) {
    if (size > 0x40000000u) return -1;
    if (size > n->cap) {
        u32 cap = n->cap ? n->cap : 4096;
        while (cap < size) cap *= 2;
        u8 *d = realloc(n->data, cap);
        if (!d) return -1;
        memset(d + n->cap, 0, cap - n->cap);
        n->data = d;
        n->cap = cap;
    }
    if (size < n->size) memset(n->data + size, 0, n->size - size);
    n->size = (u32)size;
    return 0;
}

/* Is a direct child of dir (path "" = root) */
static int is_child(const char *dir, const char *path) {
    size_t n = strlen(dir);
    return !strncmp(path, dir, n) && path[n] == '/' && !strchr(path + n + 1, '/');
}

static void store_clear(n3ds_fs_store *st) {
    for (int i = 0; i < st->count; i++) free(st->nodes[i].data);
    free(st->nodes);
    st->nodes = NULL;
    st->count = 0;
    st->dirty = 1;
}

static void stores_free(n3ds *s) {
    for (int i = 0; i < s->fs.nstores; i++) store_clear(&s->fs.stores[i]);
    s->fs.nstores = 0;
}

void fs_free(n3ds *s) {
    stores_free(s);
    for (int i = 0; i < s->fs.nsys; i++) free(s->fs.sys[i].data);
    s->fs.nsys = 0;
}

/* ───────────── system data ───────────── */

static u32 le32_at(const u8 *b, u64 at) { u32 v; memcpy(&v, b + at, 4); return v; }

/* A title's RomFS, replacing one already there with the same id (so a user's own
 * dump takes the place of our stand-in at the same index, which states refer to) */
static int sys_put(n3ds *s, u64 title_id, u8 *data, u32 size) {
    int i = 0;
    while (i < s->fs.nsys && s->fs.sys[i].title_id != title_id) i++;
    if (i == (int)(sizeof s->fs.sys / sizeof s->fs.sys[0])) {
        free(data);
        return -1;
    }
    if (i == s->fs.nsys) s->fs.nsys++;
    else free(s->fs.sys[i].data);
    s->fs.sys[i].title_id = title_id;
    s->fs.sys[i].data = data;
    s->fs.sys[i].size = size;
    return 0;
}

/* System titles a console always has, as our own stand-ins until the frontend hands
 * over a dump: the Mii resources (Mario Maker won't start without them) */
int fs_init(n3ds *s) {
    u32 size;
    u8 *res = sysdata_mii_res(&size);
    return res ? sys_put(s, 0x0004009B00010202ull, res, size) : -1;
}

int n3ds_set_system_archive(n3ds *s, u64 title_id, const void *data, u32 size) {
    const u8 *b = data;
    u64 romfs = 0, romfs_size = size;
    if (!s || !b || size < 0x200) return -1;
    if (!memcmp(b + 0x100, "NCCH", 4)) {
        /* flags[7] bit 2: no crypto; offsets are in media units of 0x200 << flags[6] */
        if (!(b[0x18F] & 4) || b[0x18D] > 8) return -1;
        u64 unit = 0x200ull << b[0x18D];
        romfs = le32_at(b, 0x1B0) * unit;
        romfs_size = le32_at(b, 0x1B4) * unit;
        if (!romfs_size || romfs > size || romfs_size > size - romfs) return -1;
    }
    /* IVFC: the level 3 partition starts at the master hash's end, rounded to its block */
    if (romfs_size < 0x60 || memcmp(b + romfs, "IVFC", 4) || le32_at(b, romfs + 4) != 0x10000)
        return -1;
    u32 master = le32_at(b, romfs + 0x08), l3_log2 = le32_at(b, romfs + 0x4C);
    if (l3_log2 < 4 || l3_log2 > 24 || master > romfs_size) return -1;
    u64 bs = 1ull << l3_log2, l3 = (0x60 + (u64)master + bs - 1) & ~(bs - 1);
    if (l3 + 0x28 > romfs_size || le32_at(b, romfs + l3) != 0x28) return -1;
    u8 *copy = malloc(romfs_size - l3);
    if (!copy) return -1;
    memcpy(copy, b + romfs + l3, romfs_size - l3);
    return sys_put(s, title_id, copy, (u32)(romfs_size - l3));
}

/* ───────────── archives ───────────── */

static u32 rd_le32(const u8 *b, u32 len, u32 at) {
    u32 v = 0;
    if (at + 4 <= len) memcpy(&v, b + at, 4);
    return v;
}

static u32 archive_open(n3ds *s, u32 id, const u8 *bin, u32 binlen, u64 *handle) {
    int store = -1;
    switch (id) {
    case ARCH_SELFNCCH:
        break;
    case ARCH_SAVEDATA: {
        n3ds_fs_store *st = store_for(s, ARCH_SAVEDATA, 0, 1);
        if (!st) return R_FS_TOO_MANY;
        if (!st->exists) return R_FS_NOT_FORMATTED;
        store = store_index(s, st);
        break;
    }
    case ARCH_EXTSAVEDATA: {
        u32 key = 0;
        if (binlen >= 8) memcpy(&key, bin + 4, 4);   /* media type, id low, id high */
        n3ds_fs_store *st = store_for(s, ARCH_EXTSAVEDATA, key, 0);
        if (!st || !st->exists) return R_FS_EXTDATA_NOT_FOUND;
        store = store_index(s, st);
        break;
    }
    case ARCH_SHAREDEXT: {   /* media type, id low (0xF00000xx), id high */
        n3ds_fs_store *st = store_for(s, ARCH_SHAREDEXT, rd_le32(bin, binlen, 4), 1);
        if (!st) return R_FS_TOO_MANY;
        if (!st->exists) n3ds_log(s, "fs: shared extra data %08x starts empty", st->key);
        st->exists = 1;
        /* A console keeps its Mii database here, with the owner's Personal Mii in it.
         * Games read it (Mario Maker stops without one), so a missing one gets ours. */
        if (st->key == 0xF000000Bu && node_find(st, "/CFL_DB.dat") < 0) {
            u32 size;
            u8 *db = sysdata_mii_db(&size);
            int i = db ? node_add(st, "/CFL_DB.dat", 0) : -1;
            if (i >= 0 && !node_resize(&st->nodes[i], size)) {
                memcpy(st->nodes[i].data, db, size);
                n3ds_log(s, "fs: made a Mii database with a default Personal Mii");
            } else if (i >= 0) {
                node_remove(st, i);
            }
            free(db);
        }
        store = store_index(s, st);
        break;
    }
    case ARCH_SYSDATA: {   /* a system title's RomFS: title id low, high, media type */
        u64 tid = (u64)rd_le32(bin, binlen, 4) << 32 | rd_le32(bin, binlen, 0);
        for (int i = 0; i < s->fs.nsys && store == -1; i++)
            if (s->fs.sys[i].title_id == tid) store = -2 - i;
        if (store == -1) {
            n3ds_log(s, "fs: the game needs system data %016llx, which we have no stand-in "
                     "for (a dump from a console can provide it)", (unsigned long long)tid);
            return R_FS_NOT_FOUND;
        }
        break;
    }
    default:
        n3ds_log(s, "fs: archive %08x (path %08x %08x %08x %08x, %u bytes) isn't supported yet", id,
                 binlen > 0 ? rd_le32(bin, binlen, 0) : 0, rd_le32(bin, binlen, 4),
                 rd_le32(bin, binlen, 8), rd_le32(bin, binlen, 12), binlen);
        return R_FS_BAD_ARCHIVE;
    }
    for (int i = 0; i < 32; i++)
        if (!s->fs.arch[i].used) {
            s->fs.arch[i].used = 1;
            s->fs.arch[i].id = id;
            s->fs.arch[i].store = (s16)store;
            *handle = (u64)i + 1;
            return R_OK;
        }
    return R_FS_TOO_MANY;
}

/* The archive behind a handle, or -1 */
static int archive_slot(n3ds *s, u32 lo, u32 hi) {
    if (hi || lo < 1 || lo > 32 || !s->fs.arch[lo - 1].used) return -1;
    return (int)lo - 1;
}

static n3ds_fs_store *archive_store(n3ds *s, u32 lo, u32 hi) {
    int a = archive_slot(s, lo, hi);
    if (a < 0 || s->fs.arch[a].store < 0) return NULL;
    return &s->fs.stores[s->fs.arch[a].store];
}

/* ───────────── opening files ───────────── */

static u32 new_session(n3ds *s, const char *service, u32 kind, u32 *handle, n3ds_obj **out) {
    int svc = ipc_find_service(s, service);
    if (svc < 0) return R_OUT_OF_HANDLES;
    u32 rc = ipc_open_session(s, svc, handle);
    if (rc) return rc;
    n3ds_obj *o = kernel_obj(s, *handle, KO_SESSION);
    memset(o->u.ses.data, 0, sizeof o->u.ses.data);
    o->u.ses.data[0] = kind;
    *out = o;
    return R_OK;
}

/* A file of the game's own NCCH. The path is a type, then for the ExeFS the name of the
 * section (icon, banner, logo...) in 8 bytes. Type 0 is the RomFS as one file, offset 0
 * being the level 3 header. */
static u32 open_self(n3ds *s, const u8 *bin, u32 binlen, u32 *handle) {
    u32 type = binlen >= 4 ? rd_le32(bin, binlen, 0) : 0xFFFFFFFFu;
    u64 base, size;
    if (type == 0 && s->has_romfs) {
        base = s->romfs.base;
        size = s->title.romfs_offset + s->title.romfs_size - base;
    } else if (type == 2 && binlen >= 12) {
        char name[9] = {0};
        memcpy(name, bin + 4, 8);
        u32 len;
        if (n3ds_exefs_find(&s->title, s->read, s->read_user, name, &base, &len)) {
            if (s->trace) n3ds_log(s, "fs: the game has no ExeFS file \"%s\"", name);
            return R_FS_NOT_FOUND;
        }
        size = len;
    } else {
        n3ds_log(s, "fs: SelfNCCH file type %u isn't supported yet", type);
        return R_FS_NOT_FOUND;
    }
    n3ds_obj *o;
    u32 rc = new_session(s, "fs:file", SES_ROM, handle, &o);
    if (rc) return rc;
    o->u.ses.data[1] = (u32)base;
    o->u.ses.data[2] = (u32)(base >> 32);
    o->u.ses.data[3] = (u32)size;
    o->u.ses.data[4] = (u32)(size >> 32);
    return R_OK;
}

/* A system title's RomFS as one file, like open_self */
static u32 open_sys(n3ds *s, int sys, const u8 *bin, u32 binlen, u32 *handle) {
    if (rd_le32(bin, binlen, 0) != 0 || binlen < 4) {
        n3ds_log(s, "fs: system data file type %u isn't supported yet", rd_le32(bin, binlen, 0));
        return R_FS_NOT_FOUND;
    }
    n3ds_obj *o;
    u32 rc = new_session(s, "fs:file", SES_SYS, handle, &o);
    if (rc) return rc;
    o->u.ses.data[1] = (u32)sys;
    o->u.ses.data[2] = 0;
    o->u.ses.data[3] = s->fs.sys[sys].size;
    o->u.ses.data[4] = 0;
    return R_OK;
}

/* flags: 1 read, 2 write, 4 create */
static u32 open_node(n3ds *s, n3ds_fs_store *st, const char *path, u32 flags, u32 *handle) {
    if (!path[0]) return R_FS_BAD_PATH;
    int i = node_find(st, path);
    if (i >= 0 && st->nodes[i].is_dir) return R_FS_NOT_FOUND;
    if (i < 0) {
        char parent[256];
        parent_of(path, parent);
        if (!(flags & 4) || !dir_exists(st, parent)) return R_FS_NOT_FOUND;
        i = node_add(st, path, 0);
        if (i < 0) return R_OUT_OF_MEMORY;
    }
    n3ds_obj *o;
    u32 rc = new_session(s, "fs:file", SES_NODE, handle, &o);
    if (rc) return rc;
    o->u.ses.data[1] = (u32)store_index(s, st);
    o->u.ses.data[2] = (u32)i;
    o->u.ses.data[3] = flags;
    /* Opening a file takes real time on a console, and games that open many show
     * progress by polling from another thread once a frame (Mario Maker reads all 220
     * course headers on boot and only finishes once it has seen the last count).
     * Answering at once ends the job between two polls and the progress bar waits
     * forever. A save is one image whose tables are already read: about 1 ms. Each
     * file of extra data is its own container on the SD card or NAND, found by an
     * encrypted path and checked against its hash tree before the first read: about
     * 20 ms, a little more than a frame. */
    s->ipc_busy_ns += st->kind == ARCH_SAVEDATA ? 1000000 : 20000000;
    return R_OK;
}

static n3ds_fs_node *session_node(n3ds *s, n3ds_obj *ses) {
    u32 st = ses->u.ses.data[1], i = ses->u.ses.data[2];
    if (ses->u.ses.data[0] != SES_NODE || st >= (u32)s->fs.nstores) return NULL;
    n3ds_fs_store *store = &s->fs.stores[st];
    if (i >= (u32)store->count || !store->nodes[i].path[0]) return NULL;   /* deleted */
    return &store->nodes[i];
}

/* ───────────── fs:USER ───────────── */

void fs_service(n3ds *s, n3ds_obj *ses, u32 *cmd) {
    u32 id = cmd[0] >> 16;
    char path[256] = "", path2[256];
    u8 bin[512];
    u32 binlen = 0;
    switch (id) {
    case 0x0801:   /* Dummy1 */
    case 0x0861:   /* InitializeWithSdkVersion */
    case 0x0862:   /* SetPriority */
    case 0x080D:   /* ControlArchive: commit save data and such */
        reply(cmd, id, 1, 0, R_OK);
        return;
    case 0x0863:   /* GetPriority */
        reply(cmd, id, 2, 0, R_OK);
        cmd[2] = 0;
        return;
    case 0x0817:   /* IsSdmcDetected: there's an SD card (some games need it for extra
                    * data, which lives in memory here like the rest) */
    case 0x0818:   /* IsSdmcWritable */
        reply(cmd, id, 2, 0, R_OK);
        cmd[2] = 1;
        return;
    case 0x0821:   /* CardSlotIsInserted: the game card is */
        reply(cmd, id, 2, 0, R_OK);
        cmd[2] = 1;
        return;
    case 0x080C: { /* OpenArchive(id, path type, path size) */
        u64 h = 0;
        u32 rc = read_path(s, cmd[2], cmd[3], cmd[5], path, sizeof path, bin, &binlen)
                     ? R_FS_BAD_PATH
                     : archive_open(s, cmd[1], bin, binlen, &h);
        reply(cmd, id, 3, 0, rc);
        cmd[2] = (u32)h;
        cmd[3] = (u32)(h >> 32);
        return;
    }
    case 0x080E: { /* CloseArchive */
        int a = archive_slot(s, cmd[1], cmd[2]);
        if (a >= 0) s->fs.arch[a].used = 0;
        reply(cmd, id, 1, 0, a >= 0 ? R_OK : R_FS_BAD_ARCHIVE);
        return;
    }
    case 0x0803: { /* OpenFileDirectly(archive id, archive path, file path, flags) */
        u32 h = 0, rc;
        u8 abin[64];
        u32 abinlen = 0;
        u64 ah;
        if (read_path(s, cmd[3], cmd[4], cmd[10], path2, sizeof path2, abin, &abinlen) ||
            read_path(s, cmd[5], cmd[6], cmd[12], path, sizeof path, bin, &binlen)) {
            rc = R_FS_BAD_PATH;
        } else if (cmd[2] == ARCH_SELFNCCH) {
            rc = open_self(s, bin, binlen, &h);
        } else if ((rc = archive_open(s, cmd[2], abin, abinlen, &ah)) == R_OK) {
            u32 a = (u32)(ah - 1) % (sizeof s->fs.arch / sizeof s->fs.arch[0]);   /* the slot archive_open took */
            n3ds_fs_store *st = archive_store(s, (u32)ah, 0);
            int store = s->fs.arch[a].store;
            rc = st ? open_node(s, st, path, cmd[7], &h)
               : store <= -2 ? open_sys(s, -2 - store, bin, binlen, &h) : R_FS_BAD_ARCHIVE;
            s->fs.arch[a].used = 0;
        }
        reply(cmd, id, 1, 2, rc);
        cmd[2] = 0x10;
        cmd[3] = h;
        return;
    }
    case 0x0802: { /* OpenFile(archive, path, flags) */
        u32 h = 0, rc;
        int a = archive_slot(s, cmd[2], cmd[3]);
        if (a < 0) {
            rc = R_FS_BAD_ARCHIVE;
        } else if (read_path(s, cmd[4], cmd[5], cmd[9], path, sizeof path, bin, &binlen)) {
            rc = R_FS_BAD_PATH;
        } else if (s->fs.arch[a].store <= -2) {
            rc = open_sys(s, -2 - s->fs.arch[a].store, bin, binlen, &h);
        } else if (s->fs.arch[a].store < 0) {
            rc = open_self(s, bin, binlen, &h);
        } else {
            rc = open_node(s, &s->fs.stores[s->fs.arch[a].store], path, cmd[6], &h);
        }
        if (s->trace) n3ds_log(s, "fs: open file \"%s\" flags %u -> %08x", path, cmd[6], rc);
        reply(cmd, id, 1, 2, rc);
        cmd[2] = 0x10;
        cmd[3] = h;
        return;
    }
    case 0x0808: { /* CreateFile(archive, path, attributes, size) */
        n3ds_fs_store *st = archive_store(s, cmd[2], cmd[3]);
        u32 rc = R_OK;
        char parent[256];
        if (!st) rc = R_FS_BAD_ARCHIVE;
        else if (read_path(s, cmd[4], cmd[5], cmd[10], path, sizeof path, NULL, NULL) || !path[0])
            rc = R_FS_BAD_PATH;
        else if (node_find(st, path) >= 0) rc = R_FS_EXISTS;
        else if (parent_of(path, parent), !dir_exists(st, parent)) rc = R_FS_NOT_FOUND;
        else {
            int i = node_add(st, path, 0);
            if (i < 0 || node_resize(&st->nodes[i], (u64)cmd[8] << 32 | cmd[7])) {
                if (i >= 0) node_remove(st, i);
                rc = R_OUT_OF_MEMORY;
            }
        }
        /* A console takes real time to allocate a file on its SD card or NAND. Games
         * show progress while they make many files (Mario Maker's 220 courses) by polling
         * from another thread; answering at once ends the job between two polls and the
         * progress bar waits forever. About 1 ms plus 16 MB/s of the file's size. */
        if (rc == R_OK) s->ipc_busy_ns = 1000000 + (s64)(((u64)cmd[8] << 32 | cmd[7]) * 1000000000ull / (16u << 20));
        if (s->trace) n3ds_log(s, "fs: create file \"%s\" size %u -> %08x", path, cmd[7], rc);
        reply(cmd, id, 1, 0, rc);
        return;
    }
    case 0x0809: { /* CreateDirectory(archive, path, attributes) */
        n3ds_fs_store *st = archive_store(s, cmd[2], cmd[3]);
        u32 rc = R_OK;
        char parent[256];
        if (!st) rc = R_FS_BAD_ARCHIVE;
        else if (read_path(s, cmd[4], cmd[5], cmd[8], path, sizeof path, NULL, NULL) || !path[0])
            rc = R_FS_BAD_PATH;
        else if (node_find(st, path) >= 0) rc = R_FS_EXISTS;
        else if (parent_of(path, parent), !dir_exists(st, parent)) rc = R_FS_NOT_FOUND;
        else if (node_add(st, path, 1) < 0) rc = R_OUT_OF_MEMORY;
        if (s->trace) n3ds_log(s, "fs: create dir \"%s\" -> %08x", path, rc);
        reply(cmd, id, 1, 0, rc);
        return;
    }
    case 0x0804:   /* DeleteFile(archive, path) */
    case 0x0806:   /* DeleteDirectory */
    case 0x0807: { /* DeleteDirectoryRecursively */
        n3ds_fs_store *st = archive_store(s, cmd[2], cmd[3]);
        u32 rc = R_OK;
        int i = -1;
        if (!st) rc = R_FS_BAD_ARCHIVE;
        else if (read_path(s, cmd[4], cmd[5], cmd[7], path, sizeof path, NULL, NULL) || !path[0])
            rc = R_FS_BAD_PATH;
        else if ((i = node_find(st, path)) < 0 || st->nodes[i].is_dir != (id != 0x0804))
            rc = R_FS_NOT_FOUND;
        else if (id != 0x0804) {
            size_t n = strlen(path);
            for (int j = 0; j < st->count; j++) {
                const char *p = st->nodes[j].path;
                if (p[0] && !strncmp(p, path, n) && p[n] == '/') {
                    if (id == 0x0806) {
                        rc = R_FS_DIR_NOT_EMPTY;
                        break;
                    }
                    node_remove(st, j);
                }
            }
        }
        if (rc == R_OK) node_remove(st, i);
        if (s->trace) n3ds_log(s, "fs: delete %04x \"%s\" -> %08x", id, path, rc);
        reply(cmd, id, 1, 0, rc);
        return;
    }
    case 0x0805:   /* RenameFile(src archive, src path, dst archive, dst path) */
    case 0x080A: { /* RenameDirectory */
        n3ds_fs_store *st = archive_store(s, cmd[2], cmd[3]);
        u32 rc = R_OK;
        int i = -1;
        char parent[256];
        if (!st || archive_store(s, cmd[6], cmd[7]) != st) rc = R_FS_BAD_ARCHIVE;
        else if (read_path(s, cmd[4], cmd[5], cmd[11], path, sizeof path, NULL, NULL) ||
                 read_path(s, cmd[8], cmd[9], cmd[13], path2, sizeof path2, NULL, NULL) ||
                 !path[0] || !path2[0])
            rc = R_FS_BAD_PATH;
        else if ((i = node_find(st, path)) < 0 || st->nodes[i].is_dir != (id == 0x080A))
            rc = R_FS_NOT_FOUND;
        else if (node_find(st, path2) >= 0) rc = R_FS_EXISTS;
        else if (parent_of(path2, parent), !dir_exists(st, parent)) rc = R_FS_NOT_FOUND;
        else {
            size_t n = strlen(path), n2 = strlen(path2);
            for (int j = 0; j < st->count && rc == R_OK; j++) {   /* children first */
                char *p = st->nodes[j].path;
                if (j != i && p[0] && !strncmp(p, path, n) && p[n] == '/') {
                    if (n2 + strlen(p + n) >= sizeof st->nodes[j].path) rc = R_FS_BAD_PATH;
                    else {
                        memmove(p + n2, p + n, strlen(p + n) + 1);
                        memcpy(p, path2, n2);
                    }
                }
            }
            if (rc == R_OK) strcpy(st->nodes[i].path, path2);
            st->dirty = 1;
        }
        reply(cmd, id, 1, 0, rc);
        return;
    }
    case 0x080B: { /* OpenDirectory(archive, path) */
        n3ds_fs_store *st = archive_store(s, cmd[1], cmd[2]);
        u32 h = 0, rc = R_OK;
        n3ds_obj *o;
        if (!st) rc = R_FS_BAD_ARCHIVE;
        else if (read_path(s, cmd[3], cmd[4], cmd[6], path, sizeof path, NULL, NULL))
            rc = R_FS_BAD_PATH;
        else if (!dir_exists(st, path)) rc = R_FS_NOT_FOUND;
        else if ((rc = new_session(s, "fs:dir", SES_DIR, &h, &o)) == R_OK) {
            o->u.ses.data[1] = (u32)store_index(s, st);
            o->u.ses.data[2] = path[0] ? (u32)node_find(st, path) : 0xFFFFFFFFu;
            o->u.ses.data[3] = 0;   /* next node to look at */
        }
        if (s->trace) n3ds_log(s, "fs: open dir \"%s\" -> %08x", path, rc);
        reply(cmd, id, 1, 2, rc);
        cmd[2] = 0x10;
        cmd[3] = h;
        return;
    }
    case 0x0812: { /* GetFreeBytes(archive) */
        int a = archive_slot(s, cmd[1], cmd[2]);
        reply(cmd, id, 3, 0, a >= 0 ? R_OK : R_FS_BAD_ARCHIVE);
        cmd[2] = 32u << 20;   /* 32 MB, more than any save needs */
        cmd[3] = 0;
        return;
    }
    case 0x080F:   /* FormatThisUserSaveData(size, dirs, files, ...): the older form */
    case 0x084C: { /* FormatSaveData(archive id, path, blocks, dirs, files, ...) */
        int save = id == 0x080F || cmd[1] == ARCH_SAVEDATA;
        n3ds_fs_store *st = save ? store_for(s, ARCH_SAVEDATA, 0, 1) : NULL;
        if (st) {
            const u32 *a = id == 0x080F ? cmd + 1 : cmd + 4;   /* blocks, dirs, files, buckets x2, dup */
            store_clear(st);
            st->exists = 1;
            st->fmt_size = a[0] * 512;
            st->fmt_dirs = a[1];
            st->fmt_files = a[2];
            st->fmt_dup = a[5] & 0xFF;
            if (s->trace) n3ds_log(s, "fs: format save data, %u blocks, %u dirs, %u files, dup %u", a[0], a[1], a[2], a[5]);
        }
        reply(cmd, id, 1, 0, st ? R_OK : R_FS_BAD_ARCHIVE);
        return;
    }
    case 0x0845: { /* GetFormatInfo(archive id, path type, path size; path) */
        u32 key = 0;
        if (cmd[1] == ARCH_EXTSAVEDATA &&
            !read_path(s, cmd[2], cmd[3], cmd[5], path, sizeof path, bin, &binlen) && binlen >= 8)
            memcpy(&key, bin + 4, 4);   /* media type, id low, id high */
        n3ds_fs_store *st = store_for(s, cmd[1], key, 0);
        int ok = st && st->exists;
        reply(cmd, id, 5, 0, ok ? R_OK : R_FS_NOT_FORMATTED);
        cmd[2] = ok ? st->fmt_size : 0;    /* total size */
        cmd[3] = ok ? st->fmt_dirs : 0;    /* directories */
        cmd[4] = ok ? st->fmt_files : 0;   /* files */
        cmd[5] = ok ? st->fmt_dup : 0;     /* duplicate data */
        return;
    }
    case 0x0851: { /* CreateExtSaveData(info inline: media, id low, id high, unknown, ...) */
        u32 key = cmd[2];
        n3ds_fs_store *st = store_for(s, ARCH_EXTSAVEDATA, key, 1);
        if (st) {   /* then dirs, files, size limit (u64), icon size */
            store_clear(st);
            st->exists = 1;
            st->fmt_dirs = cmd[5];
            st->fmt_files = cmd[6];
            st->fmt_size = cmd[7];
            st->fmt_dup = 0;
            if (s->trace) n3ds_log(s, "fs: create extdata %08x, %u dirs, %u files, limit %08x%08x, icon %u", key,
                       cmd[5], cmd[6], cmd[8], cmd[7], cmd[9]);
        }
        reply(cmd, id, 1, 0, st ? R_OK : R_FS_TOO_MANY);
        return;
    }
    case 0x0852: { /* DeleteExtSaveData(info inline) */
        u32 key = cmd[2];
        n3ds_fs_store *st = store_for(s, ARCH_EXTSAVEDATA, key, 0);
        if (st) {
            store_clear(st);
            st->exists = 0;
        }
        reply(cmd, id, 1, 0, st ? R_OK : R_FS_EXTDATA_NOT_FOUND);
        return;
    }
    }
    ipc_stub(s, ses, cmd);
}

/* ───────────── files ───────────── */

void fs_file_service(n3ds *s, n3ds_obj *ses, u32 *cmd) {
    u32 id = cmd[0] >> 16, *d = ses->u.ses.data;
    int rom = d[0] == SES_ROM || d[0] == SES_SYS;
    n3ds_fs_node *node = rom ? NULL : session_node(s, ses);
    if (!rom && !node && id != 0x0808) {
        reply(cmd, id, 1, 0, R_FS_NOT_FOUND);
        return;
    }
    u64 size = rom ? ((u64)d[4] << 32 | d[3]) : node->size;
    switch (id) {
    case 0x0802: { /* Read(offset, size, buffer) */
        u64 off = (u64)cmd[2] << 32 | cmd[1];
        u32 want = cmd[3], va = cmd[5], done = 0;
        if (off < size) {
            if (want > size - off) want = (u32)(size - off);
            if (d[0] == SES_SYS) {
                if (d[1] < (u32)s->fs.nsys && off + want <= s->fs.sys[d[1]].size)   /* a state may */
                    done = mem_copy_out(s, va, s->fs.sys[d[1]].data + off, want);  /* lie */
            } else if (rom) {
                static u8 chunk[0x10000];
                u64 base = (u64)d[2] << 32 | d[1];
                while (done < want) {
                    u32 n = want - done < sizeof chunk ? want - done : (u32)sizeof chunk;
                    if (s->read(s->read_user, base + off + done, chunk, n)) break;
                    u32 put = mem_copy_out(s, va + done, chunk, n);
                    done += put;
                    if (put < n) break;
                }
            } else {
                done = mem_copy_out(s, va, node->data + off, want);
            }
        }
        reply(cmd, id, 2, 2, R_OK);
        cmd[2] = done;
        cmd[3] = cmd[4];
        cmd[4] = va;
        return;
    }
    case 0x0803: { /* Write(offset, size, flush, buffer) */
        u64 off = (u64)cmd[2] << 32 | cmd[1];
        u32 len = cmd[3], va = cmd[6], done = 0, rc = R_OK;
        if (rom || !(d[3] & 2)) rc = 0xC8A04415u;   /* not opened for writing */
        else if (len && node_resize(node, off + len > node->size ? off + len : node->size))
            rc = R_OUT_OF_MEMORY;
        else if (len) {
            done = mem_copy_in(s, node->data + off, va, len);
            s->fs.stores[d[1]].dirty = 1;
        }
        reply(cmd, id, 2, 2, rc);
        cmd[2] = done;
        cmd[3] = cmd[5];
        cmd[4] = va;
        return;
    }
    case 0x0804:   /* GetSize */
        reply(cmd, id, 3, 0, R_OK);
        cmd[2] = (u32)size;
        cmd[3] = (u32)(size >> 32);
        return;
    case 0x0805: { /* SetSize */
        u32 rc = rom ? 0xC8A04415u
                     : node_resize(node, (u64)cmd[2] << 32 | cmd[1]) ? R_OUT_OF_MEMORY : R_OK;
        if (!rom && rc == R_OK) s->fs.stores[d[1]].dirty = 1;
        reply(cmd, id, 1, 0, rc);
        return;
    }
    case 0x0806:   /* GetAttributes */
        reply(cmd, id, 2, 0, R_OK);
        cmd[2] = 0;
        return;
    case 0x0808:   /* Close: the handle goes with CloseHandle */
    case 0x0809:   /* Flush */
    case 0x080A:   /* SetPriority */
        reply(cmd, id, 1, 0, R_OK);
        return;
    case 0x080B:   /* GetPriority */
        reply(cmd, id, 2, 0, R_OK);
        cmd[2] = 0;
        return;
    case 0x080C: { /* OpenLinkFile: a second handle on the same file */
        u32 h = 0;
        n3ds_obj *o;
        u32 rc = new_session(s, "fs:file", d[0], &h, &o);
        if (rc == R_OK) memcpy(o->u.ses.data, d, sizeof o->u.ses.data);
        reply(cmd, id, 1, 2, rc);
        cmd[2] = 0x10;
        cmd[3] = h;
        return;
    }
    }
    ipc_stub(s, ses, cmd);
}

/* ───────────── directories ───────────── */

void fs_dir_service(n3ds *s, n3ds_obj *ses, u32 *cmd) {
    u32 id = cmd[0] >> 16, *d = ses->u.ses.data;
    if (d[0] != SES_DIR || d[1] >= (u32)s->fs.nstores) {
        reply(cmd, id, 1, 0, R_FS_NOT_FOUND);
        return;
    }
    n3ds_fs_store *st = &s->fs.stores[d[1]];
    switch (id) {
    case 0x0801: { /* Read(count, buffer): 0x228-byte entries */
        const char *dir = "";
        if (d[2] != 0xFFFFFFFFu) {
            if (d[2] >= (u32)st->count || !st->nodes[d[2]].is_dir) {
                reply(cmd, id, 1, 0, R_FS_NOT_FOUND);
                return;
            }
            dir = st->nodes[d[2]].path;
        }
        u32 want = cmd[1], va = cmd[3], got = 0;
        while (got < want && d[3] < (u32)st->count) {
            n3ds_fs_node *n = &st->nodes[d[3]++];
            if (!n->path[0] || !is_child(dir, n->path)) continue;
            u8 e[0x228];
            memset(e, 0, sizeof e);
            const u8 *name = (const u8 *)strrchr(n->path, '/') + 1;
            u32 k = 0;
            for (u32 i = 0; name[i] && k < 0x105;) {   /* UTF-8 back to UTF-16 */
                u32 c = name[i++];
                if (c >= 0xE0 && name[i] && name[i + 1]) {
                    c = (c & 0x0F) << 12 | (name[i] & 0x3F) << 6 | (name[i + 1] & 0x3F);
                    i += 2;
                } else if (c >= 0xC0 && name[i]) {
                    c = (c & 0x1F) << 6 | (name[i++] & 0x3F);
                }
                e[2 * k] = (u8)c;
                e[2 * k + 1] = (u8)(c >> 8);
                k++;
            }
            for (u32 i = 0; i < 8 && name[i] && name[i] != '.'; i++)   /* 8.3 short name */
                e[0x20C + i] = (u8)(name[i] >= 'a' && name[i] <= 'z' ? name[i] - 32 : name[i]);
            e[0x21A] = 1;          /* valid */
            e[0x21C] = n->is_dir;
            e[0x21E] = !n->is_dir; /* archive bit */
            u64 sz = n->is_dir ? 0 : n->size;
            memcpy(e + 0x220, &sz, 8);
            if (mem_copy_out(s, va + got * 0x228, e, sizeof e) != sizeof e) break;
            got++;
        }
        reply(cmd, id, 2, 2, R_OK);
        cmd[2] = got;
        cmd[3] = want * 0x228 << 4 | 0xC;
        cmd[4] = va;
        return;
    }
    case 0x0802:   /* Close */
        reply(cmd, id, 1, 0, R_OK);
        return;
    }
    ipc_stub(s, ses, cmd);
}

/* ───────────── saves on the host ───────────── */

/* All save data and extra data as one blob, little-endian:
 *   "S3SV", version 1, store count
 *   per store: archive id, extdata id, format size, dirs, files, duplicate flag, node count
 *   per node: path length (u16), is_dir (u8), path (no NUL), size (u32), data
 * Stores the game deleted are left out. */
#define SAVE_MAGIC 0x56533353u   /* "S3SV" */

static void put32(u8 **p, u32 v) { memcpy(*p, &v, 4); *p += 4; }

int n3ds_save_dirty(n3ds *s) {
    for (int i = 0; i < s->fs.nstores; i++)
        if (s->fs.stores[i].dirty) return 1;
    return 0;
}

void *n3ds_save_get(n3ds *s, u32 *size) {
    u64 total = 12;
    u32 nst = 0;
    for (int i = 0; i < s->fs.nstores; i++) {
        n3ds_fs_store *st = &s->fs.stores[i];
        if (!st->exists) continue;
        nst++;
        total += 28;
        for (int j = 0; j < st->count; j++)
            if (st->nodes[j].path[0]) total += 7 + strlen(st->nodes[j].path) + st->nodes[j].size;
    }
    if (total > 0x7FFFFFFFu) return NULL;
    u8 *buf = malloc((size_t)total), *p = buf;
    if (!buf) return NULL;
    put32(&p, SAVE_MAGIC);
    put32(&p, 1);
    put32(&p, nst);
    for (int i = 0; i < s->fs.nstores; i++) {
        n3ds_fs_store *st = &s->fs.stores[i];
        if (!st->exists) continue;
        u32 n = 0;
        for (int j = 0; j < st->count; j++) n += st->nodes[j].path[0] != 0;
        put32(&p, st->kind);
        put32(&p, st->key);
        put32(&p, st->fmt_size);
        put32(&p, st->fmt_dirs);
        put32(&p, st->fmt_files);
        put32(&p, st->fmt_dup);
        put32(&p, n);
        for (int j = 0; j < st->count; j++) {
            n3ds_fs_node *nd = &st->nodes[j];
            if (!nd->path[0]) continue;
            u16 len = (u16)strlen(nd->path);
            memcpy(p, &len, 2);
            p[2] = nd->is_dir;
            p += 3;
            memcpy(p, nd->path, len);
            p += len;
            put32(&p, nd->size);
            if (nd->size) memcpy(p, nd->data, nd->size);
            p += nd->size;
        }
    }
    for (int i = 0; i < s->fs.nstores; i++) s->fs.stores[i].dirty = 0;
    *size = (u32)total;
    return buf;
}

void n3ds_save_free(void *blob) { free(blob); }

/* Reads n bytes at *at, or fails if the blob is too short */
static const u8 *take(const u8 *b, u32 size, u32 *at, u32 n) {
    if (n > size - *at) return NULL;
    const u8 *p = b + *at;
    *at += n;
    return p;
}

int n3ds_save_set(n3ds *s, const void *data, u32 size) {
    const u8 *b = data, *p;
    u32 at = 0, v[7];
    if (!(p = take(b, size, &at, 12))) return -1;
    memcpy(v, p, 12);
    if (v[0] != SAVE_MAGIC || v[1] != 1 || v[2] > 8) return -1;
    stores_free(s);
    u32 nst = v[2];
    for (u32 i = 0; i < nst; i++) {
        if (!(p = take(b, size, &at, 28))) goto bad;
        memcpy(v, p, 28);
        if ((v[0] != ARCH_SAVEDATA && v[0] != ARCH_EXTSAVEDATA && v[0] != ARCH_SHAREDEXT) || v[6] > 4096) goto bad;
        n3ds_fs_store *st = store_for(s, v[0], v[1], 1);
        if (!st || st->exists) goto bad;   /* the same store twice */
        st->exists = 1;
        st->fmt_size = v[2];
        st->fmt_dirs = v[3];
        st->fmt_files = v[4];
        st->fmt_dup = v[5];
        u32 nn = v[6];
        for (u32 j = 0; j < nn; j++) {
            u16 len;
            u32 fsize;
            char path[256];
            if (!(p = take(b, size, &at, 3))) goto bad;
            memcpy(&len, p, 2);
            int is_dir = p[2] != 0;
            if (len == 0 || len >= sizeof path || !(p = take(b, size, &at, len))) goto bad;
            memcpy(path, p, len);
            path[len] = 0;
            if (path[0] != '/' || strlen(path) != len || node_find(st, path) >= 0) goto bad;
            if (!(p = take(b, size, &at, 4))) goto bad;
            memcpy(&fsize, p, 4);
            if ((is_dir && fsize) || !(p = take(b, size, &at, fsize))) goto bad;
            int k = node_add(st, path, is_dir);
            if (k < 0 || node_resize(&st->nodes[k], fsize) < 0) goto bad;
            if (fsize) memcpy(st->nodes[k].data, p, fsize);
        }
    }
    if (at != size) goto bad;
    for (int i = 0; i < s->fs.nstores; i++) s->fs.stores[i].dirty = 0;
    return 0;
bad:
    stores_free(s);
    return -1;
}

/* ───────────── save states ─────────────
 * The stores node by node (empty slots too: open files name their node by index) and the
 * open archives. The system data titles stay as the frontend gave them. */
void fs_state_save(n3ds *s, n3ds_sw *w) {
    sw_u32(w, (u32)s->fs.nstores);
    for (int i = 0; i < s->fs.nstores; i++) {
        n3ds_fs_store *st = &s->fs.stores[i];
        u32 h[9] = {st->kind, st->key, (u32)st->exists, st->fmt_size, st->fmt_dirs,
                    st->fmt_files, st->fmt_dup, (u32)st->dirty, (u32)st->count};
        sw_put(w, h, sizeof h);
        for (int j = 0; j < st->count; j++) {
            n3ds_fs_node *n = &st->nodes[j];
            u32 len = (u32)strlen(n->path);
            u32 nh[3] = {len, n->is_dir, n->size};
            sw_put(w, nh, sizeof nh);
            sw_put(w, n->path, len);
            if (n->size) sw_put(w, n->data, n->size);
        }
    }
    sw_put(w, s->fs.arch, sizeof s->fs.arch);
}

void fs_state_load(n3ds *s, n3ds_sr *r) {
    n3ds_fs_store tmp[8];
    memset(tmp, 0, sizeof tmp);
    u32 nstores = sr_u32(r);
    if (nstores > 8) r->err = 1;
    int made = 0;
    for (; made < (int)nstores && !r->err; made++) {
        n3ds_fs_store *st = &tmp[made];
        u32 h[9];
        sr_take(r, h, sizeof h);
        if (r->err || h[8] > 4096) {
            r->err = 1;
            break;
        }
        st->kind = h[0], st->key = h[1], st->exists = (int)h[2], st->fmt_size = h[3];
        st->fmt_dirs = h[4], st->fmt_files = h[5], st->fmt_dup = h[6], st->dirty = (int)h[7];
        if (h[8] && !(st->nodes = calloc(h[8], sizeof *st->nodes))) {
            r->err = 1;
            break;
        }
        st->count = (int)h[8];
        for (int j = 0; j < st->count && !r->err; j++) {
            n3ds_fs_node *n = &st->nodes[j];
            u32 nh[3];
            sr_take(r, nh, sizeof nh);
            if (r->err || nh[0] >= sizeof n->path || nh[2] > 0x40000000u ||
                (!nh[0] && (nh[1] || nh[2]))) {
                r->err = 1;
                break;
            }
            sr_take(r, n->path, nh[0]);
            if (nh[0] && n->path[0] != '/') {   /* names are found after the last '/' */
                r->err = 1;
                break;
            }
            n->is_dir = (u8)nh[1];
            if (nh[2]) {
                const u8 *d = sr_get(r, nh[2]);
                if (!d || node_resize(n, nh[2])) {
                    r->err = 1;
                    break;
                }
                memcpy(n->data, d, nh[2]);
            }
        }
    }
    __typeof__(s->fs.arch) arch;
    sr_take(r, arch, sizeof arch);
    for (int i = 0; i < 32 && !r->err; i++)
        if (arch[i].used && (arch[i].store >= (s16)nstores || arch[i].store < -1 - s->fs.nsys))
            r->err = 1;
    if (r->err) {
        for (int i = 0; i < 8; i++) {   /* the one it stopped in is half made */
            for (int j = 0; j < tmp[i].count; j++) free(tmp[i].nodes[j].data);
            free(tmp[i].nodes);
        }
        return;
    }
    stores_free(s);
    memcpy(s->fs.stores, tmp, sizeof tmp);
    s->fs.nstores = (int)nstores;
    memcpy(s->fs.arch, arch, sizeof arch);
}

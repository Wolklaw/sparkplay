/* Spark Play 3DS core: reading a game image (see loader.h). */
#include "loader.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static u16 le16(const u8 *p) { return (u16)(p[0] | p[1] << 8); }
static u32 le32(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }
static u64 le64(const u8 *p) { return le32(p) | (u64)le32(p + 4) << 32; }

static int fail(char *err, size_t errlen, const char *fmt, ...) {
    if (err && errlen) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(err, errlen, fmt, ap);
        va_end(ap);
    }
    return -1;
}

static void copy_str(char *dst, const u8 *src, size_t n) {
    size_t i;
    for (i = 0; i < n && src[i]; i++) dst[i] = (src[i] >= 0x20 && src[i] < 0x7F) ? (char)src[i] : '?';
    dst[i] = 0;
}

/* ───────────────────────── .code decompression ───────────────────────── */

/* The compressed data runs backwards from the end of the buffer. The last 8 bytes are a
 * footer: a word whose low 24 bits are how many bytes at the end are compressed (footer
 * included) and whose top byte is the footer's length, then the number of bytes the data
 * grows by. Bytes before the compressed part are stored as they are. Going backwards, a
 * flag byte gives 8 tokens (top bit first): 0 = one literal byte, 1 = a 16-bit reference
 * (read high byte first) of length (top 4 bits) + 3 copying from (low 12 bits) + 3 bytes
 * further on in the output. */
u32 n3ds_blz_size(const u8 *buf, u32 in_size) {
    if (in_size < 8) return 0;
    u64 out = (u64)in_size + le32(buf + in_size - 4);
    return out > 0xFFFFFFFFu ? 0 : (u32)out;
}

u32 n3ds_blz_decompress(u8 *buf, u32 in_size, u32 buf_size) {
    u32 out_size = n3ds_blz_size(buf, in_size);
    if (!out_size || out_size > buf_size) return 0;
    u32 top = le32(buf + in_size - 8);
    u32 enc_len = top & 0xFFFFFF, hdr_len = top >> 24;
    if (hdr_len < 8 || hdr_len > enc_len || enc_len > in_size) return 0;
    u32 src = in_size - hdr_len, dst = out_size, stop = in_size - enc_len;

    while (src > stop) {
        u8 flags = buf[--src];
        for (int i = 0; i < 8 && src > stop; i++, flags <<= 1) {
            if (flags & 0x80) {
                if (src - stop < 2) return 0;
                src -= 2;
                u32 seg = (u32)buf[src + 1] << 8 | buf[src];
                u32 len = (seg >> 12) + 3, disp = (seg & 0x0FFF) + 3;
                if (len > dst - stop || dst + disp > out_size) return 0;
                for (u32 j = 0; j < len; j++) {
                    dst--;
                    buf[dst] = buf[dst + disp];
                }
            } else {
                if (dst == stop) return 0;
                buf[--dst] = buf[--src];
            }
            if (dst < src) return 0;   /* would overwrite input not read yet */
        }
    }
    return dst == stop ? out_size : 0;
}

/* ───────────────────────── NCSD / NCCH ───────────────────────── */

int n3ds_exefs_find(const n3ds_title *t, n3ds_read_fn read, void *user, const char *name,
                    u64 *off, u32 *size) {
    u8 h[0xA0];
    if (!t->exefs_size || read(user, t->exefs_offset, h, sizeof h)) return -1;
    for (int i = 0; i < 10; i++) {
        const u8 *e = h + i * 16;
        if (!e[0] || strncmp((const char *)e, name, 8)) continue;
        u32 o = le32(e + 8), s = le32(e + 12);
        if (0x200 + (u64)o + s > t->exefs_size) return -1;
        *off = t->exefs_offset + 0x200 + o;
        *size = s;
        return 0;
    }
    return -1;
}

static int load_exheader(n3ds_title *t, const u8 *e) {
    copy_str(t->title, e, 8);
    t->remaster_version = le16(e + 0x0E);
    n3ds_segment *seg[3] = {&t->text, &t->ro, &t->data};
    static const u32 at[3] = {0x10, 0x20, 0x30};
    for (int i = 0; i < 3; i++) {
        seg[i]->addr = le32(e + at[i]);
        seg[i]->pages = le32(e + at[i] + 4);
        seg[i]->size = le32(e + at[i] + 8);
        if ((seg[i]->addr & 0xFFF) || seg[i]->pages > 0x40000 ||
            seg[i]->size > seg[i]->pages * 4096u)
            return -1;
    }
    t->stack_size = le32(e + 0x1C);
    t->bss_size = le32(e + 0x3C);
    t->save_size = le64(e + 0x1C0);

    const u8 *a = e + 0x200;   /* ARM11 local system capabilities */
    t->enable_l2_cache = a[0x0C] & 1;
    t->cpu_804mhz = a[0x0C] >> 1 & 1;
    t->new3ds_mode = a[0x0D] & 0xF;
    t->ideal_cpu = a[0x0E] & 3;
    t->affinity_mask = a[0x0E] >> 2 & 3;
    t->system_mode = a[0x0E] >> 4;
    t->priority = a[0x0F];
    t->extdata_id = le64(a + 0x30);
    t->service_count = 0;
    for (int i = 0; i < N3DS_MAX_SERVICES; i++) {   /* 32 entries, then 2 extended ones */
        const u8 *s = i < 32 ? a + 0x50 + i * 8 : a + 0x150 + (i - 32) * 8;
        if (s[0]) copy_str(t->services[t->service_count++], s, 8);
    }
    t->resource_category = a[0x16F];
    for (int i = 0; i < N3DS_KERNEL_CAPS; i++) t->kernel_caps[i] = le32(e + 0x370 + i * 4);
    return 0;
}

static int load_code(n3ds_title *t, n3ds_read_fn read, void *user, int compressed,
                     char *err, size_t errlen) {
    u64 off;
    u32 size;
    if (n3ds_exefs_find(t, read, user, ".code", &off, &size))
        return fail(err, errlen, "The game's code is missing (no .code in its ExeFS).");
    u64 total = ((u64)t->text.pages + t->ro.pages + t->data.pages) * 4096;
    if (total > 0x10000000u || size > total + 0x1000)
        return fail(err, errlen, "The game's code sizes don't make sense.");
    u32 cap = (u32)total > size ? (u32)total : size;
    u8 *buf = calloc(1, cap);
    if (!buf) return fail(err, errlen, "Out of memory loading the game's code.");
    if (read(user, off, buf, size)) {
        free(buf);
        return fail(err, errlen, "Couldn't read the game's code.");
    }
    u32 n = size;
    if (compressed) {
        n = n3ds_blz_size(buf, size);
        if (!n || n > cap || !n3ds_blz_decompress(buf, size, cap)) {
            free(buf);
            return fail(err, errlen, "The game's code is damaged (it doesn't decompress).");
        }
    }
    /* text, ro and data are stored back to back, each padded to whole pages */
    u64 need = ((u64)t->text.pages + t->ro.pages) * 4096 + t->data.size;
    if (n < need) {
        free(buf);
        return fail(err, errlen, "The game's code is shorter than its header says.");
    }
    if (n < total) memset(buf + n, 0, total - n);
    t->code = buf;
    t->code_size = (u32)total;
    return 0;
}

static int load_ncch(n3ds_title *t, n3ds_read_fn read, void *user, u64 base, u64 file_size,
                     char *err, size_t errlen) {
    u8 h[0x200];
    if (read(user, base, h, sizeof h) || memcmp(h + 0x100, "NCCH", 4))
        return fail(err, errlen, "This isn't a 3DS game image (no NCCH header).");
    const u8 *flags = h + 0x188;
    if (!(flags[7] & 0x04))
        return fail(err, errlen, "This game image is encrypted. Spark Play needs a decrypted "
                                 "dump (the console's keys can't be shipped).");
    if (!(flags[5] & 0x02))
        return fail(err, errlen, "This NCCH has no program in it (it's a data archive).");
    u64 unit = 0x200ull << (flags[6] & 0xF);

    t->ncch_offset = base;
    t->program_id = le64(h + 0x118);
    copy_str(t->product_code, h + 0x150, 16);
    t->exefs_offset = base + le32(h + 0x1A0) * unit;
    t->exefs_size = le32(h + 0x1A4) * unit;
    t->romfs_offset = base + le32(h + 0x1B0) * unit;
    t->romfs_size = le32(h + 0x1B4) * unit;
    if (!t->romfs_size) t->romfs_offset = 0;
    if (!t->exefs_size || t->exefs_offset + t->exefs_size > file_size ||
        (t->romfs_size && t->romfs_offset + t->romfs_size > file_size))
        return fail(err, errlen, "The game image is cut short (the file is incomplete).");

    if (le32(h + 0x180) < 0x400)
        return fail(err, errlen, "This NCCH has no extended header.");
    u8 *e = malloc(0x400);
    if (!e) return fail(err, errlen, "Out of memory.");
    int r = read(user, base + 0x200, e, 0x400);
    if (!r && load_exheader(t, e)) r = -1;
    int compressed = e[0x0D] & 1;
    free(e);
    if (r) return fail(err, errlen, "The game's extended header is damaged.");
    return load_code(t, read, user, compressed, err, errlen);
}

int n3ds_load(n3ds_title *t, n3ds_read_fn read, void *user, u64 file_size,
              char *err, size_t errlen) {
    memset(t, 0, sizeof *t);
    u8 h[0x200];
    if (file_size < 0x400 || read(user, 0, h, sizeof h))
        return fail(err, errlen, "The file is too small to be a 3DS game.");
    if (!memcmp(h + 0x100, "NCCH", 4))
        return load_ncch(t, read, user, 0, file_size, err, errlen);   /* .cxi */
    if (memcmp(h + 0x100, "NCSD", 4))
        return fail(err, errlen, "This isn't a 3DS game image (.3ds or .cxi).");
    /* CCI: partition 0 is the game; the others are the manual, the download play child
     * and update data */
    u64 unit = 0x200ull << (h[0x188 + 6] & 0xF);
    u64 off = le32(h + 0x120) * unit, len = le32(h + 0x124) * unit;
    if (!len || off + len > file_size)
        return fail(err, errlen, "The game image is cut short (the file is incomplete).");
    if (load_ncch(t, read, user, off, file_size, err, errlen)) {
        n3ds_title_free(t);
        return -1;
    }
    return 0;
}

void n3ds_title_free(n3ds_title *t) {
    free(t->code);
    t->code = NULL;
    t->code_size = 0;
}

/* ───────────────────────── RomFS ───────────────────────── */

/* The RomFS is an IVFC hash tree; the files are in its level 3, which starts after the
 * 0x60-byte IVFC header and the master hash, aligned to level 3's block size. Level 3
 * starts with a header of offsets (from level 3's start) to the directory and file
 * metadata tables and to the file data. */
int n3ds_romfs_open(n3ds_romfs *fs, const n3ds_title *t, n3ds_read_fn read, void *user,
                    char *err, size_t errlen) {
    memset(fs, 0, sizeof *fs);
    if (!t->romfs_size) return fail(err, errlen, "This game has no RomFS.");
    u8 h[0x60];
    if (read(user, t->romfs_offset, h, sizeof h) || memcmp(h, "IVFC", 4) ||
        le32(h + 4) != 0x10000)
        return fail(err, errlen, "The game's RomFS is damaged (no IVFC header).");
    u32 master = le32(h + 0x08), l3_log2 = le32(h + 0x4C);
    if (l3_log2 < 4 || l3_log2 > 24) return fail(err, errlen, "The game's RomFS is damaged.");
    u64 bs = 1ull << l3_log2;
    u64 l3 = (0x60 + (u64)master + bs - 1) & ~(bs - 1);
    if (l3 + 0x28 > t->romfs_size) return fail(err, errlen, "The game's RomFS is damaged.");
    fs->base = t->romfs_offset + l3;

    u8 l3h[0x28];
    if (read(user, fs->base, l3h, sizeof l3h) || le32(l3h) != 0x28)
        return fail(err, errlen, "The game's RomFS is damaged (bad level 3 header).");
    u32 dm_off = le32(l3h + 0x0C), dm_size = le32(l3h + 0x10);
    u32 fm_off = le32(l3h + 0x1C), fm_size = le32(l3h + 0x20);
    fs->data_offset = fs->base + le32(l3h + 0x24);
    u64 avail = t->romfs_size - l3;
    if ((u64)dm_off + dm_size > avail || (u64)fm_off + fm_size > avail ||
        dm_size < 0x18 || dm_size > 0x4000000 || fm_size > 0x4000000)
        return fail(err, errlen, "The game's RomFS is damaged (bad tables).");
    fs->dir_meta = malloc(dm_size);
    fs->file_meta = malloc(fm_size ? fm_size : 1);
    fs->dir_meta_size = dm_size;
    fs->file_meta_size = fm_size;
    if (!fs->dir_meta || !fs->file_meta ||
        read(user, fs->base + dm_off, fs->dir_meta, dm_size) ||
        (fm_size && read(user, fs->base + fm_off, fs->file_meta, fm_size))) {
        n3ds_romfs_close(fs);
        return fail(err, errlen, "Couldn't read the game's RomFS.");
    }
    return 0;
}

void n3ds_romfs_close(n3ds_romfs *fs) {
    free(fs->dir_meta);
    free(fs->file_meta);
    fs->dir_meta = fs->file_meta = NULL;
}

/* Directory entry: parent, next sibling, first child dir, first file, next in hash
 * bucket, name length (bytes), name. File entry: parent, next sibling, data offset (u64),
 * size (u64), next in hash bucket, name length, name. */
int n3ds_romfs_dir_at(const n3ds_romfs *fs, u32 at, n3ds_romfs_dir *d) {
    if (at > fs->dir_meta_size || fs->dir_meta_size - at < 0x18) return -1;
    const u8 *p = fs->dir_meta + at;
    u32 nl = le32(p + 0x14);
    if ((nl & 1) || nl > fs->dir_meta_size - at - 0x18) return -1;
    d->parent = le32(p);
    d->next_sibling = le32(p + 4);
    d->first_child_dir = le32(p + 8);
    d->first_file = le32(p + 12);
    d->name = (const u16 *)(p + 0x18);
    d->name_len = nl / 2;
    return 0;
}

int n3ds_romfs_file_at(const n3ds_romfs *fs, u32 at, n3ds_romfs_file *f) {
    if (at > fs->file_meta_size || fs->file_meta_size - at < 0x20) return -1;
    const u8 *p = fs->file_meta + at;
    u32 nl = le32(p + 0x1C);
    if ((nl & 1) || nl > fs->file_meta_size - at - 0x20) return -1;
    f->parent = le32(p);
    f->next_sibling = le32(p + 4);
    f->offset = fs->data_offset + le64(p + 8);
    f->size = le64(p + 16);
    f->name = (const u16 *)(p + 0x20);
    f->name_len = nl / 2;
    return 0;
}

static int name_eq(const u16 *a, u32 alen, const u16 *b, u32 blen) {
    if (alen != blen) return 0;
    for (u32 i = 0; i < alen; i++) {
        u16 x;   /* names in the table may be unaligned only in theory; read bytewise */
        memcpy(&x, a + i, 2);
        if (x != b[i]) return 0;
    }
    return 1;
}

/* Walks the tree by sibling lists (no hash tables needed; directories are small). A
 * bound on the steps keeps a damaged table with a loop from hanging. */
int n3ds_romfs_find(const n3ds_romfs *fs, const u16 *path, u32 len, u64 *off, u64 *size) {
    u32 dir = 0, i = 0, steps = 0;
    while (i < len && path[i] == '/') i++;
    while (i < len) {
        u32 s = i;
        while (i < len && path[i] != '/') i++;
        const u16 *comp = path + s;
        u32 clen = i - s;
        while (i < len && path[i] == '/') i++;
        n3ds_romfs_dir d;
        if (n3ds_romfs_dir_at(fs, dir, &d)) return -1;
        if (i >= len) {   /* last component: a file */
            for (u32 at = d.first_file; at != N3DS_ROMFS_NONE; ) {
                n3ds_romfs_file f;
                if (++steps > 1000000 || n3ds_romfs_file_at(fs, at, &f)) return -1;
                if (name_eq(f.name, f.name_len, comp, clen)) {
                    *off = f.offset;
                    *size = f.size;
                    return 0;
                }
                at = f.next_sibling;
            }
            return -1;
        }
        u32 at = d.first_child_dir;
        for (;;) {
            n3ds_romfs_dir c;
            if (at == N3DS_ROMFS_NONE || ++steps > 1000000 || n3ds_romfs_dir_at(fs, at, &c))
                return -1;
            if (name_eq(c.name, c.name_len, comp, clen)) break;
            at = c.next_sibling;
        }
        dir = at;
    }
    return -1;
}

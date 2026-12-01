/* Spark Play 3DS core: reading a game image.
 *
 * Takes a .3ds (CCI/NCSD) or .cxi (a bare NCCH) and gives what the kernel needs to start
 * the game: the code (decompressed), where its segments go, the stack and BSS sizes, the
 * services and kernel capabilities it may use, and where its RomFS is. Only decrypted
 * images are supported (the NCCH "no crypto" flag): the console's keys aren't something
 * Spark Play can ship.
 *
 * The image is read through a callback, so a 4 GB game is never loaded whole.
 *
 * Formats as documented on 3dbrew (NCSD, NCCH, NCCH/Extended Header, ExeFS, RomFS). */
#ifndef N3DS_LOADER_H
#define N3DS_LOADER_H

#include "arm11.h"

/* Reads len bytes at off. Returns 0 on success. */
typedef int (*n3ds_read_fn)(void *user, u64 off, void *buf, u32 len);

typedef struct {
    u32 addr;        /* virtual address */
    u32 pages;       /* size of its memory region, in 4 KB pages */
    u32 size;        /* bytes of code/data in the image */
} n3ds_segment;

#define N3DS_MAX_SERVICES 34
#define N3DS_KERNEL_CAPS 28

typedef struct {
    u64 program_id;
    char product_code[17];       /* e.g. "CTR-P-AJRE" */
    char title[9];               /* the ExHeader's short name */
    u16 remaster_version;

    n3ds_segment text, ro, data;
    u32 bss_size;
    u32 stack_size;

    /* ACI: ARM11 local system capabilities */
    u8 priority;
    u8 ideal_cpu;                /* flag0 bits 0-1 */
    u8 affinity_mask;            /* flag0 bits 2-3 */
    u8 system_mode;              /* flag0 bits 4-7 (Old 3DS memory layout) */
    u8 new3ds_mode;              /* flag2 bits 0-3 (New 3DS memory layout) */
    u8 enable_l2_cache, cpu_804mhz; /* flag1 bits 0, 1 (New 3DS) */
    u8 resource_category;
    u64 extdata_id;
    u64 save_size;
    char services[N3DS_MAX_SERVICES][9];
    int service_count;
    u32 kernel_caps[N3DS_KERNEL_CAPS];

    /* The code: text, ro and data back to back, each padded to whole pages (the size of
     * this buffer is (text.pages + ro.pages + data.pages) * 4096). malloc'd. */
    u8 *code;
    u32 code_size;

    /* Where things are in the image (absolute offsets; 0 size = not there) */
    u64 ncch_offset;
    u64 exefs_offset, exefs_size;
    u64 romfs_offset, romfs_size;    /* the whole RomFS (IVFC) region */
} n3ds_title;

/* Returns 0 on success; otherwise fills err (a sentence a user can read) and returns -1.
 * file_size is the image's size in bytes. */
int n3ds_load(n3ds_title *t, n3ds_read_fn read, void *user, u64 file_size,
              char *err, size_t errlen);
void n3ds_title_free(n3ds_title *t);

/* An ExeFS file by name ("icon", "banner", "logo", ".code"); returns its absolute offset
 * and size, or -1 if there is none. The data is as stored (".code" may be compressed). */
int n3ds_exefs_find(const n3ds_title *t, n3ds_read_fn read, void *user, const char *name,
                    u64 *off, u32 *size);

/* Decompresses ExeFS .code ("backwards LZ77"): in place in buf, which must hold
 * n3ds_blz_size(buf, in_size) bytes. Returns the decompressed size, or 0 if the data is
 * broken. */
u32 n3ds_blz_size(const u8 *buf, u32 in_size);
u32 n3ds_blz_decompress(u8 *buf, u32 in_size, u32 buf_size);

/* ───────────────────────── RomFS ───────────────────────── */

typedef struct {
    u64 base;                 /* absolute offset of the level 3 partition */
    u8 *dir_meta, *file_meta; /* metadata tables (malloc'd) */
    u32 dir_meta_size, file_meta_size;
    u64 data_offset;          /* absolute offset of file data */
} n3ds_romfs;

int n3ds_romfs_open(n3ds_romfs *fs, const n3ds_title *t, n3ds_read_fn read, void *user,
                    char *err, size_t errlen);
void n3ds_romfs_close(n3ds_romfs *fs);

/* Finds a file by path (UTF-16, '/' separated, a leading '/' is allowed). Returns 0 and
 * the file's absolute offset and size, or -1. */
int n3ds_romfs_find(const n3ds_romfs *fs, const u16 *path, u32 path_len, u64 *off, u64 *size);

/* Directories and files by metadata offset, for walking the tree. The root directory is
 * at offset 0; N3DS_ROMFS_NONE ends a list. Names are UTF-16 (not terminated). */
#define N3DS_ROMFS_NONE 0xFFFFFFFFu
typedef struct {
    u32 parent, next_sibling, first_child_dir, first_file;
    const u16 *name;
    u32 name_len;           /* in UTF-16 units */
} n3ds_romfs_dir;
typedef struct {
    u32 parent, next_sibling;
    u64 offset, size;       /* absolute offset in the image */
    const u16 *name;
    u32 name_len;
} n3ds_romfs_file;
int n3ds_romfs_dir_at(const n3ds_romfs *fs, u32 meta_off, n3ds_romfs_dir *d);
int n3ds_romfs_file_at(const n3ds_romfs *fs, u32 meta_off, n3ds_romfs_file *f);

#endif

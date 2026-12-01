/* Prints what the 3DS loader reads from a game image, and checks it:
 *   - the code decompresses to exactly the size the ExHeader gives
 *   - every file in the RomFS tree can be found again by its path, at the same place
 *
 *   build/n3ds_info game.3ds [-c code.bin] [-l] [-x /romfs/path out]
 *   (-l lists the RomFS files, -x copies one out)
 *
 * Exits 1 if anything doesn't check out. */
#define _FILE_OFFSET_BITS 64
#include "n3ds/loader.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int read_file(void *user, u64 off, void *buf, u32 len) {
    FILE *f = user;
    if (fseeko(f, (off_t)off, SEEK_SET)) return -1;
    return fread(buf, 1, len, f) == len ? 0 : -1;
}

typedef struct {
    const n3ds_romfs *fs;
    FILE *f;
    int list;
    u32 dirs, files, bad;
    u64 bytes;
    u16 path[1024];
} walk_state;

static void print_path(const u16 *p, u32 n) {
    for (u32 i = 0; i < n; i++) putchar(p[i] < 0x80 ? (int)p[i] : '?');
}

static void walk(walk_state *w, u32 dir_at, u32 plen, int depth) {
    n3ds_romfs_dir d;
    if (depth > 64 || n3ds_romfs_dir_at(w->fs, dir_at, &d)) {
        w->bad++;
        return;
    }
    w->dirs++;
    for (u32 at = d.first_file; at != N3DS_ROMFS_NONE; ) {
        n3ds_romfs_file f;
        if (n3ds_romfs_file_at(w->fs, at, &f) || f.parent != dir_at) {
            w->bad++;
            return;
        }
        u32 n = plen;
        if (n + 1 + f.name_len > 1024) { w->bad++; return; }
        w->path[n++] = '/';
        memcpy(w->path + n, f.name, f.name_len * 2);
        n += f.name_len;
        u64 off, size;
        if (n3ds_romfs_find(w->fs, w->path, n, &off, &size) || off != f.offset ||
            size != f.size) {
            printf("  NOT FOUND AGAIN: ");
            print_path(w->path, n);
            putchar('\n');
            w->bad++;
        }
        if (w->list) {
            u8 magic[4] = {0};
            if (f.size >= 4) read_file(w->f, f.offset, magic, 4);
            printf("  %10llu  %c%c%c%c  ", (unsigned long long)f.size,
                   magic[0] >= 0x20 && magic[0] < 0x7F ? magic[0] : '.',
                   magic[1] >= 0x20 && magic[1] < 0x7F ? magic[1] : '.',
                   magic[2] >= 0x20 && magic[2] < 0x7F ? magic[2] : '.',
                   magic[3] >= 0x20 && magic[3] < 0x7F ? magic[3] : '.');
            print_path(w->path, n);
            putchar('\n');
        }
        w->files++;
        w->bytes += f.size;
        at = f.next_sibling;
    }
    for (u32 at = d.first_child_dir; at != N3DS_ROMFS_NONE; ) {
        n3ds_romfs_dir c;
        if (n3ds_romfs_dir_at(w->fs, at, &c) || c.parent != dir_at) {
            w->bad++;
            return;
        }
        u32 n = plen;
        if (n + 1 + c.name_len > 1024) { w->bad++; return; }
        w->path[n++] = '/';
        memcpy(w->path + n, c.name, c.name_len * 2);
        walk(w, at, n + c.name_len, depth + 1);
        at = c.next_sibling;
    }
}

/* Copies the RomFS file at path (ASCII) to out */
static int extract(const n3ds_romfs *fs, FILE *f, const char *path, const char *out) {
    u16 p[1024];
    u32 n = 0;
    while (path[n] && n < 1024) { p[n] = (u8)path[n]; n++; }
    u64 off, size;
    if (n3ds_romfs_find(fs, p, n, &off, &size)) {
        printf("%s: not in the RomFS\n", path);
        return 1;
    }
    FILE *o = fopen(out, "wb");
    if (!o) { perror(out); return 1; }
    u8 buf[65536];
    int bad = 0;
    for (u64 at = 0; at < size && !bad; ) {
        u32 len = size - at < sizeof buf ? (u32)(size - at) : (u32)sizeof buf;
        bad = read_file(f, off + at, buf, len) || fwrite(buf, 1, len, o) != len;
        at += len;
    }
    if (fclose(o) || bad) { printf("%s: couldn't copy it out\n", path); return 1; }
    printf("%s: %llu bytes to %s\n", path, (unsigned long long)size, out);
    return 0;
}

int main(int argc, char **argv) {
    const char *path = NULL, *code_out = NULL, *x_path = NULL, *x_out = NULL;
    int list = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-c") && i + 1 < argc) code_out = argv[++i];
        else if (!strcmp(argv[i], "-l")) list = 1;
        else if (!strcmp(argv[i], "-x") && i + 2 < argc) {
            x_path = argv[++i];
            x_out = argv[++i];
        }
        else path = argv[i];
    }
    if (!path) {
        fprintf(stderr, "usage: n3ds_info game.3ds [-c code.bin] [-l] [-x /romfs/path out]\n");
        return 2;
    }
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); return 2; }
    fseeko(f, 0, SEEK_END);
    u64 size = (u64)ftello(f);

    n3ds_title t;
    char err[256];
    if (n3ds_load(&t, read_file, f, size, err, sizeof err)) {
        printf("error: %s\n", err);
        fclose(f);
        return 1;
    }
    int bad = 0;
    printf("%s  %016llx  \"%s\"  remaster %u\n", t.product_code,
           (unsigned long long)t.program_id, t.title, t.remaster_version);
    printf("text %08x %5x pages %8x bytes\n", t.text.addr, t.text.pages, t.text.size);
    printf("ro   %08x %5x pages %8x bytes\n", t.ro.addr, t.ro.pages, t.ro.size);
    printf("data %08x %5x pages %8x bytes  bss %x  stack %x\n", t.data.addr, t.data.pages,
           t.data.size, t.bss_size, t.stack_size);
    printf("priority %u  cpu %u  affinity %u  system mode %u  new3ds mode %u  l2 %u  804mhz %u  "
           "category %u\n", t.priority, t.ideal_cpu, t.affinity_mask, t.system_mode,
           t.new3ds_mode, t.enable_l2_cache, t.cpu_804mhz, t.resource_category);
    printf("extdata %llx  save %llu bytes\n", (unsigned long long)t.extdata_id,
           (unsigned long long)t.save_size);
    printf("services (%d):", t.service_count);
    for (int i = 0; i < t.service_count; i++) printf(" %s", t.services[i]);
    printf("\nkernel caps:");
    for (int i = 0; i < N3DS_KERNEL_CAPS; i++)
        if (t.kernel_caps[i] != 0xFFFFFFFFu) printf(" %08x", t.kernel_caps[i]);
    printf("\n");

    /* The segments are contiguous in the code buffer, so the text segment's start must
     * line up with the ro segment's address etc. */
    if (t.ro.addr != t.text.addr + t.text.pages * 4096u ||
        t.data.addr != t.ro.addr + t.ro.pages * 4096u) {
        printf("  note: segments aren't back to back in memory\n");
    }
    u32 first = t.code[0] | t.code[1] << 8 | t.code[2] << 16 | (u32)t.code[3] << 24;
    printf("code %x bytes, first word %08x\n", t.code_size, first);

    u64 eo;
    u32 es;
    if (n3ds_exefs_find(&t, read_file, f, ".code", &eo, &es)) {
        printf("  .code not found again\n");
        bad++;
    }
    printf("exefs %llx (+%llx)  .code at %llx (%x bytes stored)\n",
           (unsigned long long)t.exefs_offset, (unsigned long long)t.exefs_size,
           (unsigned long long)eo, es);

    if (code_out) {
        FILE *o = fopen(code_out, "wb");
        if (!o || fwrite(t.code, 1, t.code_size, o) != t.code_size) {
            perror(code_out);
            bad++;
        }
        if (o) fclose(o);
    }

    if (t.romfs_size) {
        n3ds_romfs fs;
        if (n3ds_romfs_open(&fs, &t, read_file, f, err, sizeof err)) {
            printf("romfs error: %s\n", err);
            bad++;
        } else {
            walk_state *w = calloc(1, sizeof *w);
            w->fs = &fs;
            w->f = f;
            w->list = list;
            walk(w, 0, 0, 0);
            printf("romfs %llx (+%llx): %u dirs, %u files, %llu bytes%s\n",
                   (unsigned long long)t.romfs_offset, (unsigned long long)t.romfs_size,
                   w->dirs, w->files, (unsigned long long)w->bytes,
                   w->bad ? "  BROKEN" : "");
            bad += w->bad;
            free(w);
            if (x_path) bad += extract(&fs, f, x_path, x_out);
            n3ds_romfs_close(&fs);
        }
    } else {
        printf("no romfs\n");
    }
    n3ds_title_free(&t);
    fclose(f);
    return bad ? 1 : 0;
}

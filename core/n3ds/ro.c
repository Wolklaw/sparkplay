/* Spark Play 3DS core: ldr:ro, the loader for code modules.
 *
 * Big games split their code into modules (CRO files, from the game's RomFS) that they
 * load while they run, and a table of the main program's own exports and imports
 * (static.crs). The game reads a module into a buffer on its heap and asks ldr:ro to
 * load it: the buffer gets mapped at the address the game chose, the offsets in the
 * module's header and tables become addresses, its own pointers get fixed up, and the
 * symbols it imports get bound to the modules that export them (and the other way
 * around: a module loaded later binds what the earlier ones were missing).
 *
 * The layout follows the public format description (3dbrew, "CRO0"). All little-endian:
 *   0x080 "CRO0", then u32 fields to 0x138: name, next, previous, file size, bss size,
 *         two unknown, control object, OnLoad, OnExit, OnUnresolved (segment tags),
 *         then offset/size or offset/count pairs: code, data, module name, segments,
 *         named exports, indexed exports, export strings, export tree, import modules,
 *         import patches, named imports, indexed imports, anonymous imports, import
 *         strings, an unknown table, relocations, another unknown table
 *   segment     offset, size, type (0 code, 1 read-only data, 2 data, 3 bss)
 *   segment tag low 4 bits the segment, the rest (>> 4) an offset into it
 *   patch       target tag, type, segment (relocations) or "last one" (imports), two
 *               bytes, addend; 12 bytes
 *   named export          name, tag
 *   import module         name, indexed imports offset and count, anonymous ones too
 *   named import          name, patch list
 *   indexed import        export index, patch list
 *   anonymous import      tag, patch list
 * static.crs has the same layout with segments that are already addresses. */
#include "n3ds.h"
#include <stdlib.h>
#include <string.h>

enum {
    H_NAME = 0x84, H_NEXT = 0x88, H_PREV = 0x8C, H_ONUNRES = 0xAC, H_DATA_SIZE = 0xBC,
    H_SEG = 0xC8, H_NEXP = 0xD0, H_IEXP = 0xD8, H_IMPMOD = 0xF0, H_NIMP = 0x100,
    H_RELOC = 0x128, H_END = 0x138,
};
/* header fields that are offsets into the file and become addresses */
static const u16 header_offsets[] = {0x84, 0xB0, 0xB8, 0xC0, 0xC8, 0xD0, 0xD8, 0xE0, 0xE8,
                                     0xF0, 0xF8, 0x100, 0x108, 0x110, 0x118, 0x120, 0x128, 0x130};
#define MAX_CHAIN 0x100000   /* longest patch list we follow */
#define NONE 0xFFFFFFFFu

static u32 rd(n3ds *s, u32 va) {
    u32 v = 0;
    mem_copy_in(s, &v, va, 4);
    return v;
}

static void wr(n3ds *s, u32 va, u32 v) { mem_copy_out(s, va, &v, 4); }

static void rd_str(n3ds *s, u32 va, char *out, u32 room) {
    u32 n = 0;
    for (; n + 1 < room; n++) {
        u8 c = 0;
        if (mem_copy_in(s, &c, va + n, 1) != 1 || !c) break;
        out[n] = (char)c;
    }
    out[n] = 0;
}

static u32 hdr(n3ds *s, const n3ds_ro_mod *m, u32 field) { return rd(s, m->va + field); }

/* The address a segment tag of a loaded module stands for, 0 if it's no good */
static u32 tag_addr(n3ds *s, const n3ds_ro_mod *m, u32 tag) {
    u32 seg = tag & 0xF, nseg = hdr(s, m, H_SEG + 4);
    if (tag == NONE || seg >= nseg) return 0;
    u32 at = hdr(s, m, H_SEG) + seg * 12;
    u32 off = tag >> 4, size = rd(s, at + 4);
    if (off > size) return 0;
    return rd(s, at) + off;
}

/* ───────────── patches ───────────── */

static void patch(n3ds *s, u32 at, u8 type, u32 value) {
    switch (type) {
    case 0: return;                          /* none */
    case 2: case 38:                         /* ABS32, TARGET1 */
        wr(s, at, value);
        return;
    case 3:                                  /* REL32 */
        wr(s, at, value - at);
        return;
    case 42: {                               /* PREL31 */
        u32 old = rd(s, at);
        wr(s, at, (old & 0x80000000u) | ((value - at) & 0x7FFFFFFFu));
        return;
    }
    case 28: case 29: {                      /* CALL, JUMP24: an ARM B or BL */
        u32 old = rd(s, at);
        s32 d = (s32)((value & ~1u) - (at + 8));
        u32 ins = (old & 0xFF000000u) | ((u32)(d >> 2) & 0xFFFFFF);
        if (type == 28 && (value & 1))       /* BL to Thumb code becomes BLX */
            ins = 0xFA000000u | ((u32)(d >> 2) & 0xFFFFFF) | (u32)((d >> 1) & 1) << 24;
        wr(s, at, ins);
        return;
    }
    case 10: {                               /* THM_CALL: a Thumb BL pair */
        u32 old = rd(s, at);
        s32 d = (s32)((value & ~1u) - (at + 4));
        u32 hi = 0xF000 | ((u32)(d >> 12) & 0x7FF);
        u32 lo = (old >> 16 & 0xE800) | ((u32)(d >> 1) & 0x7FF);
        if (!(value & 1)) {                  /* to ARM code: BLX, word aligned */
            d = (s32)((value & ~3u) - ((at + 4) & ~3u));
            hi = 0xF000 | ((u32)(d >> 12) & 0x7FF);
            lo = 0xE800 | ((u32)(d >> 1) & 0x7FE);
        } else {
            lo = 0xF800 | ((u32)(d >> 1) & 0x7FF);
        }
        wr(s, at, hi | lo << 16);
        return;
    }
    }
    n3ds_log(s, "ldr:ro: patch type %u not handled", type);
}

/* Applies one import patch list of module m (it ends at the entry marked last). The
 * list's first entry records in byte 6 whether a module exported the symbol: games check
 * that before they start a module and stop if any import is still unresolved. */
static void patch_list(n3ds *s, const n3ds_ro_mod *m, u32 list, u32 value, int resolved) {
    u8 flag = resolved ? 1 : 0;
    mem_copy_out(s, list + 6, &flag, 1);
    for (u32 i = 0; i < MAX_CHAIN; i++, list += 12) {
        u8 e[12];
        if (mem_copy_in(s, e, list, 12) != 12) return;
        u32 target_tag, addend;
        memcpy(&target_tag, e, 4);
        memcpy(&addend, e + 8, 4);
        u32 at = tag_addr(s, m, target_tag);
        if (at) patch(s, at, e[4], value + addend);
        if (e[5]) return;
    }
}

/* What an import that nothing exports gets bound to: the module's OnUnresolved, or the
 * main program's */
static u32 unresolved(n3ds *s, const n3ds_ro_mod *m) {
    u32 a = tag_addr(s, m, hdr(s, m, H_ONUNRES));
    if (!a && s->ro.count) a = tag_addr(s, &s->ro.mods[0], hdr(s, &s->ro.mods[0], H_ONUNRES));
    return a;
}

/* The module's own pointers: each relocation adds a segment's address */
static void relocate(n3ds *s, const n3ds_ro_mod *m) {
    u32 at = hdr(s, m, H_RELOC), n = hdr(s, m, H_RELOC + 4);
    u32 nseg = hdr(s, m, H_SEG + 4), segs = hdr(s, m, H_SEG);
    for (u32 i = 0; i < n && i < MAX_CHAIN; i++, at += 12) {
        u8 e[12];
        if (mem_copy_in(s, e, at, 12) != 12) return;
        u32 target_tag, addend;
        memcpy(&target_tag, e, 4);
        memcpy(&addend, e + 8, 4);
        u32 target = tag_addr(s, m, target_tag);
        if (!target || e[5] >= nseg) continue;
        patch(s, target, e[4], rd(s, segs + e[5] * 12) + addend);
    }
}

/* ───────────── the modules ───────────── */

/* Longest symbol name compared whole (mangled C++ names run to a few hundred) */
#define NAME_MAX_LEN 2048

static int sym_cmp(const void *a, const void *b) {
    return strcmp(((const n3ds_ro_sym *)a)->name, ((const n3ds_ro_sym *)b)->name);
}

static void forget_syms(n3ds_ro_mod *m) {
    free(m->syms);
    free(m->strs);
    m->syms = NULL;
    m->strs = NULL;
    m->nsyms = 0;
}

/* Reads a loaded module's named exports into a sorted table, to bind names fast. Names
 * are kept whole: C++ overloads differ only at the end of names that run past 128. */
static void read_syms(n3ds *s, n3ds_ro_mod *m) {
    forget_syms(m);
    u32 at = hdr(s, m, H_NEXP), n = hdr(s, m, H_NEXP + 4);
    if (!n || n > 0x10000) return;
    m->syms = calloc(n, sizeof *m->syms);
    u32 *offs = calloc(n, sizeof *offs);
    size_t used = 0, room = (size_t)n * 64;
    m->strs = malloc(room);
    if (!m->syms || !offs || !m->strs) {
        free(offs);
        forget_syms(m);
        return;
    }
    char name[NAME_MAX_LEN];
    for (u32 i = 0; i < n; i++) {
        rd_str(s, rd(s, at + i * 8), name, sizeof name);
        size_t len = strlen(name) + 1;
        if (used + len > room) {
            while (used + len > room) room *= 2;
            char *grown = realloc(m->strs, room);
            if (!grown) {
                free(offs);
                forget_syms(m);
                return;
            }
            m->strs = grown;
        }
        memcpy(m->strs + used, name, len);
        offs[i] = (u32)used;
        used += len;
        m->syms[i].addr = tag_addr(s, m, rd(s, at + i * 8 + 4));
    }
    for (u32 i = 0; i < n; i++) m->syms[i].name = m->strs + offs[i];
    free(offs);
    m->nsyms = (int)n;
    qsort(m->syms, (size_t)m->nsyms, sizeof *m->syms, sym_cmp);
}

static u32 find_sym(const n3ds_ro_mod *m, const char *name) {
    if (!m->syms) return 0;
    n3ds_ro_sym key = {name, 0};
    const n3ds_ro_sym *e = bsearch(&key, m->syms, (size_t)m->nsyms, sizeof key, sym_cmp);
    return e ? e->addr : 0;
}

/* A named symbol from any linked module but skip, 0 if none has it */
static u32 find_named(n3ds *s, const char *name, const n3ds_ro_mod *skip) {
    for (int i = 0; i < s->ro.count; i++) {
        const n3ds_ro_mod *e = &s->ro.mods[i];
        if (e == skip || !e->linked) continue;
        u32 a = find_sym(e, name);
        if (a) return a;
    }
    return 0;
}

static n3ds_ro_mod *find_module(n3ds *s, const char *name, const n3ds_ro_mod *skip) {
    for (int i = 0; i < s->ro.count; i++) {
        n3ds_ro_mod *e = &s->ro.mods[i];
        if (e != skip && e->linked && !strcmp(e->name, name)) return e;
    }
    return NULL;
}

/* Binds what module m imports from exporter (NULL = nobody: OnUnresolved). If only is
 * set, just the imports from that module. */
static void bind_module_imports(n3ds *s, const n3ds_ro_mod *m, const n3ds_ro_mod *only,
                                const n3ds_ro_mod *skip) {
    u32 at = hdr(s, m, H_IMPMOD), n = hdr(s, m, H_IMPMOD + 4);
    u32 fallback = unresolved(s, m);
    for (u32 i = 0; i < n && i < 0x10000; i++, at += 20) {
        u32 e[5];
        if (mem_copy_in(s, e, at, 20) != 20) return;
        char name[64];
        rd_str(s, e[0], name, sizeof name);
        const n3ds_ro_mod *x;
        if (only) {
            if (strcmp(only->name, name)) continue;
            x = only->linked && only != skip ? only : NULL;
        } else {
            x = find_module(s, name, skip);
        }
        for (u32 k = 0; k < e[2] && k < MAX_CHAIN; k++) {   /* by export index */
            u32 idx = rd(s, e[1] + k * 8), list = rd(s, e[1] + k * 8 + 4);
            u32 v = 0;
            if (x && idx < hdr(s, x, H_IEXP + 4)) v = tag_addr(s, x, rd(s, hdr(s, x, H_IEXP) + idx * 4));
            if (!v && x && s->trace) n3ds_log(s, "ldr:ro: %s: %s export %u missing", m->name, name, idx);
            patch_list(s, m, list, v ? v : fallback, v != 0);
        }
        for (u32 k = 0; k < e[4] && k < MAX_CHAIN; k++) {   /* by segment tag */
            u32 tag = rd(s, e[3] + k * 8), list = rd(s, e[3] + k * 8 + 4);
            u32 v = x ? tag_addr(s, x, tag) : 0;
            if (!v && x && s->trace) n3ds_log(s, "ldr:ro: %s: %s tag %08x missing", m->name, name, tag);
            patch_list(s, m, list, v ? v : fallback, v != 0);
        }
    }
}

/* Binds module m's imports by name. If only is set, just the names that module has. */
static void bind_named_imports(n3ds *s, const n3ds_ro_mod *m, const n3ds_ro_mod *only,
                               const n3ds_ro_mod *skip) {
    u32 at = hdr(s, m, H_NIMP), n = hdr(s, m, H_NIMP + 4);
    u32 fallback = unresolved(s, m);
    for (u32 i = 0; i < n && i < MAX_CHAIN; i++, at += 8) {
        char name[NAME_MAX_LEN];
        rd_str(s, rd(s, at), name, sizeof name);
        if (only && !find_sym(only, name)) continue;
        u32 v = find_named(s, name, skip);
        if (!v && !only && s->trace) n3ds_log(s, "ldr:ro: %s: %s not exported (-> %08x)", m->name, name, fallback);
        patch_list(s, m, rd(s, at + 4), v ? v : fallback, v != 0);
    }
}

/* Module m joins: its imports get bound and the others bind theirs from it */
static void link_module(n3ds *s, n3ds_ro_mod *m) {
    m->linked = 1;
    bind_module_imports(s, m, NULL, NULL);
    bind_named_imports(s, m, NULL, NULL);
    for (int i = 0; i < s->ro.count; i++) {
        n3ds_ro_mod *e = &s->ro.mods[i];
        if (e == m || !e->linked) continue;
        bind_module_imports(s, e, m, NULL);
        bind_named_imports(s, e, m, NULL);
    }
}

/* Module m leaves: what the others imported from it goes back to OnUnresolved (or to
 * another module with the same name exported) */
static void unlink_module(n3ds *s, n3ds_ro_mod *m) {
    if (!m->linked) return;
    for (int i = 0; i < s->ro.count; i++) {
        n3ds_ro_mod *e = &s->ro.mods[i];
        if (e == m || !e->linked) continue;
        bind_module_imports(s, e, m, m);
        bind_named_imports(s, e, m, m);
    }
    m->linked = 0;
}

/* The chain of loaded modules in their headers, which the game walks itself: the main
 * table's next is the first module, each module's next the one after it, and the first
 * module's previous the last one */
static void write_chain(n3ds *s) {
    if (!s->ro.count) return;
    n3ds_ro_mod *mods = s->ro.mods;
    int n = s->ro.count;
    wr(s, mods[0].va + H_NEXT, n > 1 ? mods[1].va : 0);
    wr(s, mods[0].va + H_PREV, 0);
    for (int i = 1; i < n; i++) {
        wr(s, mods[i].va + H_NEXT, i + 1 < n ? mods[i + 1].va : 0);
        wr(s, mods[i].va + H_PREV, i == 1 ? mods[n - 1].va : mods[i - 1].va);
    }
}

/* Maps the game's buffer at va: the module's code region (pages stay the buffer's) */
static u32 map_module(n3ds *s, u32 va, u32 buf, u32 size) {
    if ((va | buf | size) & 0xFFF) return R_MISALIGNED_ADDRESS;
    if (!size || size > 0x4000000 || va < N3DS_CODE_VADDR || va + size > N3DS_HEAP_VADDR ||
        buf + size < buf)
        return R_INVALID_ADDRESS;
    for (u32 p = 0; p < size >> 12; p++) {
        u8 st = s->page_state[(buf >> 12) + p];
        if (s->page_state[(va >> 12) + p] != MS_FREE) return R_INVALID_COMBINATION;
        if (st != MS_PRIVATE && st != MS_CONTINUOUS) return R_INVALID_COMBINATION;
    }
    for (u32 p = 0; p < size >> 12; p++) {
        u32 sp = (buf >> 12) + p, dp = (va >> 12) + p;
        mem_set_page(s, dp, s->pt[sp]);
        s->page_state[dp] = MS_ALIAS_CODE;
        s->page_perm[dp] = MP_RX;
        s->page_state[sp] = MS_ALIASED;
    }
    return R_OK;
}

static void unmap_module(n3ds *s, const n3ds_ro_mod *m) {
    for (u32 p = 0; p < m->size >> 12; p++) {
        u32 sp = (m->buf >> 12) + p;
        if (s->page_state[sp] == MS_ALIASED)
            s->page_state[sp] = sp << 12 >= s->linear_base ? MS_CONTINUOUS : MS_PRIVATE;
    }
    mem_unmap(s, m->va, m->size);
}

/* The header's offsets become addresses (delta = the module's address) or back */
static void rebase_header(n3ds *s, const n3ds_ro_mod *m, u32 delta) {
    for (size_t i = 0; i < sizeof header_offsets / sizeof header_offsets[0]; i++)
        wr(s, m->va + header_offsets[i], hdr(s, m, header_offsets[i]) + delta);
}

static void add(n3ds *s, u32 at, u32 delta) { wr(s, at, rd(s, at) + delta); }

/* The offsets in the tables become addresses (delta = the module's address) or back
 * (delta = minus it). Call it while the header holds addresses. Segments of static.crs
 * are addresses already; a module's data and bss go to the buffers the game gave. */
static void rebase_tables(n3ds *s, n3ds_ro_mod *m, int crs, u32 data, u32 bss, u32 delta) {
    int back = delta != m->va;
    u32 at = hdr(s, m, H_SEG), n = hdr(s, m, H_SEG + 4);
    if (!back) m->nseg = 0;
    for (u32 i = 0; i < n && i < 16 && !crs; i++, at += 12) {
        u32 off = rd(s, at), type = rd(s, at + 8);
        if (back) {
            if (i < m->nseg) wr(s, at, m->seg_off[i]);
            continue;
        }
        if (i < 8) m->seg_off[m->nseg++] = off;
        if (type == 2) off = data;
        else if (type == 3) off = bss;
        else if (rd(s, at + 4)) off += m->va;
        wr(s, at, off);
    }
    at = hdr(s, m, H_NEXP);                                     /* named exports: name */
    for (u32 i = 0; i < hdr(s, m, H_NEXP + 4) && i < MAX_CHAIN; i++) add(s, at + i * 8, delta);
    at = hdr(s, m, H_IMPMOD);                    /* import modules: name and both tables */
    for (u32 i = 0; i < hdr(s, m, H_IMPMOD + 4) && i < MAX_CHAIN; i++) {
        add(s, at + i * 20, delta);
        add(s, at + i * 20 + 4, delta);
        add(s, at + i * 20 + 12, delta);
    }
    at = hdr(s, m, H_NIMP);                         /* named imports: name and patch list */
    for (u32 i = 0; i < hdr(s, m, H_NIMP + 4) && i < MAX_CHAIN; i++) {
        add(s, at + i * 8, delta);
        add(s, at + i * 8 + 4, delta);
    }
    for (u32 t = 0x108; t <= 0x110; t += 8) {       /* indexed, anonymous: patch list */
        at = hdr(s, m, t);
        for (u32 i = 0; i < hdr(s, m, t + 4) && i < MAX_CHAIN; i++) add(s, at + i * 8 + 4, delta);
    }
}

static void load_module(n3ds *s, n3ds_ro_mod *m, int crs, u32 data, u32 bss) {
    rebase_header(s, m, m->va);
    rebase_tables(s, m, crs, data, bss, m->va);
}

static void unload_module(n3ds *s, n3ds_ro_mod *m, int crs) {
    rebase_tables(s, m, crs, 0, 0, (u32)-m->va);
    rebase_header(s, m, (u32)-m->va);
    unmap_module(s, m);
}

static void drop(n3ds *s, int i) {
    n3ds_ro_mod *m = &s->ro.mods[i];
    forget_syms(m);
    memmove(m, m + 1, (size_t)(s->ro.count - i - 1) * sizeof *m);
    s->ro.count--;
    memset(&s->ro.mods[s->ro.count], 0, sizeof *m);
    write_chain(s);
}

static int module_at(n3ds *s, u32 va) {
    for (int i = 1; i < s->ro.count; i++)
        if (s->ro.mods[i].va == va) return i;
    return -1;
}

/* Checks the header of a module mapped at m->va fits its size; reads its name */
static u32 check_header(n3ds *s, n3ds_ro_mod *m) {
    u8 h[H_END];
    if (m->size < H_END || mem_copy_in(s, h, m->va, H_END) != H_END || memcmp(h + 0x80, "CRO0", 4))
        return R_INVALID_COMBINATION;
    for (size_t i = 0; i < sizeof header_offsets / sizeof header_offsets[0]; i++) {
        u32 v;
        memcpy(&v, h + header_offsets[i], 4);
        if (v > m->size) return R_OUT_OF_RANGE;
    }
    u32 name;
    memcpy(&name, h + 0xC0, 4);
    rd_str(s, m->va + name, m->name, sizeof m->name);
    return R_OK;
}

/* ───────────── the service ───────────── */

static u32 ro_init(n3ds *s, u32 buf, u32 size, u32 va) {
    if (s->ro.count) return R_INVALID_COMBINATION;   /* already set up */
    u32 rc = map_module(s, va, buf, size);
    if (rc) return rc;
    n3ds_ro_mod *m = &s->ro.mods[0];
    memset(m, 0, sizeof *m);
    m->va = va;
    m->buf = buf;
    m->size = size;
    rc = check_header(s, m);
    if (rc) {
        unmap_module(s, m);
        return rc;
    }
    load_module(s, m, 1, 0, 0);
    read_syms(s, m);
    s->ro.count = 1;
    link_module(s, m);   /* everything it imports is missing until the modules come */
    write_chain(s);
    return R_OK;
}

static u32 ro_load(n3ds *s, const u32 *cmd, u32 *fixed) {
    u32 buf = cmd[1], va = cmd[2], size = cmd[3], data = cmd[4], data_size = cmd[6];
    u32 bss = cmd[7], bss_size = cmd[8], autolink = cmd[9];
    *fixed = 0;
    if (!s->ro.count) return R_INVALID_COMBINATION;
    if (s->ro.count >= N3DS_RO_MAX) return R_OUT_OF_MEMORY;
    u32 rc = map_module(s, va, buf, size);
    if (rc) return rc;
    n3ds_ro_mod *m = &s->ro.mods[s->ro.count];
    memset(m, 0, sizeof *m);
    m->va = va;
    m->buf = buf;
    m->size = size;
    rc = check_header(s, m);
    if (!rc && hdr(s, m, H_DATA_SIZE) > data_size) rc = R_OUT_OF_RANGE;
    if (!rc && hdr(s, m, 0x94) > bss_size) rc = R_OUT_OF_RANGE;
    if (rc) {
        unmap_module(s, m);
        return rc;
    }
    /* the data segment's starting values go to the game's data buffer, bss starts zero */
    u32 data_at = hdr(s, m, 0xB8), data_len = hdr(s, m, H_DATA_SIZE);
    if (data_len && data_at + data_len <= size) mem_move(s, data, va + data_at, data_len);
    static const u8 zero[256];
    for (u32 i = 0; i < bss_size; i += sizeof zero)
        mem_copy_out(s, bss + i, zero, bss_size - i < sizeof zero ? bss_size - i : sizeof zero);
    load_module(s, m, 0, data, bss);
    relocate(s, m);
    read_syms(s, m);
    s->ro.count++;
    if (autolink) link_module(s, m);
    /* The game copies the data segment out of the module into its buffer once the load
     * returns, so the module has to hold the patched values too */
    if (data_len && data_at + data_len <= size) mem_move(s, va + data_at, data, data_len);
    write_chain(s);
    if (s->trace)
        n3ds_log(s, "ldr:ro: %s at %08x (%u bytes, data %08x+%x, bss %08x+%x)", m->name, va, size,
                 data, data_size, bss, bss_size);
    *fixed = size;
    return R_OK;
}

static u32 ro_unload(n3ds *s, u32 va) {
    int i = module_at(s, va);
    if (i < 0) return R_NOT_FOUND;
    n3ds_ro_mod *m = &s->ro.mods[i];
    unlink_module(s, m);
    unload_module(s, m, 0);
    drop(s, i);
    return R_OK;
}

void ro_service(n3ds *s, n3ds_obj *ses, u32 *cmd) {
    (void)ses;
    u32 id = cmd[0] >> 16, rc = R_OK;
    if (id >= 0x0004 && id <= 0x0009) arm11_jit_flush(&s->cpu);   /* code is patched in place */
    switch (id) {
    case 0x0001:   /* Initialize: static.crs buffer, size, address */
        rc = ro_init(s, cmd[1], cmd[2], cmd[3]);
        break;
    case 0x0002:   /* LoadCRR: the list of module hashes; nothing to check them against */
    case 0x0003:   /* UnloadCRR */
        break;
    case 0x0004:   /* LoadCRO */
    case 0x0009: { /* LoadCRO_New */
        u32 fixed;
        rc = ro_load(s, cmd, &fixed);
        if (rc) n3ds_log(s, "ldr:ro: LoadCRO %08x at %08x failed: %08x", cmd[1], cmd[2], rc);
        cmd[0] = IPC_HDR(id, 2, 0);
        cmd[1] = rc;
        cmd[2] = fixed;
        return;
    }
    case 0x0005:   /* UnloadCRO: address, 0, buffer */
        rc = ro_unload(s, cmd[1]);
        break;
    case 0x0006: { /* LinkCRO */
        int i = module_at(s, cmd[1]);
        if (i < 0) rc = R_NOT_FOUND;
        else if (!s->ro.mods[i].linked) link_module(s, &s->ro.mods[i]);
        break;
    }
    case 0x0007: { /* UnlinkCRO */
        int i = module_at(s, cmd[1]);
        if (i < 0) rc = R_NOT_FOUND;
        else unlink_module(s, &s->ro.mods[i]);
        break;
    }
    case 0x0008:   /* Shutdown: everything goes */
        while (s->ro.count > 1) ro_unload(s, s->ro.mods[s->ro.count - 1].va);
        if (s->ro.count) {
            n3ds_ro_mod *m = &s->ro.mods[0];
            unload_module(s, m, 1);
            drop(s, 0);
        }
        break;
    default:
        ipc_stub(s, ses, cmd);
        return;
    }
    cmd[0] = IPC_HDR(id, 1, 0);
    cmd[1] = rc;
}

void ro_free(n3ds *s) {
    for (int i = 0; i < s->ro.count; i++) forget_syms(&s->ro.mods[i]);
    s->ro.count = 0;
}

/* ───────────── save states ───────────── */
void ro_state_save(n3ds *s, n3ds_sw *w) {
    sw_u32(w, (u32)s->ro.count);
    for (int i = 0; i < s->ro.count; i++) {
        const n3ds_ro_mod *m = &s->ro.mods[i];
        u32 h[14] = {m->va, m->buf, m->size, m->nseg, m->linked, 0};   /* 0: names come from memory */
        memcpy(h + 6, m->seg_off, sizeof m->seg_off);
        sw_put(w, h, sizeof h);
        sw_put(w, m->name, sizeof m->name);
    }
}

void ro_state_load(n3ds *s, n3ds_sr *r) {
    ro_free(s);
    u32 count = sr_u32(r);
    if (count > N3DS_RO_MAX) r->err = 1;
    for (u32 i = 0; i < count && !r->err; i++) {
        n3ds_ro_mod *m = &s->ro.mods[i];
        u32 h[14];
        sr_take(r, h, sizeof h);
        if (r->err || h[3] > 8 || h[5] > 0x10000) {
            r->err = 1;
            break;
        }
        memset(m, 0, sizeof *m);
        s->ro.count = (int)i + 1;
        m->va = h[0], m->buf = h[1], m->size = h[2], m->nseg = (u8)h[3], m->linked = (u8)h[4];
        memcpy(m->seg_off, h + 6, sizeof m->seg_off);
        sr_take(r, m->name, sizeof m->name);
        m->name[sizeof m->name - 1] = 0;
        /* states from before kept the names in 128-byte slots plus (slot, address) pairs */
        for (u32 k = 0; k < h[5] && !r->err; k++) {
            u8 skip[128 + 8];
            sr_take(r, skip, sizeof skip);
        }
        if (!r->err) read_syms(s, m);   /* memory is back already: read them from the module */
    }
}

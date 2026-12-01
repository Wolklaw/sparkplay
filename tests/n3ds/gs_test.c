/* Checks the 3DS core's geometry shader primitive modes without a game (no game we test
 * with uses them):
 *
 *   gs_test
 *
 * It includes pica.c to write its registers directly, runs small hand-assembled vertex
 * and geometry shaders over an indexed draw, and checks the triangles that come out.
 * Fixed-size mode: every three vertices are stored from c4 on and make one triangle.
 * Variable-size mode: each primitive's count comes first in the index list, lands in c0,
 * the first vertex is stored whole from c1, the others as positions only. */
#include "../../core/n3ds/pica.c"
#include <stdarg.h>
#include <stdio.h>

/* ── what pica.c needs from the rest of the core ── */

static u8 ram[0x4000];

u8 *mem_phys(n3ds *s, u32 pa, u32 len) {
    (void)s;
    if (pa < N3DS_FCRAM_PADDR || (u64)pa + len > (u64)N3DS_FCRAM_PADDR + sizeof ram) return NULL;
    return ram + (pa - N3DS_FCRAM_PADDR);
}

const u8 *mem_phys_ro(n3ds *s, u32 pa, u32 len) { return mem_phys(s, pa, len); }

const u8 *mem_host_ro(n3ds *s, u32 va, u32 len) {
    (void)s, (void)va, (void)len;
    return NULL;
}

void n3ds_log(n3ds *s, const char *fmt, ...) {
    (void)s;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}

void workers_free(n3ds_workers *w) { (void)w; }
void workers_run(n3ds_workers *w, void (*fn)(void *ctx, int part, int parts), void *ctx) { (void)w, fn(ctx, 0, 1); }
n3ds_workers *pica_workers(n3ds_pica *p) { (void)p; return NULL; }
void pica_flush(n3ds *s) { (void)s; }
void pica_jobs_free(n3ds_pica *p) { (void)p; }
/* save states aren't part of this test */
void sw_put(n3ds_sw *w, const void *data, size_t n) { (void)w, (void)data, (void)n; }
const u8 *sr_get(n3ds_sr *r, size_t n) { (void)r, (void)n; return NULL; }
void pica_shots_save(n3ds *s, n3ds_sw *w) { (void)s, (void)w; }
void pica_shots_load(n3ds *s, n3ds_sr *r) { (void)s, (void)r; }

static float tri[16][3][2];   /* x and the colour's red of each corner */
static int ntri;

void pica_triangle(n3ds *s, const pica_vertex *a, const pica_vertex *b, const pica_vertex *c) {
    (void)s;
    if (ntri >= 16) return;
    const pica_vertex *v[3] = {a, b, c};
    for (int k = 0; k < 3; k++) tri[ntri][k][0] = v[k]->v[PV_POS], tri[ntri][k][1] = v[k]->v[PV_COLOR];
    ntri++;
}

/* ── a tiny assembler ── */

enum { OP_MOV = 0x13, OP_END = 0x22, OP_EMIT = 0x2A, OP_SETEMIT = 0x2B };
#define C(n) (0x20u + (n))
#define V(n) (n)

static u32 mov(u32 dst_o, u32 src) { return (u32)OP_MOV << 26 | dst_o << 21 | src << 12; }
static u32 setemit(u32 vtx, int prim) { return (u32)OP_SETEMIT << 26 | vtx << 24 | (u32)prim << 23; }
static u32 emit(void) { return (u32)OP_EMIT << 26; }
static u32 end(void) { return (u32)OP_END << 26; }

static void reg(n3ds *s, u32 id, u32 v) {
    u32 jump = 0;
    write_reg(s, id, v, 0xF, &jump);
}

static void put_f32(u32 off, float f) { memcpy(ram + off, &f, 4); }

/* Vertex i: position (i, 0, 0.5, 1), colour (10 + i, 0, 0, 1); two float4 attributes */
static void setup(n3ds *s) {
    n3ds_pica *p = s->pica;
    for (u32 i = 0; i < 16; i++) {
        float a[8] = {(float)i, 0, 0.5f, 1, 10.0f + (float)i, 0, 0, 1};
        for (int k = 0; k < 8; k++) put_f32(i * 32 + (u32)k * 4, a[k]);
    }
    reg(s, R_ATTR_BASE, N3DS_FCRAM_PADDR >> 3);
    reg(s, R_ATTR_FMT_LO, 0xFF);                    /* two float x4 attributes */
    reg(s, R_ATTR_FMT_HI, 1u << 28);
    reg(s, R_ATTR_BUF, 0);
    reg(s, R_ATTR_BUF + 1, 0x10);                   /* attribute 0 then 1 */
    reg(s, R_ATTR_BUF + 2, 2u << 28 | 32u << 16);
    reg(s, R_VSH_INPUT_CFG, 1);
    reg(s, R_VSH_PERM_LO, 0x76543210);
    reg(s, R_VSH_OUTMASK, 3);
    reg(s, 0x2BA, 0);                               /* VSH entry point */
    reg(s, R_OUTMAP_TOTAL, 2);
    reg(s, R_OUTMAP_O0, 0x03020100);                /* o0 = position */
    reg(s, R_OUTMAP_O0 + 1, 0x0B0A0908);            /* o1 = colour */
    reg(s, R_GSH_OUTMASK, 3);
    reg(s, 0x28A, 0);                               /* GSH entry point */
    reg(s, R_PRIM_CFG, 3u << 8);                    /* geometry primitives */
    /* vertex shader: o0 = v0, o1 = v1 */
    u32 vs[] = {mov(0, V(0)), mov(1, V(1)), end()};
    memcpy(p->vs.code, vs, sizeof vs);
    p->vs.desc[0] = p->gs.desc[0] = 0xF | 0x1Bu << 5;   /* xyzw, no swizzle */
}

static void draw_indexed(n3ds *s, const u8 *idx, u32 n) {
    memcpy(ram + 0x1000, idx, n);
    /* the code and descriptors were poked straight into memory, not written through registers */
    pica_shader_decode_all(&s->pica->vs);
    pica_shader_decode_all(&s->pica->gs);
    reg(s, R_INDEX_CFG, 0x1000);
    reg(s, R_NUM_VERTS, n);
    ntri = 0;
    reg(s, R_DRAW_ELEMENTS, 1);
}

static int expect(int t, float x0, float x1, float x2, float red0) {
    if (t >= ntri) {
        fprintf(stderr, "triangle %d missing (%d made)\n", t, ntri);
        return 1;
    }
    float *a = tri[t][0], *b = tri[t][1], *c = tri[t][2];
    if (a[0] != x0 || b[0] != x1 || c[0] != x2 || a[1] != red0) {
        fprintf(stderr, "triangle %d: x %g %g %g red %g, wanted %g %g %g red %g\n", t, a[0], b[0],
                c[0], a[1], x0, x1, x2, red0);
        return 1;
    }
    return 0;
}

int main(void) {
    n3ds *s = calloc(1, sizeof *s);
    if (!s || pica_init(s)) return 1;
    n3ds_pica *p = s->pica;
    setup(s);
    int bad = 0;

    /* fixed size: 3 vertices of 2 registers from c4 */
    reg(s, R_GEO_CONFIG, 2);
    reg(s, R_GSH_MISC0, 2 | 1u << 24 | 4u << 16 | 1u << 12 | 2u << 8);
    reg(s, R_GSH_MISC1, 0);
    reg(s, R_GSH_INPUT_CFG, 0x08000100 | 1);
    u32 fixed[] = {setemit(0, 0), mov(0, C(4)), mov(1, C(5)), emit(),
                   setemit(1, 0), mov(0, C(6)), mov(1, C(7)), emit(),
                   setemit(2, 1), mov(0, C(8)), mov(1, C(9)), emit(), end()};
    memcpy(p->gs.code, fixed, sizeof fixed);
    const u8 fidx[] = {0, 1, 2, 5, 6, 7};
    draw_indexed(s, fidx, sizeof fidx);
    bad |= ntri != 2 || expect(0, 0, 1, 2, 10) || expect(1, 5, 6, 7, 15);

    /* variable size: first vertex whole, the rest positions only; red = the count */
    reg(s, R_GEO_CONFIG, 2 | 0x80000000u);
    reg(s, R_GSH_MISC0, 1);
    reg(s, R_GSH_MISC1, 0);
    u32 var[] = {setemit(0, 0), mov(0, C(1)), mov(1, C(0)), emit(),
                 setemit(1, 0), mov(0, C(3)), emit(),
                 setemit(2, 1), mov(0, C(4)), emit(), end()};
    memset(p->gs.code, 0, sizeof p->gs.code);
    memcpy(p->gs.code, var, sizeof var);
    const u8 vidx[] = {4, 0, 1, 2, 3, 3, 9, 4, 5};
    draw_indexed(s, vidx, sizeof vidx);
    bad |= ntri != 2 || expect(0, 0, 1, 2, 4) || expect(1, 9, 4, 5, 3);
    /* the fourth vertex of the first primitive went to c5 */
    if (p->gs.f[5][0] != 3) fprintf(stderr, "c5.x %g, wanted 3\n", p->gs.f[5][0]), bad = 1;

    printf("%s\n", bad ? "FAIL" : "ok");
    pica_free(s);
    free(s);
    return bad;
}

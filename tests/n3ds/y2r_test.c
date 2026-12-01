/* Checks the 3DS core's YUV to RGB converter without a game: build/n3ds_y2r
 *
 * It includes y2r.c, drives the service with the same requests a game sends, and checks
 * where every pixel lands for each rotation in both output layouts (lines and 8x8 tiles),
 * including a height that isn't a multiple of 8. Every pixel (at most 235 of them) gets
 * its own brightness with no colour, so its red channel tells which input pixel it was. */
#include "../../core/n3ds/y2r.c"
#include <stdarg.h>
#include <stdio.h>

/* ── what y2r.c needs from the rest of the core: a flat memory at BASE ── */

#define BASE 0x10000000u
static u8 ram[0x40000];

u32 mem_copy_in(n3ds *s, void *dst, u32 va, u32 len) {
    (void)s;
    if (va < BASE || (u64)va - BASE + len > sizeof ram) return 0;
    memcpy(dst, ram + (va - BASE), len);
    return len;
}

u32 mem_copy_out(n3ds *s, u32 va, const void *src, u32 len) {
    (void)s;
    if (va < BASE || (u64)va - BASE + len > sizeof ram) return 0;
    memcpy(ram + (va - BASE), src, len);
    return len;
}

void n3ds_log(n3ds *s, const char *fmt, ...) {
    (void)s;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}

void kernel_signal_event(n3ds *s, int obj) { (void)s, (void)obj; }
int kernel_new_event(n3ds *s, int reset) { (void)s, (void)reset; return -1; }
u32 kernel_handle_to(n3ds *s, int obj) { (void)s, (void)obj; return 0; }
void ipc_stub(n3ds *s, n3ds_obj *session, u32 *cmd) { (void)s, (void)session, (void)cmd; }

/* ── the test ── */

#define Y_AT BASE
#define U_AT (BASE + 0x8000)
#define V_AT (BASE + 0x10000)
#define OUT_AT (BASE + 0x18000)

static n3ds *con;

static void req(u32 id, u32 a, u32 b, u32 c, u32 d) {
    u32 cmd[64] = {id << 16, a, b, c, d};
    y2r_service(con, NULL, cmd);
}

/* Morton order inside a tile, written out bit by bit: x0 y0 x1 y1 x2 y2 */
static u32 morton(u32 x, u32 y) {
    u32 v = 0;
    for (int b = 0; b < 3; b++) v |= (x >> b & 1) << (2 * b) | (y >> b & 1) << (2 * b + 1);
    return v;
}

/* Converts a w x h picture (pixel n has brightness 20 + n) and returns how many pixels
 * landed somewhere other than where they should */
static int check(u32 w, u32 h, u32 rot, u32 block) {
    memset(ram, 0, sizeof ram);
    for (u32 n = 0; n < w * h; n++) ram[Y_AT - BASE + n] = (u8)(20 + n);
    memset(ram + (U_AT - BASE), 128, w * h / 2);
    memset(ram + (V_AT - BASE), 128, w * h / 2);
    /* the turned picture: as wide as the input was tall for a quarter turn */
    u32 ow = rot & 1 ? h : w, oh = rot & 1 ? w : h;
    if (block) ow = (ow + 7) & ~7u, oh = (oh + 7) & ~7u;
    memset(ram + (OUT_AT - BASE), 0xEE, ow * oh * 4 + 64);   /* to catch writes past the end */

    req(0x002B, 0, 0, 0, 0);                      /* DriverInitialize */
    req(0x0001, 0, 0, 0, 0);                      /* 4:2:2 in three 8-bit planes */
    req(0x0003, 0, 0, 0, 0);                      /* RGBA8 out */
    req(0x0005, rot, 0, 0, 0);
    req(0x0007, block, 0, 0, 0);
    req(0x001A, w, 0, 0, 0);
    req(0x001C, h, 0, 0, 0);
    req(0x0020, 0, 0, 0, 0);                      /* BT.601 */
    req(0x0010, Y_AT, w * h, w * h, 0);
    req(0x0011, U_AT, w * h / 2, w * h / 2, 0);
    req(0x0012, V_AT, w * h / 2, w * h / 2, 0);
    req(0x0018, OUT_AT, ow * oh * 4, ow * oh * 4, 0);
    req(0x0026, 0, 0, 0, 0);                      /* StartConversion */

    /* with no colour, red comes out one below the brightness (BT.601's offsets round down) */
    int bad = 0;
    for (u32 j = 0; j < h; j++)
        for (u32 i = 0; i < w; i++) {
            u32 x, y;   /* where input pixel (i, j) belongs, turned clockwise */
            switch (rot) {
            case 0: x = i, y = j; break;
            case 1: x = h - 1 - j, y = i; break;
            case 2: x = w - 1 - i, y = h - 1 - j; break;
            default: x = j, y = w - 1 - i; break;
            }
            u32 at = block ? ((y / 8) * (ow / 8) + x / 8) * 64 + morton(x % 8, y % 8) : y * ow + x;
            u8 want = (u8)(20 + j * w + i - 1), got = ram[OUT_AT - BASE + at * 4 + 3];
            if (got != want) bad++;
        }
    if (ram[OUT_AT - BASE + ow * oh * 4] != 0xEE) bad++;
    printf("%2ux%-2u rotation %3u, %s: %s\n", w, h, rot * 90, block ? "tiles" : "lines",
           bad ? "WRONG" : "ok");
    return bad;
}

int main(void) {
    con = calloc(1, sizeof *con);
    if (!con) return 1;
    int bad = 0;
    static const u32 sizes[][2] = {{16, 8}, {8, 16}, {16, 12}};
    for (int k = 0; k < 3; k++)
        for (u32 block = 0; block < 2; block++)
            for (u32 rot = 0; rot < 4; rot++) bad += check(sizes[k][0], sizes[k][1], rot, block) != 0;
    free(con);
    printf(bad ? "%d FAILED\n" : "all passed\n", bad);
    return bad != 0;
}

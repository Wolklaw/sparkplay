/* Spark Play 3DS core: HID, the buttons, circle pad, touch screen and motion sensors.
 *
 * The game gets a shared page and five events (GetIPCHandles). Each frame we append the
 * current input to the rings in the page and signal the events; the game reads the
 * newest entry. Layout (3dbrew, "HID Shared Memory"):
 *   0x000 pad:   tick, previous tick, newest index (0x10), raw state (0x1C), raw circle
 *                pad (0x20); 8 entries of 0x10 at 0x28: held, pressed, released, x, y
 *   0x0A8 touch: tick, previous tick, newest index (0xB8), raw state (0xC0); 8 entries
 *                of 8 at 0xC8: x, y, valid
 *   0x108 accelerometer: same header, 8 entries of 6 at 0x128: x, y, z
 *   0x158 gyroscope: same header, 32 entries of 6 at 0x178 */
#include "n3ds.h"
#include <string.h>

/* Circle pad direction bits, set from the stick like the system does */
#define KEY_CPAD_RIGHT (1u << 28)
#define KEY_CPAD_LEFT (1u << 29)
#define KEY_CPAD_UP (1u << 30)
#define KEY_CPAD_DOWN (1u << 31)

static void reply(u32 *cmd, u32 id, int normal, int translate, u32 rc) {
    cmd[0] = IPC_HDR(id, normal, translate);
    cmd[1] = rc;
}

static void put16(u8 *p, u16 v) { memcpy(p, &v, 2); }
static void put32(u8 *p, u32 v) { memcpy(p, &v, 4); }
static void put64(u8 *p, u64 v) { memcpy(p, &v, 8); }
static u32 get32(const u8 *p) { u32 v; memcpy(&v, p, 4); return v; }
static u64 get64(const u8 *p) { u64 v; memcpy(&v, p, 8); return v; }

/* Moves a ring's tick and index on; returns the new index */
static u32 ring_next(u8 *base, u64 now, u32 entries) {
    put64(base + 8, get64(base));
    put64(base, now);
    u32 i = (get32(base + 0x10) + 1) % entries;
    put32(base + 0x10, i);
    return i;
}

void hid_update(n3ds *s) {
    n3ds_hid *h = &s->hid;
    if (!h->shm_obj || s->halted) return;
    u8 *sh = mem_phys(s, s->objs[h->shm_obj].u.shm.paddr, 0x1000);
    if (!sh) return;
    u64 now = n3ds_now(s);

    u32 held = h->buttons & 0xFFF;
    if (h->circle_x > 40) held |= KEY_CPAD_RIGHT;
    if (h->circle_x < -40) held |= KEY_CPAD_LEFT;
    if (h->circle_y > 40) held |= KEY_CPAD_UP;
    if (h->circle_y < -40) held |= KEY_CPAD_DOWN;
    u32 prev = h->last_buttons;
    h->last_buttons = held;

    u32 i = ring_next(sh, now, 8);
    put32(sh + 0x1C, held);
    put16(sh + 0x20, (u16)h->circle_x);
    put16(sh + 0x22, (u16)h->circle_y);
    u8 *e = sh + 0x28 + i * 0x10;
    put32(e, held);
    put32(e + 4, held & ~prev);
    put32(e + 8, prev & ~held);
    put16(e + 12, (u16)h->circle_x);
    put16(e + 14, (u16)h->circle_y);

    i = ring_next(sh + 0xA8, now, 8);
    for (int k = 0; k < 2; k++) {
        e = k ? sh + 0xC0 : sh + 0xC8 + i * 8;
        put16(e, h->touching ? h->touch_x : 0);
        put16(e + 2, h->touching ? h->touch_y : 0);
        put32(e + 4, h->touching);
    }

    /* the console lies flat and still: gravity only, no turning */
    static const s16 accel[3] = {0, 0, -512}, gyro[3] = {0, 0, 0};
    i = ring_next(sh + 0x108, now, 8);
    for (int k = 0; k < 3; k++) {
        put16(sh + 0x11C + k * 2, (u16)accel[k]);
        put16(sh + 0x128 + i * 6 + k * 2, (u16)accel[k]);
    }
    i = ring_next(sh + 0x158, now, 32);
    for (int k = 0; k < 3; k++) {
        put16(sh + 0x16C + k * 2, (u16)gyro[k]);
        put16(sh + 0x178 + i * 6 + k * 2, (u16)gyro[k]);
    }

    for (int k = 0; k < 4; k++)
        if (h->events[k]) kernel_signal_event(s, h->events[k]);
}

void hid_service(n3ds *s, n3ds_obj *ses, u32 *cmd) {
    n3ds_hid *h = &s->hid;
    u32 id = cmd[0] >> 16;
    switch (id) {
    case 0x000A: { /* GetIPCHandles: shared page and five events */
        u32 hs[6] = {0};
        if (!h->shm_obj) {
            int o = kernel_new_shmem(s, 0x1000, MP_R);
            if (o > 0) h->shm_obj = (u16)o;
            for (int k = 0; k < 5 && o > 0; k++) {
                int ev = kernel_new_event(s, RESET_ONESHOT);
                if (ev > 0) h->events[k] = (u16)ev;
            }
        }
        int ok = h->shm_obj != 0;
        for (int k = 0; k < 6 && ok; k++) {
            u16 obj = k ? h->events[k - 1] : h->shm_obj;
            ok = obj && (hs[k] = kernel_handle_to(s, obj)) != 0;
        }
        reply(cmd, id, 1, 7, ok ? R_OK : R_OUT_OF_HANDLES);
        cmd[2] = 5u << 26;   /* copy six handles */
        memcpy(&cmd[3], hs, sizeof hs);
        return;
    }
    case 0x0011:   /* EnableAccelerometer */
    case 0x0012:   /* DisableAccelerometer */
    case 0x0013:   /* EnableGyroscopeLow */
    case 0x0014:   /* DisableGyroscopeLow */
        reply(cmd, id, 1, 0, R_OK);
        return;
    case 0x0015: { /* GetGyroscopeLowRawToDpsCoefficient */
        float k = 14.375f;
        reply(cmd, id, 2, 0, R_OK);
        memcpy(&cmd[2], &k, 4);
        return;
    }
    case 0x0016:   /* GetGyroscopeLowCalibrateParam: zero points and scales */
        reply(cmd, id, 6, 0, R_OK);
        memset(&cmd[2], 0, 5 * 4);
        return;
    case 0x0017:   /* GetSoundVolume */
        reply(cmd, id, 2, 0, R_OK);
        cmd[2] = 0x3F;
        return;
    }
    ipc_stub(s, ses, cmd);
}

/* ir:USER, the infrared port games use for the Circle Pad Pro. Nothing is ever on the
 * other end: the game gets its events, they never fire, and every other command
 * succeeds without doing anything (3dbrew, "IR Services"). */
void ir_service(n3ds *s, n3ds_obj *ses, u32 *cmd) {
    n3ds_hid *h = &s->hid;
    u32 id = cmd[0] >> 16;
    switch (id) {
    case 0x000A:   /* GetReceiveEvent */
    case 0x000B:   /* GetSendEvent */
    case 0x000C: { /* GetConnectionStatusEvent */
        u16 *ev = &h->ir_events[id - 0x000A];
        if (!*ev) {
            int o = kernel_new_event(s, RESET_ONESHOT);
            if (o > 0) *ev = (u16)o;
        }
        u32 handle = *ev ? kernel_handle_to(s, *ev) : 0;
        reply(cmd, id, 1, 2, handle ? R_OK : R_OUT_OF_HANDLES);
        cmd[2] = 0;   /* copy one handle */
        cmd[3] = handle;
        return;
    }
    case 0x0013:   /* GetConnectionStatus: not connected */
        reply(cmd, id, 2, 0, R_OK);
        cmd[2] = 0;
        return;
    }
    ipc_stub(s, ses, cmd);
}

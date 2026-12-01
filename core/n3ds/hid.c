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
#define KEY_CSTICK_RIGHT (1u << 24)
#define KEY_CSTICK_LEFT (1u << 25)
#define KEY_CSTICK_UP (1u << 26)
#define KEY_CSTICK_DOWN (1u << 27)

static void reply(u32 *cmd, u32 id, int normal, int translate, u32 rc) {
    cmd[0] = IPC_HDR(id, normal, translate);
    cmd[1] = rc;
}

static void put16(u8 *p, u16 v) { memcpy(p, &v, 2); }
static void put32(u8 *p, u32 v) { memcpy(p, &v, 4); }
static void put64(u8 *p, u64 v) { memcpy(p, &v, 8); }
static u32 get32(const u8 *p) { u32 v; memcpy(&v, p, 4); return v; }
static u64 get64(const u8 *p) { u64 v; memcpy(&v, p, 8); return v; }

/* The HID module samples the pad and touch screen several times a frame, and games read
 * back the last few samples each frame. With one sample per frame they would read
 * older frames' samples as new, so a tap held over a few frames turned into several
 * presses (Ultra Moon's name keyboard typed "Qqq"). We write four evenly spaced
 * samples per frame, the newest at the current time and holding this frame's input. */
#define SAMPLES 4
#define SAMPLE_TICKS (N3DS_TICK_HZ / 60 / SAMPLES)

/* Moves a ring's tick and index on; returns the new index */
static u32 ring_next(u8 *base, u64 now, u32 entries) {
    put64(base + 8, get64(base));
    put64(base, now);
    u32 i = (get32(base + 0x10) + 1) % entries;
    put32(base + 0x10, i);
    return i;
}

/* ir:rst's page (libctru irrst.c reads it this way): tick, previous tick, newest index
 * (0x10), then 8 entries of 0x10 at 0x18: held, pressed, released, C-stick x and y */
static void rst_update(n3ds *s, u64 now) {
    n3ds_hid *h = &s->hid;
    if (!h->rst_shm) return;
    u8 *sh = mem_phys(s, s->objs[h->rst_shm].u.shm.paddr, 0x98);
    if (!sh) return;
    u32 held = h->buttons & (N3DS_KEY_ZL | N3DS_KEY_ZR);
    if (h->cstick_x > 40) held |= KEY_CSTICK_RIGHT;
    if (h->cstick_x < -40) held |= KEY_CSTICK_LEFT;
    if (h->cstick_y > 40) held |= KEY_CSTICK_UP;
    if (h->cstick_y < -40) held |= KEY_CSTICK_DOWN;
    u32 prev = h->rst_last;
    h->rst_last = held;
    u32 i = ring_next(sh, now, 8);
    u8 *e = sh + 0x18 + i * 0x10;
    put32(e, held);
    put32(e + 4, held & ~prev);
    put32(e + 8, prev & ~held);
    put16(e + 12, (u16)h->cstick_x);
    put16(e + 14, (u16)h->cstick_y);
    if (h->rst_event) kernel_signal_event(s, h->rst_event);
}

/* ── ir:USER and the Circle Pad Pro ──
 *
 * The game hands ir:USER a block of its own memory (InitializeIrnopShared), asks for a
 * connection, and talks to the Circle Pad Pro in small packets. The New 3DS has one built
 * in: its C-stick, ZL and ZR answer as a Circle Pad Pro would, so older games that support
 * the add-on work with them. Layout of the block (3dbrew, "IRUSER Shared Memory"):
 *   0x00 receive error, 0x04 send error, 0x08 connection status (2 = connected), trying
 *        to connect, role, machine id, connected, network id, initialized
 *   0x10 receive ring: oldest packet, one past the newest, packets waiting
 *   0x20 one {offset, size} per packet slot, then the packets' bytes
 * A packet is 0xA5, the network id, its length (one byte, or two with bit 6 of the first
 * set), the payload, then a CRC-8 of all that (polynomial 7), so the whole packet's CRC is 0.
 *
 * The game asks the Circle Pad Pro for its calibration (0x02) and then for input every
 * so many milliseconds (0x01); the input packet is 0x10, the stick as two 12-bit values,
 * then battery and the buttons (set = not pressed). */
#define CPP_NETWORK_ID 1
#define CPP_CENTRE 0x800                /* stick value at rest, reported as the calibration */

static u8 crc8(const u8 *p, u32 n) {
    u8 c = 0;
    while (n--) {
        c ^= *p++;
        for (int k = 0; k < 8; k++) c = (u8)(c & 0x80 ? c << 1 ^ 7 : c << 1);
    }
    return c;
}

static n3ds_obj *cpp_block(n3ds *s) {
    u16 o = s->hid.cpp.shm;
    return o ? &s->objs[o] : NULL;
}

static void cpp_write(n3ds *s, u32 off, const void *p, u32 len) {
    n3ds_obj *o = cpp_block(s);
    if (o) kernel_shm_io(s, o, off, (void *)p, len, 1);
}

static void cpp_write_ring(n3ds *s) {
    n3ds_ircpp *c = &s->hid.cpp;
    u32 info[4] = {c->begin, c->capacity ? (c->begin + c->count) % c->capacity : 0, c->count, 0};
    cpp_write(s, 0x10, info, sizeof info);
}

static void cpp_signal(n3ds *s, int which) {
    u16 ev = s->hid.ir_events[which];
    if (ev) kernel_signal_event(s, ev);
}

/* Status bytes 0x08..0x0E */
static void cpp_write_status(n3ds *s) {
    n3ds_ircpp *c = &s->hid.cpp;
    int on = c->status == 2;
    u8 st[7] = {c->status, 0, (u8)(on ? 1 : 0), 0, (u8)on, (u8)(on ? CPP_NETWORK_ID : 0), 1};
    cpp_write(s, 0x08, st, sizeof st);
}

/* Queues one packet for the game; dropped when the ring is full, like a busy receiver */
static void cpp_send(n3ds *s, const u8 *payload, u32 len) {
    n3ds_ircpp *c = &s->hid.cpp;
    n3ds_obj *o = cpp_block(s);
    if (!o || c->status != 2 || c->count >= c->capacity || len > 0x3FFF) return;
    u8 pkt[0x100];
    u32 n = 0;
    pkt[n++] = 0xA5;
    pkt[n++] = CPP_NETWORK_ID;
    if (len < 0x40) {
        pkt[n++] = (u8)len;
    } else {
        pkt[n++] = (u8)(0x40 | len >> 8);
        pkt[n++] = (u8)len;
    }
    if (n + len + 1 > sizeof pkt) return;
    memcpy(pkt + n, payload, len);
    n += len;
    pkt[n] = crc8(pkt, n);
    n++;

    /* A packet never wraps around the end of the data ring: it starts again at 0 */
    u32 data = 0x20 + c->capacity * 8, room = c->recv_size - c->capacity * 8;
    u32 at = 0;
    if (c->count) {
        u32 tail = 0;
        kernel_shm_io(s, o, 0x20 + c->begin * 8, &tail, 4, 0);
        u32 head = c->write_off;
        if (head >= tail) at = head + n <= room ? head : n <= tail ? 0 : ~0u;
        else at = head + n <= tail ? head : ~0u;
    } else if (n > room) {
        at = ~0u;
    }
    if (at == ~0u) return;
    cpp_write(s, data + at, pkt, n);
    u32 slot = (c->begin + c->count) % c->capacity, info[2] = {at, n};
    cpp_write(s, 0x20 + slot * 8, info, sizeof info);
    c->write_off = at + n;
    c->count++;
    cpp_write_ring(s);
    cpp_signal(s, 0);
}

static void cpp_send_input(n3ds *s) {
    n3ds_hid *h = &s->hid;
    u32 x = (u32)(CPP_CENTRE + h->cstick_x * 8) & 0xFFF, y = (u32)(CPP_CENTRE + h->cstick_y * 8) & 0xFFF;
    u8 up = (u8)((h->buttons & N3DS_KEY_ZL ? 0 : 1u << 5) | (h->buttons & N3DS_KEY_ZR ? 0 : 1u << 6) |
                 (h->buttons & N3DS_KEY_R ? 0 : 1u << 7));
    u8 p[6] = {0x10, (u8)x, (u8)(x >> 8 | y << 4), (u8)(y >> 4), (u8)(0x1F | up), 0};
    cpp_send(s, p, sizeof p);
}

/* Calibration: four identical candidates, centre 0x800 and scale 1, each with its CRC */
static void cpp_send_calibration(n3ds *s, u16 offset, u16 size) {
    if (size > 0x40) size = 0x40;
    u8 p[5 + 0x40] = {0x11, (u8)offset, (u8)(offset >> 8), (u8)size, (u8)(size >> 8)};
    for (u32 k = 0; k < 4; k++) {
        u8 *e = p + 5 + k * 16;
        u32 packed = CPP_CENTRE | (u32)CPP_CENTRE << 12;
        float one = 1.0f;
        e[0] = 0;
        e[1] = (u8)packed, e[2] = (u8)(packed >> 8), e[3] = (u8)(packed >> 16);
        memcpy(e + 4, &one, 4);
        memcpy(e + 8, &one, 4);
        e[12] = e[13] = e[14] = 0;
        e[15] = crc8(e, 15);
    }
    cpp_send(s, p, 5u + size);
}

static void cpp_disconnect(n3ds *s) {
    n3ds_ircpp *c = &s->hid.cpp;
    int was = c->status == 2;
    c->status = 0;
    c->streaming = 0;
    cpp_write_status(s);
    if (was) cpp_signal(s, 2);
}

static void cpp_release_block(n3ds *s) {
    n3ds_ircpp *c = &s->hid.cpp;
    if (c->shm) kernel_obj_put(s, c->shm);
    memset(c, 0, sizeof *c);
}

/* Streams input to a game that asked for it */
static void cpp_update(n3ds *s, u64 now) {
    n3ds_ircpp *c = &s->hid.cpp;
    if (!c->streaming || c->status != 2 || now < c->next_due) return;
    c->next_due = now - c->next_due > c->period ? now + c->period : c->next_due + c->period;
    cpp_send_input(s);
}

/* What the game sent the Circle Pad Pro */
static void cpp_receive(n3ds *s, const u8 *p, u32 len) {
    n3ds_ircpp *c = &s->hid.cpp;
    if (!len || c->status != 2) return;
    switch (p[0]) {
    case 0x01:   /* input, every p[1] milliseconds; the first answer comes a period later */
        if (len < 3) return;
        c->period = (u64)(p[1] ? p[1] : 1) * N3DS_TICK_HZ / 1000;
        c->streaming = 1;
        c->next_due = n3ds_now(s) + c->period;
        return;
    case 0x02:   /* calibration: offset and size */
        if (len < 6) return;
        cpp_send_calibration(s, (u16)(p[2] | p[3] << 8), (u16)(p[4] | p[5] << 8));
        return;
    }
}

void ir_service(n3ds *s, n3ds_obj *ses, u32 *cmd) {
    n3ds_hid *h = &s->hid;
    n3ds_ircpp *c = &h->cpp;
    u32 id = cmd[0] >> 16;
    switch (id) {
    case 0x0002:   /* FinalizeIrnop */
        cpp_disconnect(s);
        if (c->shm) {
            u8 off = 0;
            cpp_write(s, 0x0E, &off, 1);
        }
        cpp_release_block(s);
        reply(cmd, id, 1, 0, R_OK);
        return;
    case 0x0003:   /* ClearReceiveBuffer */
        c->begin = c->count = c->write_off = 0;
        cpp_write_ring(s);
        reply(cmd, id, 1, 0, R_OK);
        return;
    case 0x0004:   /* ClearSendBuffer: sends go out at once */
        reply(cmd, id, 1, 0, R_OK);
        return;
    case 0x0006:   /* RequireConnection(device): the built-in Circle Pad Pro answers */
        if (!c->shm) {
            reply(cmd, id, 1, 0, R_INVALID_COMBINATION);
            return;
        }
        if (c->status != 2) {
            c->status = 2;
            c->begin = c->count = c->write_off = 0;
            cpp_write_ring(s);
            cpp_write_status(s);
            cpp_signal(s, 2);
        }
        reply(cmd, id, 1, 0, R_OK);
        return;
    case 0x0009:   /* Disconnect */
        cpp_disconnect(s);
        reply(cmd, id, 1, 0, R_OK);
        return;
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
    case 0x000D:   /* SendIrnop(size), the bytes in a static buffer */
    case 0x000E: { /* SendIrnopLarge(size), the bytes in a mapped buffer */
        u32 len = cmd[1], va = cmd[3];
        u8 buf[0x100];
        if (len > sizeof buf) len = sizeof buf;
        if (c->status != 2) {
            reply(cmd, id, 1, 0, R_INVALID_COMBINATION);
            return;
        }
        if (mem_copy_in(s, buf, va, len) == len) cpp_receive(s, buf, len);
        cpp_signal(s, 1);
        reply(cmd, id, 1, 0, R_OK);
        return;
    }
    case 0x0013:   /* GetConnectionStatus */
        reply(cmd, id, 2, 0, R_OK);
        cmd[2] = c->status;
        return;
    case 0x0018: { /* InitializeIrnopShared(size, receive size, receive packets, send size,
                      send packets, baud rate, block handle) */
        u32 size = cmd[1], rsize = cmd[2], cap = cmd[3];
        int o = kernel_obj_index(s, cmd[8], KO_SHMEM);
        if (o < 0) {
            reply(cmd, id, 1, 0, R_INVALID_HANDLE);
            return;
        }
        if (!cap || rsize <= cap * 8 || size < 0x20 || rsize > size - 0x20 ||
            size > s->objs[o].u.shm.size) {
            reply(cmd, id, 1, 0, R_OUT_OF_RANGE);
            return;
        }
        cpp_release_block(s);
        s->objs[o].refs++;
        c->shm = (u16)o;
        c->recv_size = rsize;
        c->capacity = cap;
        u8 zero[0x20] = {0};
        zero[0x0E] = 1;   /* initialized */
        cpp_write(s, 0, zero, sizeof zero);
        reply(cmd, id, 1, 0, R_OK);
        return;
    }
    case 0x0019: { /* ReleaseReceivedData(count) */
        u32 n = cmd[1] < c->count ? cmd[1] : c->count;
        if (c->capacity) c->begin = (c->begin + n) % c->capacity;
        c->count -= n;
        if (!c->count) c->write_off = 0;
        cpp_write_ring(s);
        reply(cmd, id, 1, 0, R_OK);
        return;
    }
    }
    ipc_stub(s, ses, cmd);
}

void hid_update(n3ds *s) {
    n3ds_hid *h = &s->hid;
    if (s->halted) return;
    u64 now = n3ds_now(s);
    cpp_update(s, now);
    if (!h->shm_obj) return;
    u8 *sh = mem_phys(s, s->objs[h->shm_obj].u.shm.paddr, 0x1000);
    if (!sh) return;

    u32 held = h->buttons & 0xFFF;
    if (h->circle_x > 40) held |= KEY_CPAD_RIGHT;
    if (h->circle_x < -40) held |= KEY_CPAD_LEFT;
    if (h->circle_y > 40) held |= KEY_CPAD_UP;
    if (h->circle_y < -40) held |= KEY_CPAD_DOWN;
    u32 prev = h->last_buttons;
    h->last_buttons = held;

    /* the first samples repeat the state before this frame, the newest has the new one */
    u8 last_pad[0x10], last_touch[8];
    memcpy(last_pad, sh + 0x28 + get32(sh + 0x10) % 8 * 0x10, 0x10);
    memcpy(last_touch, sh + 0xC8 + get32(sh + 0xB8) % 8 * 8, 8);
    memset(last_pad + 4, 0, 8);   /* nothing pressed or released while it repeats */
    u32 i;
    u8 *e;
    for (int n = 0; n < SAMPLES; n++) {
        int newest = n == SAMPLES - 1;
        u64 t = now - (u64)(SAMPLES - 1 - n) * SAMPLE_TICKS;
        i = ring_next(sh, t, 8);
        e = sh + 0x28 + i * 0x10;
        if (newest) {
            put32(e, held);
            put32(e + 4, held & ~prev);
            put32(e + 8, prev & ~held);
            put16(e + 12, (u16)h->circle_x);
            put16(e + 14, (u16)h->circle_y);
        } else memcpy(e, last_pad, 0x10);

        i = ring_next(sh + 0xA8, t, 8);
        e = sh + 0xC8 + i * 8;
        if (newest) {
            put16(e, h->touching ? h->touch_x : 0);
            put16(e + 2, h->touching ? h->touch_y : 0);
            put32(e + 4, h->touching);
        } else memcpy(e, last_touch, 8);
    }
    put32(sh + 0x1C, held);
    put16(sh + 0x20, (u16)h->circle_x);
    put16(sh + 0x22, (u16)h->circle_y);
    memcpy(sh + 0xC0, e, 8);   /* the raw touch state: the newest sample */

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
    rst_update(s, now);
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

/* ir:rst, the New 3DS's ZL, ZR and C-stick (on the old model, the Circle Pad Pro's).
 * GetHandles gives the game a page and an event; hid_update fills the page each frame. */
void irrst_service(n3ds *s, n3ds_obj *ses, u32 *cmd) {
    n3ds_hid *h = &s->hid;
    u32 id = cmd[0] >> 16;
    switch (id) {
    case 0x0001: { /* GetHandles: shared page and event */
        if (!h->rst_shm) {
            int o = kernel_new_shmem(s, 0x1000, MP_R);
            if (o > 0) h->rst_shm = (u16)o;
            int ev = o > 0 ? kernel_new_event(s, RESET_ONESHOT) : -1;
            if (ev > 0) h->rst_event = (u16)ev;
        }
        u32 hs[2] = {0};
        int ok = h->rst_shm && h->rst_event &&
                 (hs[0] = kernel_handle_to(s, h->rst_shm)) != 0 &&
                 (hs[1] = kernel_handle_to(s, h->rst_event)) != 0;
        reply(cmd, id, 1, 3, ok ? R_OK : R_OUT_OF_HANDLES);
        cmd[2] = 1u << 26;   /* copy two handles */
        cmd[3] = hs[0];
        cmd[4] = hs[1];
        return;
    }
    case 0x0002:   /* Initialize(update period, raw C-stick) */
    case 0x0003:   /* Shutdown */
        reply(cmd, id, 1, 0, R_OK);
        return;
    }
    ipc_stub(s, ses, cmd);
}

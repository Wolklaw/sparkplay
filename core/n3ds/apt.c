/* Spark Play 3DS core: APT, the applet manager.
 *
 * APT tells an application when it may run, passes parameters between applets (the
 * HOME Menu, the keyboard, ...) and owns the lock that keeps two applets from changing
 * the system state at once. A game only ever runs alone here, so APT boils down to:
 * hand out the lock and the two events, then, once the game says it's ready (Enable),
 * leave it a "wake up" parameter from the HOME Menu, which is how a real launch starts.
 *
 * Library applets (the software keyboard, ...) have no screens of their own here: when
 * the game starts one, it finishes at once and hands back its answer, as if the player
 * had pressed the confirm button.
 *
 * The commands are the same on APT:U, APT:A and APT:S (3dbrew, "NS and APT Services"). */
#include "n3ds.h"
#include <string.h>

#define APPID_HOMEMENU 0x101
#define APPID_SWKBD 0x401
#define APTCMD_WAKEUP 1
#define APTCMD_REQUEST 2
#define APTCMD_RESPONSE 3
#define APTCMD_WAKEUP_EXIT 10

/* Copy-handle descriptor for n handles */
#define COPY_HANDLES(n) ((u32)((n) - 1) << 26)

static void reply(u32 *cmd, u32 id, int normal, int translate, u32 rc) {
    cmd[0] = IPC_HDR(id, normal, translate);
    cmd[1] = rc;
}

/* Hands the game a new handle to a system-held object; 0 if out of handles */
static u32 share(n3ds *s, u16 *obj, int type) {
    if (!*obj) {
        int o = type == KO_MUTEX ? kernel_new_obj(s, KO_MUTEX) : kernel_new_event(s, RESET_ONESHOT);
        if (o < 0) return 0;
        if (type == KO_MUTEX) {
            s->objs[o].u.mtx.owner = -1;
            s->objs[o].u.mtx.count = 0;
        }
        *obj = (u16)o;
    }
    return kernel_handle_to(s, *obj);
}

/* Leaves a parameter for the game (data, and a handle to obj if not 0) and signals it */
static void post_param_data(n3ds *s, u32 sender, u32 command, const void *data, u32 size, u16 obj) {
    n3ds_apt *a = &s->apt;
    if (size > sizeof a->param) size = sizeof a->param;
    a->has_param = 1;
    a->param_sender = sender;
    a->param_cmd = command;
    a->param_size = size;
    if (size) memcpy(a->param, data, size);
    a->param_handle_obj = obj;
    if (a->param_obj) kernel_signal_event(s, a->param_obj);
}

static void post_param(n3ds *s, u32 sender, u32 command) { post_param_data(s, sender, command, NULL, 0, 0); }

/* ───────────── the software keyboard ─────────────
 *
 * Its parameter is a 0x400-byte state (3dbrew, "Software Keyboard"); the fields we use:
 *   0x004 buttons - 1, 0x020 longest text, 0x120 offset of the starting text in the
 *   shared block (~0 = none), 0x130 shared block size, 0x138 result (which button),
 *   0x144 offset of the typed text in the shared block, 0x148 its length (UTF-16). */
#define KB_SIZE 0x400

static u32 rd32(const u8 *p) { u32 v; memcpy(&v, p, 4); return v; }
static u16 rd16(const u8 *p) { u16 v; memcpy(&v, p, 2); return v; }
static void wr32(u8 *p, u32 v) { memcpy(p, &v, 4); }
static void wr16(u8 *p, u16 v) { memcpy(p, &v, 2); }

/* Reads or writes len bytes at off in a shared memory block; 0 if out of range */
static int shm_io(n3ds *s, n3ds_obj *o, u32 off, void *buf, u32 len, int write) {
    if (!o || off > o->u.shm.size || len > o->u.shm.size - off) return 0;
    if (o->u.shm.app_va) {
        u32 va = o->u.shm.app_va + off;
        return (write ? mem_copy_out(s, va, buf, len) : mem_copy_in(s, buf, va, len)) == len;
    }
    u8 *h = mem_phys(s, o->u.shm.paddr + off, len);
    if (!h) return 0;
    if (write) memcpy(h, buf, len);
    else memcpy(buf, h, len);
    return 1;
}

/* Types the text and presses the confirm button (the rightmost one) */
static void keyboard_run(n3ds *s, u8 *st, n3ds_obj *mem) {
    static const u32 confirm[3] = {0, 2, 5};   /* result for 1, 2 or 3 buttons */
    u32 buttons = rd32(st + 0x004);
    u32 most = rd16(st + 0x020);
    u16 text[64];
    u32 n = 0;
    u32 from = rd32(st + 0x120);
    if (from != 0xFFFFFFFFu)   /* keep the starting text if the game gave one */
        for (; n < 63 && shm_io(s, mem, from + n * 2, &text[n], 2, 0) && text[n]; n++) {}
    if (!n) {
        const char *def = s->keyboard_text[0] ? s->keyboard_text : "Player";
        for (; def[n] && n < 63; n++) text[n] = (u8)def[n];
    }
    if (most && n > most) n = most;
    text[n] = 0;
    wr32(st + 0x138, confirm[buttons < 3 ? buttons : 0]);
    wr32(st + 0x144, 0);
    wr16(st + 0x148, (u16)n);
    if (!shm_io(s, mem, 0, text, (n + 1) * 2, 1)) wr16(st + 0x148, 0);
}

/* ReceiveParameter (take = 1) and GlanceParameter (take = 0) */
static void get_param(n3ds *s, u32 *cmd, int take) {
    n3ds_apt *a = &s->apt;
    u32 id = cmd[0] >> 16, want = cmd[2];
    if (!a->has_param) {
        reply(cmd, id, 1, 0, 0xC8A0CFEFu);   /* no parameter waiting */
        return;
    }
    u32 size = a->param_size < want ? a->param_size : want;
    u32 addr = ipc_static_out(s, 0, a->param, size);
    reply(cmd, id, 4, 4, R_OK);
    cmd[2] = a->param_sender;
    cmd[3] = a->param_cmd;
    cmd[4] = size;
    cmd[5] = 0x10;   /* move handle */
    /* only ReceiveParameter hands out the handle, so glancing again and again can't
     * use up the game's handle table */
    cmd[6] = take && a->param_handle_obj ? kernel_handle_to(s, a->param_handle_obj) : 0;
    cmd[7] = size << 14 | 2;
    cmd[8] = addr;
    if (take) a->has_param = 0;
}

/* ───────────── the shared font ─────────────
 * Games draw their text with a system font they get from APT as a shared memory block:
 * 0x80 bytes of header (u32 2 = loaded, u32 font region, u32 font size), then the font.
 * The file is a CFNT whose section offsets count from its start; in the block it is a
 * "CFNU" whose offsets are addresses, so a game can follow them as plain pointers. Like
 * on a 3DS the block has a fixed address, the one its memory has in the linear heap
 * area, and mapping it at address 0 puts it there. */
#define FONT_HEADER 0x80
#define FONT_BLOCK 0x332000u   /* what the system sets aside for it */
#define FONT_MAX_CHAIN 256     /* width and code map sections, more means a broken file */

/* Turns the offset at f[at] into an address. Returns the offset (0 stays 0); sets *bad
 * if the field or the offset it holds is outside the file. */
static u32 font_ptr(u8 *f, u32 size, u32 at, u32 base, int *bad) {
    if (at > size - 4) { *bad = 1; return 0; }
    u32 off = rd32(f + at);
    if (!off) return 0;
    if (off < 8 || off >= size) { *bad = 1; return 0; }
    wr32(f + at, base + off);
    return off;
}

/* Lays out the font at f (size bytes) for an address of base; 0 if it isn't a CFNT */
static int font_relocate(u8 *f, u32 size, u32 base) {
    int bad = 0;
    if (size < 0x34 || memcmp(f, "CFNT", 4)) return 0;
    u32 finf = rd16(f + 6);
    if (finf > size - 0x20 || memcmp(f + finf, "FINF", 4)) return 0;
    u32 tglp = font_ptr(f, size, finf + 0x10, base, &bad);
    if (!tglp || bad) return 0;
    font_ptr(f, size, tglp + 20, base, &bad);   /* the glyph sheets */
    for (int list = 0; list < 2; list++) {      /* widths, then code maps: chains */
        u32 p = font_ptr(f, size, finf + (list ? 0x18 : 0x14), base, &bad);
        for (int n = 0; p && !bad; n++) {
            if (n == FONT_MAX_CHAIN) return 0;
            p = font_ptr(f, size, p + (list ? 8 : 4), base, &bad);
        }
    }
    if (bad) return 0;
    memcpy(f, "CFNU", 4);
    return 1;
}

/* Makes the font block on first use; returns its object, 0 if there's no usable font */
static u16 font_block(n3ds *s) {
    n3ds_apt *a = &s->apt;
    if (a->font_obj || !s->font) return a->font_obj;
    u32 size = s->font_size + FONT_HEADER > FONT_BLOCK ? s->font_size + FONT_HEADER : FONT_BLOCK;
    size = (size + 0xFFF) & ~0xFFFu;
    int obj = kernel_new_shmem(s, size, MP_R);
    if (obj < 0) return 0;
    n3ds_obj *o = &s->objs[obj];
    u32 pa = o->u.shm.paddr;
    u32 end = s->linear_base + (s->linear_base == N3DS_LINEAR_OLD ? 0x08000000u : N3DS_FCRAM_SIZE);
    u32 va = s->linear_base + (pa - N3DS_FCRAM_PADDR);
    if (va < s->linear_base || size > end - va || kernel_free_area(s, va, va + size, size) != va)
        va = kernel_free_area(s, N3DS_SHMEM_VADDR, N3DS_SHMEM_END, size);
    u8 *host = mem_phys(s, pa, size);
    if (!va || !host) {
        kernel_obj_put(s, obj);
        return 0;
    }
    memcpy(host + FONT_HEADER, s->font, s->font_size);
    if (!font_relocate(host + FONT_HEADER, s->font_size, va + FONT_HEADER)) {
        n3ds_log(s, "APT: the shared font isn't a CFNT file this core can read");
        kernel_obj_put(s, obj);
        return 0;
    }
    wr32(host, 2);
    wr32(host + 4, 1);   /* the standard font (Japan, the Americas, Europe) */
    wr32(host + 8, s->font_size);
    o->u.shm.fixed_va = va;
    a->font_obj = (u16)obj;
    return a->font_obj;
}

void apt_service(n3ds *s, n3ds_obj *ses, u32 *cmd) {
    n3ds_apt *a = &s->apt;
    u32 id = cmd[0] >> 16;
    switch (id) {
    case 0x0001: { /* GetLockHandle(flags): attributes, state, lock mutex */
        u32 h = share(s, &a->lock_obj, KO_MUTEX);
        reply(cmd, id, 3, 2, h ? R_OK : R_OUT_OF_HANDLES);
        cmd[2] = 0;
        cmd[3] = 0;
        cmd[4] = COPY_HANDLES(1);
        cmd[5] = h;
        return;
    }
    case 0x0002: { /* Initialize(appid, attributes): notification and parameter events */
        u32 h1 = share(s, &a->notify_obj, KO_EVENT);
        u32 h2 = h1 ? share(s, &a->param_obj, KO_EVENT) : 0;
        reply(cmd, id, 1, 3, h2 ? R_OK : R_OUT_OF_HANDLES);
        cmd[2] = COPY_HANDLES(2);
        cmd[3] = h1;
        cmd[4] = h2;
        return;
    }
    case 0x0003:   /* Enable(attributes): the game is ready, the HOME Menu wakes it */
        post_param(s, APPID_HOMEMENU, APTCMD_WAKEUP);
        reply(cmd, id, 1, 0, R_OK);
        return;
    case 0x0009: { /* IsRegistered(appid): the game, the HOME Menu, a prepared applet */
        u32 app = cmd[1];
        reply(cmd, id, 2, 0, R_OK);
        cmd[2] = app == APPID_HOMEMENU || (app & 0xFFF) == 0x300 || (a->lib_appid && app == a->lib_appid);
        return;
    }
    case 0x000C: { /* SendParameter(from, to, command, size, handle, buffer) */
        u32 to = cmd[2], command = cmd[3];
        reply(cmd, id, 1, 0, R_OK);
        if (!a->lib_appid || to != a->lib_appid || command != APTCMD_REQUEST) return;
        /* the game asks where to leave its screen capture: both top screens and the
         * bottom one at 32 bits a pixel need about 1 MB, so give it room to spare */
        if (!a->capture_obj) {
            int o = kernel_new_shmem(s, 0x200000, MP_RW);
            if (o > 0) a->capture_obj = (u16)o;
        }
        post_param_data(s, to, APTCMD_RESPONSE, NULL, 0, a->capture_obj);
        return;
    }
    case 0x0018:   /* PrepareToStartLibraryApplet(appid) */
        a->lib_appid = cmd[1];
        reply(cmd, id, 1, 0, R_OK);
        return;
    case 0x001E: { /* StartLibraryApplet(appid, size, handle, buffer) */
        u32 app = cmd[1], size = cmd[2], handle = cmd[4], addr = cmd[6];
        static u8 st[0x1000];
        if (size > sizeof st) size = sizeof st;
        memset(st, 0, sizeof st);
        mem_copy_in(s, st, addr, size);
        int mo = kernel_obj_index(s, handle, KO_SHMEM);
        if ((app & 0xFFF) == (APPID_SWKBD & 0xFFF) && size >= KB_SIZE)
            keyboard_run(s, st, mo >= 0 ? &s->objs[mo] : NULL);
        else
            n3ds_log(s, "APT: library applet %03x started, closing it at once", app);
        a->lib_appid = 0;
        post_param_data(s, app, APTCMD_WAKEUP_EXIT, st, size, mo > 0 ? (u16)mo : 0);
        reply(cmd, id, 1, 0, R_OK);
        return;
    }
    case 0x000B:   /* InquireNotification: nothing happened */
        reply(cmd, id, 2, 0, R_OK);
        cmd[2] = 0;
        return;
    case 0x000D:
        get_param(s, cmd, 1);
        return;
    case 0x000E:
        get_param(s, cmd, 0);
        return;
    case 0x000F: { /* CancelParameter */
        int had = a->has_param;
        a->has_param = 0;
        reply(cmd, id, 2, 0, R_OK);
        cmd[2] = had;
        return;
    }
    case 0x0044: { /* GetSharedFont: the font block and where it goes */
        u16 obj = font_block(s);
        u32 h = obj ? kernel_handle_to(s, obj) : 0;
        if (!obj) n3ds_log(s, "APT: the game wants the shared font and there is none");
        reply(cmd, id, 2, 2, !obj ? R_NOT_FOUND : h ? R_OK : R_OUT_OF_HANDLES);
        cmd[2] = obj ? s->objs[obj].u.shm.fixed_va : 0;
        cmd[3] = COPY_HANDLES(1);
        cmd[4] = h;
        return;
    }
    case 0x0043:   /* NotifyToWait */
    case 0x004F:   /* SetApplicationCpuTimeLimit */
    case 0x0055:   /* SetScreenCapPostPermission */
        reply(cmd, id, 1, 0, R_OK);
        return;
    case 0x0050:   /* GetApplicationCpuTimeLimit */
        reply(cmd, id, 2, 0, R_OK);
        cmd[2] = 0;
        return;
    case 0x0101:   /* CheckNew3DSApp */
    case 0x0102:   /* CheckNew3DS: we're an old 3DS for now */
        reply(cmd, id, 2, 0, R_OK);
        cmd[2] = 0;
        return;
    }
    ipc_stub(s, ses, cmd);
}

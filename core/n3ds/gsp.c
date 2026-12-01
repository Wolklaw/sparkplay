/* Spark Play 3DS core: GSP, the GPU service.
 *
 * The game gets a shared page from GSP (RegisterInterruptRelayQueue) and uses it three
 * ways (3dbrew, "GSP Shared Memory"):
 *   0x000 + thread * 0x40   interrupts GSP reports to it, a ring of ids after a 4-byte
 *                           header (start, count, missed, flags) at +0x0C
 *   0x200 + thread * 0x80   framebuffer info for the top and bottom screens
 *   0x800 + thread * 0x200  GPU commands it queued (memory fill, display transfer, ...),
 *                           run when it calls TriggerCmdReqQueue
 * Drawing (command lists, display transfers) isn't done yet: those commands report that
 * they finished (a little later, like the real GPU), so the game keeps running. Memory fills and DMA copies are done. */
#include "n3ds.h"
#include <string.h>

enum { IRQ_PSC0, IRQ_PSC1, IRQ_PDC0, IRQ_PDC1, IRQ_PPF, IRQ_P3D, IRQ_DMA };

#define GSP_FIRST_INIT 0x2A07u   /* RegisterInterruptRelayQueue: "you're the first" */

static void reply(u32 *cmd, u32 id, int normal, int translate, u32 rc) {
    cmd[0] = IPC_HDR(id, normal, translate);
    cmd[1] = rc;
}

static u8 *shared(n3ds *s) {
    if (!s->gsp.shm_obj) return NULL;
    n3ds_obj *o = &s->objs[s->gsp.shm_obj];
    return mem_phys(s, o->u.shm.paddr, 0x1000);
}

/* Adds an interrupt to the game's list and wakes the thread that waits for them */
static void interrupt(n3ds *s, int irq) {
    u8 *sh = shared(s);
    if (!s->gsp.registered || !sh) return;
    u8 *q = sh;   /* the game is thread 0 */
    u32 start = q[0], count = q[1];
    if (count >= 0x34) {
        q[2] = 1;   /* missed some */
    } else {
        q[0x0C + (start + count) % 0x34] = (u8)irq;
        q[1] = (u8)(count + 1);
    }
    kernel_signal_event(s, s->gsp.event_obj);
}

/* GPU work takes time on the real console, and games count on it: they mark the GPU busy
 * after they submit, so a "done" that arrives during the submit itself gets lost. Each
 * finished job reports after a short delay instead. */
#define GPU_DONE_TICKS 0x8000u   /* ~120 µs */

static void interrupt_later(n3ds *s, int irq) {
    n3ds_gsp *g = &s->gsp;
    if (g->npend >= (int)sizeof g->pend_irq) {
        interrupt(s, irq);
        return;
    }
    g->pend_irq[g->npend] = (u8)irq;
    g->pend_due[g->npend++] = n3ds_now(s) + GPU_DONE_TICKS;
    s->cpu.stop = 1;   /* so the frame loop sees the new deadline */
}

void gsp_run_due(n3ds *s, u64 now) {
    n3ds_gsp *g = &s->gsp;
    int i = 0;
    while (i < g->npend) {
        if (g->pend_due[i] > now) {
            i++;
            continue;
        }
        int irq = g->pend_irq[i];
        g->npend--;
        memmove(g->pend_irq + i, g->pend_irq + i + 1, (size_t)(g->npend - i));
        memmove(g->pend_due + i, g->pend_due + i + 1, (size_t)(g->npend - i) * sizeof(u64));
        interrupt(s, irq);   /* in order: jobs queued together finish in the order sent */
    }
}

u64 gsp_next_event(const n3ds *s) {
    u64 next = ~0ull;
    for (int i = 0; i < s->gsp.npend; i++)
        if (s->gsp.pend_due[i] < next) next = s->gsp.pend_due[i];
    return next;
}

/* The game posts each new framebuffer in shared memory (0x200 + screen * 0x40): a header
 * (index of the newer entry, "update" flag), then two 0x1C-byte entries laid out like
 * SetBufferSwap's. At vblank the swap happens and the flag clears; games wait on that. */
static void apply_swaps(n3ds *s) {
    u8 *sh = shared(s);
    if (!s->gsp.registered || !sh) return;
    for (int scr = 0; scr < 2; scr++) {
        u8 *fi = sh + 0x200 + scr * 0x40;   /* thread 0 */
        if (!fi[1]) continue;
        u32 idx = fi[0] & 1;
        memcpy(s->gsp.fb[scr], fi + 4 + idx * 0x1C, 0x1C);
        fi[1] = 0;
    }
}

void gsp_vblank(n3ds *s) {
    if (s->halted) return;
    apply_swaps(s);
    interrupt(s, IRQ_PDC0);
    interrupt(s, IRQ_PDC1);
}

/* ───────────── queued GPU commands ───────────── */

static void memory_fill(n3ds *s, u32 start, u32 value, u32 end, u32 control) {
    if (!start || end <= start || end - start > 0x01000000u) return;
    u32 width = control >> 8 & 3;   /* 0 = 16-bit, 1 = 24-bit, 2/3 = 32-bit */
    u8 *p = mem_host(s, start, end - start);
    if (!p) return;
    u32 n = end - start;
    if (width == 1) {
        for (u32 i = 0; i + 3 <= n; i += 3) {
            p[i] = (u8)value;
            p[i + 1] = (u8)(value >> 8);
            p[i + 2] = (u8)(value >> 16);
        }
    } else if (width == 0) {
        for (u32 i = 0; i + 2 <= n; i += 2) {
            p[i] = (u8)value;
            p[i + 1] = (u8)(value >> 8);
        }
    } else {
        for (u32 i = 0; i + 4 <= n; i += 4) memcpy(p + i, &value, 4);
    }
}

static void run_command(n3ds *s, const u32 *c) {
    if (s->trace)
        n3ds_log(s, "gpu command %02x %08x %08x %08x %08x %08x %08x %08x", c[0] & 0xFF, c[1],
                 c[2], c[3], c[4], c[5], c[6], c[7]);
    switch (c[0] & 0xFF) {
    case 0x00: { /* RequestDma: source, destination, size. The source is often the
                  * ordinary heap, whose pages need not sit together on the host. */
        if (c[3] && mem_move(s, c[2], c[1], c[3]) < c[3])
            n3ds_log(s, "gpu: dma %08x -> %08x (%x bytes) outside memory", c[1], c[2], c[3]);
        interrupt_later(s, IRQ_DMA);
        return;
    }
    case 0x01:   /* SubmitGpuCommandList: address, size in bytes */
        pica_run_list(s, c[1], c[2]);
        interrupt_later(s, IRQ_P3D);
        return;
    case 0x02:   /* MemoryFill: two buffers */
        memory_fill(s, c[1], c[2], c[3], c[7] & 0xFFFF);
        memory_fill(s, c[4], c[5], c[6], c[7] >> 16);
        if (c[1]) interrupt_later(s, IRQ_PSC0);
        if (c[4]) interrupt_later(s, IRQ_PSC1);
        return;
    case 0x03:   /* DisplayTransfer */
        pica_display_transfer(s, c);
        interrupt_later(s, IRQ_PPF);
        return;
    case 0x04:   /* TextureCopy */
        pica_texture_copy(s, c);
        interrupt_later(s, IRQ_PPF);
        return;
    case 0x05:   /* FlushCacheRegions */
        return;
    }
    n3ds_log(s, "gsp: unknown GPU command %02x", c[0] & 0xFF);
}

static void run_queue(n3ds *s) {
    u8 *sh = shared(s);
    if (!sh) return;
    u8 *q = sh + 0x800;   /* thread 0 */
    while (q[1]) {
        u32 c[8];
        memcpy(c, q + 0x20 + q[0] * 0x20, sizeof c);
        q[0] = (u8)((q[0] + 1) % 15);
        q[1]--;
        run_command(s, c);
    }
}

/* ───────────── gsp::Gpu ───────────── */

static u32 *reg_slot(n3ds *s, u32 off, int create) {
    for (int i = 0; i < s->gsp.nregs; i++)
        if (s->gsp.reg_off[i] == off) return &s->gsp.reg_val[i];
    if (!create || s->gsp.nregs >= 256) return NULL;
    s->gsp.reg_off[s->gsp.nregs] = off;
    s->gsp.reg_val[s->gsp.nregs] = 0;
    return &s->gsp.reg_val[s->gsp.nregs++];
}

void gsp_service(n3ds *s, n3ds_obj *ses, u32 *cmd) {
    u32 id = cmd[0] >> 16;
    switch (id) {
    case 0x0001:   /* WriteHWRegs(offset, size, data in static buffer 0) */
    case 0x0002: { /* WriteHWRegsWithMask(offset, size, data, mask) */
        u32 off = cmd[1], size = cmd[2] & ~3u, va = cmd[4];
        u32 mva = id == 2 ? cmd[6] : 0;
        for (u32 i = 0; i < size && i < 0x80; i += 4) {
            u32 v = 0, m = 0xFFFFFFFFu;
            if (mem_copy_in(s, &v, va + i, 4) != 4) break;
            if (mva) mem_copy_in(s, &m, mva + i, 4);
            u32 *r = reg_slot(s, off + i, 1);
            if (r) *r = (*r & ~m) | (v & m);
        }
        reply(cmd, id, 1, 0, R_OK);
        return;
    }
    case 0x0004: { /* ReadHWRegs(offset, size) -> static buffer 0 */
        u32 vals[32] = {0}, size = cmd[2] & ~3u;
        if (size > sizeof vals) size = sizeof vals;
        for (u32 i = 0; i < size; i += 4) {
            u32 *r = reg_slot(s, cmd[1] + i, 0);
            vals[i / 4] = r ? *r : 0;
        }
        u32 addr = ipc_static_out(s, 0, vals, size);
        reply(cmd, id, 1, 2, R_OK);
        cmd[2] = size << 14 | 2;
        cmd[3] = addr;
        return;
    }
    case 0x0005:   /* SetBufferSwap(screen, info) */
        if (cmd[1] < 2) memcpy(s->gsp.fb[cmd[1]], &cmd[2], sizeof s->gsp.fb[0]);
        reply(cmd, id, 1, 0, R_OK);
        return;
    case 0x0013: { /* RegisterInterruptRelayQueue(flags, event): thread id, shared page */
        u32 rc = GSP_FIRST_INIT, h = 0;
        int ev = kernel_obj_index(s, cmd[3], KO_EVENT);
        if (!s->gsp.shm_obj) {
            int o = kernel_new_shmem(s, 0x1000, MP_RW);
            if (o > 0) s->gsp.shm_obj = (u16)o;
        }
        if (ev < 0) rc = R_INVALID_HANDLE;
        else if (!s->gsp.shm_obj || !(h = kernel_handle_to(s, s->gsp.shm_obj)))
            rc = R_OUT_OF_HANDLES;
        else {
            if (s->gsp.event_obj) kernel_obj_put(s, s->gsp.event_obj);
            s->objs[ev].refs++;
            s->gsp.event_obj = (u16)ev;
            s->gsp.registered = 1;
        }
        reply(cmd, id, 2, 2, rc);
        cmd[2] = 0;   /* thread index */
        cmd[3] = 0;   /* copy handle */
        cmd[4] = h;
        return;
    }
    case 0x0014:   /* UnregisterInterruptRelayQueue */
        if (s->gsp.event_obj) kernel_obj_put(s, s->gsp.event_obj);
        s->gsp.event_obj = 0;
        s->gsp.registered = 0;
        reply(cmd, id, 1, 0, R_OK);
        return;
    case 0x000C:   /* TriggerCmdReqQueue */
        run_queue(s);
        reply(cmd, id, 1, 0, R_OK);
        return;
    case 0x0008:   /* FlushDataCache */
    case 0x0009:   /* InvalidateDataCache */
    case 0x000B:   /* SetLcdForceBlack */
    case 0x0010:   /* SetAxiConfigQoSMode */
    case 0x0016:   /* AcquireRight */
    case 0x0017:   /* ReleaseRight */
    case 0x0019:   /* SaveVramSysArea */
    case 0x001A:   /* RestoreVramSysArea */
    case 0x001E:   /* SetInternalPriorities */
    case 0x001F:   /* StoreDataCache */
        reply(cmd, id, 1, 0, R_OK);
        return;
    case 0x0018: { /* ImportDisplayCaptureInfo: what each screen shows */
        reply(cmd, id, 9, 0, R_OK);
        for (int scr = 0; scr < 2; scr++) {
            const u32 *fb = s->gsp.fb[scr];
            cmd[2 + scr * 4] = fb[1];   /* left */
            cmd[3 + scr * 4] = fb[2];   /* right */
            cmd[4 + scr * 4] = fb[4];   /* format */
            cmd[5 + scr * 4] = fb[3];   /* stride */
        }
        return;
    }
    }
    ipc_stub(s, ses, cmd);
}

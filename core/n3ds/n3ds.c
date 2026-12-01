/* Spark Play 3DS core: the console, put together.
 *
 * n3ds_run_frame runs one screen refresh worth of system time: it fires what's due
 * (timers, timeouts), runs the thread that should run until the next thing is due, and
 * skips ahead when every thread is waiting. */
#include "n3ds.h"
#include "aac.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void n3ds_log(n3ds *s, const char *fmt, ...) {
    if (!s->log) return;
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    s->log(s->log_user, line);
}

void n3ds_halt(n3ds *s, const char *fmt, ...) {
    if (s->halted) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s->halt_reason, sizeof s->halt_reason, fmt, ap);
    va_end(ap);
    s->halted = 1;
    s->cpu.stop = 1;
    n3ds_log(s, "halted: %s", s->halt_reason);
}

/* The instruction running now (r15 reads ahead by two instructions) */
static u32 cur_pc(n3ds *s) { return s->cpu.r[15] - ((s->cpu.cpsr & PSR_T) ? 4 : 8); }

/* Pages with no memory behind them: a bad pointer in the game (or something we don't
 * emulate yet) */
/* A hole in the CPU's page tables: no memory, or a page the GPU is still using (mem.c) */
static u32 hook_read(void *user, u32 addr, int bytes) {
    n3ds *s = user;
    const u8 *h = mem_cpu_fault(s, addr, 0);
    if (h) {
        u32 v = 0;
        memcpy(&v, h, (size_t)bytes);
        return v;
    }
    n3ds_halt(s, "the game read %d bytes at %08x, where there is no memory (pc %08x)", bytes,
              addr, cur_pc(s));
    return 0;
}

static void hook_write(void *user, u32 addr, u32 value, int bytes) {
    n3ds *s = user;
    arm11_code_written(&s->cpu, addr);   /* before the view is rebuilt, which lifts it */
    u8 *h = mem_cpu_fault(s, addr, 1);
    if (h) {
        memcpy(h, &value, (size_t)bytes);
        return;
    }
    n3ds_halt(s, "the game wrote %08x (%d bytes) at %08x, where there is no memory (pc %08x)",
              value, bytes, addr, cur_pc(s));
}

static void hook_undef(void *user, arm11 *cpu, u32 addr, u32 op) {
    n3ds_halt(user, "undefined instruction %08x at %08x", op, addr);
}

static void hook_bkpt(void *user, arm11 *cpu, u32 addr) {
    n3ds_halt(user, "breakpoint at %08x", addr);
}

n3ds *n3ds_create(n3ds_read_fn read, void *user, u64 file_size, char *err, size_t errlen,
                  s64 local_ms_now) {
    n3ds *s = calloc(1, sizeof *s);
    if (!s) {
        snprintf(err, errlen, "Out of memory.");
        return NULL;
    }
    s->read = read;
    s->read_user = user;
    s->local_ms_base = local_ms_now;
    s->insn_ticks = 1;
    s->cur = -1;
    s->cfg.language = 1;   /* English, Americas, United States until the frontend says */
    s->cfg.region = 1;
    s->cfg.country = 49;
    if (n3ds_load(&s->title, read, user, file_size, err, errlen)) {
        free(s);
        return NULL;
    }
    if (mem_init(s) || mem_load_code(s) || pica_init(s) || fs_init(s)) {
        snprintf(err, errlen, "Not enough memory to start the game.");
        n3ds_destroy(s);
        return NULL;
    }
    if (s->title.romfs_size) {
        if (n3ds_romfs_open(&s->romfs, &s->title, read, user, err, errlen)) {
            n3ds_destroy(s);
            return NULL;
        }
        s->has_romfs = 1;
    }
    static const arm11_hooks hooks = {hook_read, hook_write, kernel_svc, hook_undef, hook_bkpt};
    arm11_init(&s->cpu, s->rpt, &hooks, s);
    s->cpu.wpt = s->wpt;
    if (kernel_init(s)) {
        snprintf(err, errlen, "Couldn't start the game's main thread.");
        n3ds_destroy(s);
        return NULL;
    }
    s->frame_end = N3DS_FRAME_TICKS;
    return s;
}

int n3ds_set_shared_font(n3ds *s, const void *data, u32 size) {
    /* a CFNT header and its FINF at the least; APT checks the rest when it lays it out */
    if (!s || !data || size < 0x34 || size > 0x1000000 || memcmp(data, "CFNT", 4)) return -1;
    u8 *copy = malloc(size);
    if (!copy) return -1;
    memcpy(copy, data, size);
    free(s->font);
    s->font = copy;
    s->font_size = size;
    return 0;
}

void n3ds_destroy(n3ds *s) {
    if (!s) return;
    if (s->has_romfs) n3ds_romfs_close(&s->romfs);
    fs_free(s);
    ro_free(s);
    free(s->font);
    aac_free(s->audio.aac);
    pica_free(s);
    arm11_free(&s->cpu);
    mem_free(s);
    n3ds_title_free(&s->title);
    free(s);
}

void n3ds_run_frame(n3ds *s) {
    while (!s->halted) {
        u64 now = n3ds_now(s);
        kernel_run_due(s, now);
        if (now >= s->frame_end) break;
        u64 next = kernel_next_event(s);
        if (next > s->frame_end) next = s->frame_end;
        int t = kernel_pick(s);
        if (t < 0) {
            if (!kernel_alive(s)) {
                n3ds_halt(s, "every thread ended");
                break;
            }
            s->idle += next - now;   /* everyone waits: skip to when something happens */
            continue;
        }
        kernel_switch(s, t);
        u64 n = (next - now + s->insn_ticks - 1) / s->insn_ticks;
        arm11_run(&s->cpu, n ? (s64)n : 1);
        /* The run ends where an interrupt comes in, and the console's kernel clears the
         * exclusive monitor on its way back. Without that, a game caught between LDREX and
         * STREX would store over what GSP (or HID, DSP, ...) wrote in shared memory just now:
         * Ocarina of Time lost a "GPU job done" that way and waited for it forever. */
        s->cpu.excl_valid = 0;
    }
    hid_update(s);
    gsp_vblank(s);
    s->frame_end += N3DS_FRAME_TICKS;
    s->frames++;
    mem_update_shared(s);
}

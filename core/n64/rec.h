/* The translation and the hooks (rec.c): the public side. See tools/n64rec/README.md. */
#ifndef N64_REC_H
#define N64_REC_H
#include "n64.h"
#include "vr4300_rec.h"

/* for tests: called at every block boundary, with the CPU about to run the block at cpu.pc */
extern void (*rec_trace)(n64 *n);
/* Loads a translation (a shared library made by tools/n64rec) for n's ROM. 0, or -1 with a
 * message in msg. Doesn't switch it on; rec_set_mode does. */
int rec_load(n64 *n, const char *path, char *msg, int msglen);
/* A translation that is linked in rather than loaded (rec_module_init's two outputs) */
int rec_attach(n64 *n, const rec_info *info);
const rec_api *rec_api_get(void);
void rec_free(n64 *n);
/* 0: the plain interpreter. 1: the interpreter, but it takes interrupts only between blocks
 * (what mode 2 does, so the two can be compared). 2: translated blocks where there are any. */
void rec_set_mode(n64 *n, int mode);
void rec_stats(n64 *n, u64 *native_insns, u64 *interp_insns, u64 *hook_calls);
/* Cycles run by each, for the same two */
void rec_stats_cycles(n64 *n, u64 *native, u64 *interp);

/* ── hooks ──
 * A hook is a native function that runs when the guest calls (jumps or branches to) an
 * address. It returns 0 to let the guest function run on, or 1 if it has done the guest
 * function's work itself and set cpu.pc (usually rec_return(n) after setting v0/v1). Hooks
 * work in every mode. Each lists the first instruction words it expects, checked on every
 * call, so a hook for one game revision can't fire on another's code. */
typedef int (*rec_hook_fn)(n64 *n, void *ctx);
int rec_hook_add(n64 *n, u32 addr, const u32 *expect, int nexpect, rec_hook_fn fn, void *ctx, const char *name);
/* The same for an address in overlay code (code loaded at run time, like an actor's). Translated
 * overlay blocks check only these hooks, so the others cost them nothing. The expected words
 * matter more here: other code can be loaded at the same address. */
int rec_hook_add_ovl(n64 *n, u32 addr, const u32 *expect, int nexpect, rec_hook_fn fn, void *ctx, const char *name);
/* Several hooks may share an address: they run in the order they were added, until one returns 1.
 * This moves the last one added before the others. */
void rec_hook_first(n64 *n);
void rec_hooks_enable(n64 *n, int on);
/* The built-in hooks for the loaded ROM's game and revision (see the table in rec.c) */
int rec_hooks_install_builtin(n64 *n);
u64 rec_hook_calls(n64 *n, u32 addr);
/* For tests, once the game's code is in memory: how many hooks outside overlay code expect words
 * that aren't there (such a hook would never fire); *first gets the first one's name */
int rec_hooks_mismatched(n64 *n, const char **first);
/* Widens the world camera of the loaded game to 16:9 (1), or puts it back (0). Returns 1 when the
 * game is one it knows and the widening is on. */
int rec_widescreen(n64 *n, int on);
static inline void rec_return(n64 *n) { n->cpu.pc = n->cpu.gpr[31]; }

#endif

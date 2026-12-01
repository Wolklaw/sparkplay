/* Spark Play 3DS core: the console around the CPU.
 *
 * The game runs on our ARM11 in user mode. Everything a 3DS game reaches through system
 * calls is emulated here in C ("high-level"): the kernel (memory, threads, waiting,
 * timers, handles) and the system services the game talks to over IPC (srv:, APT, fs,
 * gsp, hid, ...). There is no 3DS firmware involved.
 *
 * Layout and behaviour follow the public 3DS documentation (3dbrew) and what the games
 * themselves show; no code from other emulators.
 *
 * Internal header: the frontend only needs n3ds_create/destroy/run_frame. */
#ifndef N3DS_H
#define N3DS_H

#include "arm11.h"
#include "loader.h"

/* The system tick runs at the ARM11's base clock */
#define N3DS_TICK_HZ 268111856ull
/* The screens refresh at about 59.83 Hz */
#define N3DS_FRAME_TICKS (N3DS_TICK_HZ * 1000 / 59831)

/* Physical memory */
#define N3DS_FCRAM_PADDR 0x20000000u
#define N3DS_FCRAM_SIZE 0x10000000u    /* 256 MB: we are a New 3DS */
#define N3DS_VRAM_PADDR 0x18000000u
#define N3DS_VRAM_SIZE 0x00600000u
#define N3DS_DSP_PADDR 0x1FF00000u
#define N3DS_DSP_SIZE 0x00080000u

/* Virtual memory of an application */
#define N3DS_CODE_VADDR 0x00100000u
#define N3DS_HEAP_VADDR 0x08000000u
#define N3DS_HEAP_END 0x10000000u      /* the main thread's stack ends here */
#define N3DS_SHMEM_VADDR 0x10000000u   /* shared memory blocks get mapped here */
#define N3DS_SHMEM_END 0x14000000u
#define N3DS_LINEAR_OLD 0x14000000u    /* linear heap, kernels before 2.44 */
#define N3DS_LINEAR_NEW 0x30000000u    /* linear heap, 2.44 on */
#define N3DS_VRAM_VADDR 0x1F000000u
#define N3DS_DSP_VADDR 0x1FF00000u
#define N3DS_CONFIG_VADDR 0x1FF80000u  /* config memory (kernel/firmware info) */
#define N3DS_SHARED_VADDR 0x1FF81000u  /* shared page (time, 3D slider, ...) */
#define N3DS_TLS_VADDR 0x1FF82000u     /* thread local storage, 0x200 per thread */
#define N3DS_TLS_SIZE 0x200u
#define N3DS_IPC_CMDBUF 0x80u          /* offset in a thread's TLS */
#define N3DS_IPC_STATICBUF 0x180u

/* Memory states and permissions as QueryMemory reports them */
enum {
    MS_FREE = 0, MS_RESERVED = 1, MS_IO = 2, MS_STATIC = 3, MS_CODE = 4, MS_PRIVATE = 5,
    MS_SHARED = 6, MS_CONTINUOUS = 7, MS_ALIASED = 8, MS_ALIAS = 9, MS_ALIAS_CODE = 10,
    MS_LOCKED = 11,
};
enum { MP_R = 1, MP_W = 2, MP_X = 4, MP_RW = 3, MP_RX = 5, MP_DONTCARE = 0x10000000 };

/* Result codes. Games treat any value with bit 31 set as a failure; the timeout code is
 * the one they test for by value. The rest follow 3dbrew's result layout. */
#define R_OK 0u
#define R_TIMEOUT 0x09401BFEu
#define R_INVALID_HANDLE 0xD8E007F7u
#define R_INVALID_ADDRESS 0xE0E01BF5u
#define R_MISALIGNED_ADDRESS 0xE0E01BF1u
#define R_MISALIGNED_SIZE 0xE0E01BF2u
#define R_INVALID_COMBINATION 0xE0E01BEEu
#define R_OUT_OF_RANGE 0xE0E01BFDu
#define R_INVALID_ENUM 0xF8C007F4u
#define R_OUT_OF_MEMORY 0xD86007F3u
#define R_OUT_OF_HANDLES 0xD8600413u
#define R_NOT_OWNER 0xD8E0041Fu
#define R_NOT_FOUND 0xD88007FAu
#define R_NOT_IMPLEMENTED 0xF8C007F4u

/* Kernel objects */
enum {
    KO_FREE, KO_PROCESS, KO_THREAD, KO_EVENT, KO_MUTEX, KO_SEMAPHORE, KO_TIMER, KO_ARBITER,
    KO_SHMEM, KO_SESSION, KO_RESLIMIT,
};
enum { RESET_ONESHOT = 0, RESET_STICKY = 1, RESET_PULSE = 2 };

#define N3DS_MAX_OBJS 2048
#define N3DS_MAX_HANDLES 1024
#define N3DS_MAX_THREADS 128
#define N3DS_MAX_WAIT 256

typedef struct {
    u8 type;
    u32 refs;
    union {
        struct { u16 index; } th;
        struct { u8 signaled, reset; } ev;
        struct { s16 owner; u32 count; } mtx;      /* owner = thread index, -1 = free */
        struct { s32 count, max; } sem;
        struct { u8 signaled, reset, active; u64 next, interval; } tm;
        struct {
            u32 paddr;             /* system memory (physical address), or 0 when ... */
            u32 app_va;            /* ... the application made it from its own memory */
            u32 size, my_perm, other_perm;
            u32 mapped_at;         /* where the application mapped it, 0 = not */
            u32 fixed_va;          /* where it goes when the application lets the kernel
                                      pick (address 0), 0 = anywhere free */
        } shm;
        struct { u16 service; u32 data[8]; } ses;  /* data: the service's per-session state */
    } u;
} n3ds_obj;

enum { TH_FREE, TH_READY, TH_WAIT_SYNC, TH_WAIT_ARB, TH_SLEEP, TH_DEAD };

typedef struct {
    u32 r[15], pc, cpsr;
    u32 vfp[32], fpscr, fpexc;
    u32 tpidrurw;
} n3ds_ctx;

typedef struct {
    u8 state;
    u8 wait_all, wait_n;        /* WaitSynchronizationN: all of them / report an index */
    s8 core;
    s32 prio;
    u16 obj;                    /* its kernel object */
    u32 id;
    u32 tls;
    u64 seq;                    /* when it last became ready: FIFO within a priority */
    u64 wake;                   /* tick its wait times out, ~0 = never */
    u32 arb_addr;
    u16 arb_obj;
    u16 nwait;
    u16 wait[N3DS_MAX_WAIT];    /* objects it waits on */
    n3ds_ctx ctx;
} n3ds_thread;

typedef struct n3ds n3ds;

/* APT: the applet manager (application state, parameters between applets) */
typedef struct {
    u16 lock_obj, notify_obj, param_obj;   /* kernel objects, 0 = not made yet */
    int has_param;
    u32 param_sender, param_cmd, param_size;
    u16 param_handle_obj;
    u8 param[0x1000];
    u32 lib_appid;                         /* library applet the game prepared, 0 = none */
    u16 capture_obj;                       /* the screen capture block it got back */
    u16 font_obj;                          /* the shared font block, 0 = not made yet */
} n3ds_apt;

/* GSP: the GPU service. The game queues GPU work in a shared page and hears back
 * through interrupts listed in the same page. */
typedef struct {
    u16 shm_obj, event_obj;       /* 0 = not made / not registered */
    u8 registered;
    u32 reg_off[256], reg_val[256];   /* hardware registers the game wrote */
    int nregs;
    u32 fb[2][8];                 /* per screen, from SetBufferSwap: active, left, right,
                                     stride, format, select, unknown */
    u8 pend_irq[32];              /* GPU work that finishes later: which interrupt, when */
    u64 pend_due[32];
    u32 pend_job[32];             /* the GPU jobs that must be done before it's heard */
    int npend;
} n3ds_gsp;

/* Button bits, as the game sees them */
enum {
    N3DS_KEY_A = 1 << 0, N3DS_KEY_B = 1 << 1, N3DS_KEY_SELECT = 1 << 2, N3DS_KEY_START = 1 << 3,
    N3DS_KEY_RIGHT = 1 << 4, N3DS_KEY_LEFT = 1 << 5, N3DS_KEY_UP = 1 << 6, N3DS_KEY_DOWN = 1 << 7,
    N3DS_KEY_R = 1 << 8, N3DS_KEY_L = 1 << 9, N3DS_KEY_X = 1 << 10, N3DS_KEY_Y = 1 << 11,
    N3DS_KEY_ZL = 1 << 14, N3DS_KEY_ZR = 1 << 15,   /* New 3DS, through ir:rst */
};

/* ir:USER with a Circle Pad Pro on the other end: the New 3DS answers for the one it has
 * built in (its C-stick, ZL and ZR) */
typedef struct {
    u16 shm;                      /* the game's block, held with a ref; 0 = not set up */
    u8 status;                    /* 0 = not connected, 2 = connected */
    u8 streaming;                 /* sending input every period */
    u32 recv_size, capacity;      /* receive area: packet infos, then the data ring */
    u32 begin, count, write_off;  /* oldest packet, packets waiting, next data offset */
    u64 period, next_due;         /* ticks */
} n3ds_ircpp;

/* HID: buttons, circle pad, touch screen and motion, through a shared page */
typedef struct {
    u16 shm_obj;
    u16 events[5];                /* pad 0, pad 1, accelerometer, gyroscope, debug pad */
    u32 buttons, last_buttons;    /* N3DS_KEY_* bits */
    s16 circle_x, circle_y;       /* -156..156 */
    u16 touch_x, touch_y;
    u8 touching;
    u16 ir_events[3];             /* ir:USER receive, send, connection status */
    n3ds_ircpp cpp;
    s16 cstick_x, cstick_y;       /* New 3DS C-stick, -156..156 */
    u16 rst_shm, rst_event;       /* ir:rst: ZL, ZR and the C-stick */
    u32 rst_last;
} n3ds_hid;

/* dsp::DSP: the audio processor. Its firmware isn't run: dsp.c does what the audio
 * firmware does, mixing the game's sources each audio frame (160 samples). */
#define N3DS_AUDIO_RATE 32728     /* samples a second: the 268 MHz clock / 8192 */
#define N3DS_DSP_SOURCES 24
#define N3DS_DSP_QUEUE 8

typedef struct {
    u32 paddr, count;             /* physical address, length in samples */
    u16 seq;                      /* the game's sequence number for it */
    u8 looping, has_adpcm;        /* has_adpcm: start from the decoder state below */
    u16 adpcm_ps;
    s16 adpcm_h[2];
} n3ds_dsp_buf;

typedef struct {
    u8 playing;                   /* the game says play (play status) */
    u8 format;                    /* bits 0-1 channels, 2-3 encoding (PCM8, PCM16, ADPCM) */
    u8 filters;                   /* bit 0 one-pole filter, bit 1 biquad */
    u8 changed;                   /* the current buffer changed since the game last looked */
    u16 sync;                     /* the game's sync count, echoed in the status */
    u16 last_seq;                 /* the last buffer that finished */
    float rate;                   /* source samples per output sample */
    float mix[12];                /* gains into the main, aux 0 and aux 1 buses; per bus: front
                                   * left, front right, back left, back right */
    s16 coef[16];                 /* ADPCM predictor pairs */
    s16 mono[2], biquad[5];       /* filter coefficients (1.15 and 2.14) */
    float mono_y, bq_x[2][2], bq_y[2][2];
    n3ds_dsp_buf cur;             /* the buffer playing, if have_cur */
    u8 have_cur;
    n3ds_dsp_buf queue[N3DS_DSP_QUEUE];
    int queued;
    u32 pos;                      /* samples of cur read so far */
    u16 ps;                       /* ADPCM decoder: frame header, history */
    s16 hist[2];
    s16 s0[2], s1[2];             /* the two samples output falls between */
    float frac;
} n3ds_dsp_src;

typedef struct {
    u16 sem_obj;                  /* event the game waits on for the DSP's semaphore */
    u16 irq_obj[3][4];            /* events per (interrupt, channel) the game registered */
    u8 pipe[4][64];               /* data waiting for the game, per pipe */
    u32 pipe_len[4];
    int running;                  /* the game started audio (state command 0) */
    u64 next_frame;               /* tick of the next audio frame */
    u16 last_counter;             /* frame counter of the configuration last read */
    u8 have_counter;
    float volume;                 /* master volume */
    u8 aux_on[2];                 /* the aux buses: on, and front speakers skip the game's effect */
    u8 aux_bypass[2];
    float aux_return[2];          /* the volume each aux bus comes back into the main bus at */
    n3ds_dsp_src src[N3DS_DSP_SOURCES];
    s16 out[16384 * 2];           /* mixed stereo samples for the frontend (a ring) */
    u32 out_r, out_w;
    struct aac_dec *aac;          /* the firmware's AAC decoder, made on first use */
} n3ds_dsp;

/* System settings the game asks cfg for */
typedef struct {
    u8 language;                  /* 0 Japanese, 1 English, 2 French, ... */
    u8 region;                    /* 0 Japan, 1 Americas, 2 Europe, ... */
    u8 country;                   /* 3dbrew country code */
} n3ds_cfg;

/* fs: archives the game opens. Save data and extra data live in memory as a list of
 * paths (the frontend saves and loads them as one blob each). */
typedef struct {
    char path[256];               /* UTF-8, starts with '/', "" = unused */
    u8 is_dir;
    u8 *data;
    u32 size, cap;
} n3ds_fs_node;

typedef struct {
    u32 kind, key;                /* archive id (4 = save data, 6 = extra data), extdata id */
    int exists;                   /* formatted / created */
    u32 fmt_size, fmt_dirs, fmt_files, fmt_dup;   /* as formatted, for GetFormatInfo */
    n3ds_fs_node *nodes;
    int count;
    int dirty;                    /* changed since the frontend last saved it */
} n3ds_fs_store;

typedef struct {
    n3ds_fs_store stores[8];
    int nstores;
    struct { u32 id; s16 store; u8 used; } arch[32];   /* store -1 = the game's own image,
                                                           -2 - n = system archive n */
    struct { u64 title_id; u8 *data; u32 size; } sys[8];   /* system data titles' RomFS:
                                                              our stand-ins or a user's dumps */
    int nsys;
} n3ds_fs;

/* ldr:ro, the loader for code modules (CROs) that games bring in while they run */
#define N3DS_RO_MAX 64
typedef struct { const char *name; u32 addr; } n3ds_ro_sym;
typedef struct {
    u32 va, buf, size;            /* where it's mapped, the game's buffer behind it, bytes */
    u32 seg_off[8];               /* its segments' offsets before loading, to unload it again */
    u8 nseg;
    u8 linked;                    /* its imports are bound and others may bind to it */
    char name[64];
    n3ds_ro_sym *syms;            /* its named exports, sorted by name */
    char *strs;
    int nsyms;
} n3ds_ro_mod;
typedef struct {
    n3ds_ro_mod mods[N3DS_RO_MAX];   /* [0] is the game's own table (static.crs) once set up */
    int count;
} n3ds_ro;

/* y2r:u, the YUV to RGB converter (y2r.c) */
typedef struct {
    u32 addr, size;               /* where the game's data is, and how many bytes */
    s32 unit, gap;                /* moved unit bytes at a time, skipping gap after each */
} n3ds_y2r_dma;
typedef struct {
    u8 in_fmt, out_fmt, rotation, block;
    u16 width, lines;
    s16 coef[8];
    u16 alpha;
    u8 end_irq;                   /* signal the end event after a conversion */
    u8 ready;                     /* set up with the defaults */
    u16 end_event;
    u16 dither[8];
    n3ds_y2r_dma in[4];           /* Y, U, V, and YUYV together */
    n3ds_y2r_dma out;
} n3ds_y2r;

/* A system service: handles one IPC request in place in cmd (64 words). */
typedef void (*n3ds_service_fn)(n3ds *s, n3ds_obj *session, u32 *cmd);

struct n3ds {
    arm11 cpu;
    u8 **pt;                      /* page table, ARM_PAGES entries */
    u8 **rpt, **wpt;              /* what the CPU reads and writes through: pt, minus the
                                   * pages the GPU's jobs in flight use (mem.c, guards) */
    u8 *guard;                    /* per physical page (FCRAM, then VRAM): GUARD_* bits */
    u32 *guard_mark;              /* the job mark that has to be reached to release it */
    u32 *guard_list, guard_n;     /* the guarded pages */
    u16 *phys_maps;               /* per physical page: how many virtual pages map it */
    int guard_unsafe;             /* a guarded page is also mapped where we can't guard it */
    u32 guard_unsafe_mark;
    u8 *page_state, *page_perm;   /* per virtual page */
    u8 *fcram, *vram, *dsp, *config, *shared, *tls;
    u8 *fcram_used;               /* per FCRAM page: 1 = allocated */
    u32 app_pages;                /* size of the application's FCRAM region, in pages */
    u32 sys_next;                 /* next free page for the system's own allocations */
    u32 app_used;                 /* bytes the application has committed */
    u32 linear_base;
    u32 kernel_version;           /* from the ExHeader, e.g. 0x0232 = 2.50 */
    u8 *font;                     /* the system font (CFNT) games ask APT for, or NULL */
    u32 font_size;

    n3ds_title title;
    n3ds_read_fn read;
    void *read_user;
    n3ds_romfs romfs;
    int has_romfs;

    n3ds_obj objs[N3DS_MAX_OBJS];
    u16 handles[N3DS_MAX_HANDLES];      /* object index + 1, 0 = free */
    u32 handle_gen[N3DS_MAX_HANDLES];
    u16 process_obj, reslimit_obj;

    n3ds_thread threads[N3DS_MAX_THREADS];
    int cur;                      /* thread whose context is in cpu, -1 = none */
    u64 seq;
    u32 next_thread_id;
    u16 timers[64];               /* timer objects that are counting */
    int timer_count;
    u64 idle;                     /* ticks skipped while every thread waited */
    u32 insn_ticks;               /* system ticks per instruction */
    u64 frame_end;
    u64 frames;
    s64 local_ms_base;            /* local wall clock at start, for the shared page's time */

    int halted;                   /* the game ended, crashed or hit something missing */
    char halt_reason[256];

    n3ds_apt apt;
    n3ds_fs fs;
    n3ds_gsp gsp;
    n3ds_hid hid;
    char keyboard_text[64];       /* what the software keyboard types (ASCII); "" = a default */
    n3ds_dsp audio;               /* dsp::DSP state; s->dsp is its memory */
    n3ds_cfg cfg;
    n3ds_ro ro;
    n3ds_y2r y2r;
    struct n3ds_pica *pica;       /* the GPU (pica.h) */

    char service_names[64][12];   /* services the game opened; session -> name */
    int service_count;

    s64 ipc_busy_ns;              /* set by a service during one request: the caller waits this
                                   * long for the reply, like a slow SD card (always 0 between
                                   * requests, so states don't keep it) */
    int trace;                    /* log every system call */
    void (*log)(void *user, const char *line);
    void *log_user;
    u32 log_seen[256];            /* (service << 16 | command) already reported */
    int log_seen_n;
};

/* ───────────── public ───────────── */
/* Loads the game (the image stays open through read/user) and starts its main thread.
 * local_ms_now is the user's wall clock (their time zone) as milliseconds since
 * 1970-01-01 00:00, like a 3DS clock set to local time.
 * Returns NULL with err filled if the image can't be used. */
n3ds *n3ds_create(n3ds_read_fn read, void *user, u64 file_size, char *err, size_t errlen,
                  s64 local_ms_now);
void n3ds_destroy(n3ds *s);
void n3ds_run_frame(n3ds *s);
/* Gives the core the system font (a CFNT file) that games draw their text with; call it
 * before the first frame. The core keeps its own copy. Returns 0, or -1 if the data
 * isn't a font it can use (the games that need one then stop when they ask for it). */
int n3ds_set_shared_font(n3ds *s, const void *data, u32 size);
/* System data titles some games read (Mii resources, the bad word list, ...). The real
 * ones are Nintendo's, so Spark Play can't ship them; the core has its own stand-in for
 * the Mii resources, and a frontend can pass along a dump the user made from their own
 * console, which takes the stand-in's place. data is the title's content as a decrypted
 * NCCH (.app), or its bare RomFS (starting "IVFC"); the core keeps its own copy. Call
 * before the first frame. Returns 0, or -1 if the data isn't either (or the core
 * already holds eight titles). */
int n3ds_set_system_archive(n3ds *s, u64 title_id, const void *data, u32 size);
/* Saves: the game's save data and extra data travel as one blob the frontend keeps in a
 * file. n3ds_save_set loads one before the first frame (0, or -1 if it isn't a save
 * blob; the core then starts with no saves). n3ds_save_dirty says the game wrote since
 * the last n3ds_save_get, which returns a new blob (free it with n3ds_save_free) and
 * marks everything saved. */
int n3ds_save_set(n3ds *s, const void *data, u32 size);
int n3ds_save_dirty(n3ds *s);
void *n3ds_save_get(n3ds *s, u32 *size);
void n3ds_save_free(void *blob);
/* Audio: up to max_frames stereo samples (left, right) mixed since the last call, at
 * N3DS_AUDIO_RATE. Returns how many were written. */
size_t n3ds_audio(n3ds *s, s16 *out, size_t max_frames);
/* Save states: the whole console between two frames as one blob (free it with
 * n3ds_state_free; NULL if out of memory). n3ds_state_load puts one back into a core
 * made from the same game, at any point between frames. It returns 0; -1 if the blob
 * isn't a state of this game from this version of the core (nothing changed then); or
 * -2 if it was damaged in a way only found while loading (the core halts). With
 * keep_clock 0 the game's wall clock goes on from where it is now, rather than jumping
 * back to when the state was made. */
void *n3ds_state_get(n3ds *s, size_t *size);
void n3ds_state_free(void *blob);
int n3ds_state_load(n3ds *s, const void *data, size_t size, int keep_clock);

/* ───────────── internal ───────────── */
void n3ds_log(n3ds *s, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void n3ds_halt(n3ds *s, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static inline u64 n3ds_now(const n3ds *s) { return s->cpu.ticks * s->insn_ticks + s->idle; }
u64 n3ds_ns_to_ticks(s64 ns);

/* mem.c */
int mem_init(n3ds *s);
void mem_free(n3ds *s);
int mem_load_code(n3ds *s);
void mem_map(n3ds *s, u32 va, u8 *host, u32 size, u8 state, u8 perm);
void mem_unmap(n3ds *s, u32 va, u32 size);
u8 *mem_host(n3ds *s, u32 va, u32 len);     /* host pointer if [va, va+len) is in one page run, else NULL */
u32 mem_control(n3ds *s, u32 op, u32 addr0, u32 addr1, u32 size, u32 perm, u32 *out);
void mem_query(n3ds *s, u32 addr, u32 out[5]);
u32 mem_sys_alloc(n3ds *s, u32 size);      /* system FCRAM, returns physical address or 0 */
u8 *mem_phys(n3ds *s, u32 paddr, u32 len);  /* host pointer for physical memory, or NULL */
void mem_update_shared(n3ds *s);

/* kernel.c */
int kernel_init(n3ds *s);
void kernel_run_due(n3ds *s, u64 now);
u64 kernel_next_event(n3ds *s);
void gsp_run_due(n3ds *s, u64 now);
u64 gsp_next_event(const n3ds *s);
int kernel_pick(n3ds *s);
void kernel_switch(n3ds *s, int thread);
int kernel_alive(n3ds *s);
void kernel_svc(void *user, arm11 *cpu, u32 imm);
n3ds_obj *kernel_obj(n3ds *s, u32 handle, int type);
u32 kernel_new_handle(n3ds *s, int obj);
int kernel_new_obj(n3ds *s, int type);
void kernel_obj_put(n3ds *s, int obj);
void kernel_signal_event(n3ds *s, int obj);
void kernel_wake_waiters(n3ds *s);
n3ds_thread *kernel_current(n3ds *s);
u32 kernel_handle_to(n3ds *s, int obj);    /* a new handle to an existing object, 0 = full */
int kernel_new_event(n3ds *s, int reset);  /* an event object only the system holds, -1 = full */
int kernel_new_shmem(n3ds *s, u32 size, u32 other_perm);   /* system memory block, -1 = full */
u32 kernel_free_area(n3ds *s, u32 lo, u32 hi, u32 size);   /* first free range in [lo, hi), 0 = none */
int kernel_obj_index(n3ds *s, u32 handle, int type);       /* -1 = not that kind of handle */
/* Reads (write 0) or writes len bytes at off in a shared memory block; 0 = out of range */
int kernel_shm_io(n3ds *s, n3ds_obj *o, u32 off, void *buf, u32 len, int write);

/* IPC header: command, normal words, translate words */
#define IPC_HDR(cmd, normal, translate) ((u32)(cmd) << 16 | (u32)(normal) << 6 | (u32)(translate))

/* ipc.c */
u32 ipc_connect_port(n3ds *s, const char *name, u32 *handle);
u32 ipc_request(n3ds *s, n3ds_obj *session);
int ipc_find_service(n3ds *s, const char *name);   /* -1 = no such service */
u32 ipc_open_session(n3ds *s, int service, u32 *handle);
/* For services: copy data to the client's static receive buffer id, returns its address
 * (0 if the client set none up). */
u32 ipc_static_out(n3ds *s, int id, const void *data, u32 len);
/* Answers a command a service doesn't know yet: success, nothing else, logged once */
void ipc_stub(n3ds *s, n3ds_obj *session, u32 *cmd);

/* services */
void apt_service(n3ds *s, n3ds_obj *session, u32 *cmd);
void fs_service(n3ds *s, n3ds_obj *session, u32 *cmd);
void fs_file_service(n3ds *s, n3ds_obj *session, u32 *cmd);
void fs_dir_service(n3ds *s, n3ds_obj *session, u32 *cmd);
int fs_init(n3ds *s);
void fs_free(n3ds *s);

/* sysdata.c: our own stand-ins for console data (Mii database, Mii resources) */
u8 *sysdata_mii_db(u32 *size);
u8 *sysdata_mii_res(u32 *size);
void gsp_service(n3ds *s, n3ds_obj *session, u32 *cmd);
void gsp_vblank(n3ds *s);   /* end of a frame: both screens' vblank interrupts */
void hid_service(n3ds *s, n3ds_obj *session, u32 *cmd);
void hid_update(n3ds *s);   /* end of a frame: the input the frontend set, to the game */
void ir_service(n3ds *s, n3ds_obj *session, u32 *cmd);
void irrst_service(n3ds *s, n3ds_obj *session, u32 *cmd);
void dsp_service(n3ds *s, n3ds_obj *session, u32 *cmd);
void dsp_run_due(n3ds *s, u64 now);   /* audio frames that are due */
u64 dsp_next_event(const n3ds *s);
void cfg_service(n3ds *s, n3ds_obj *session, u32 *cmd);
void ro_service(n3ds *s, n3ds_obj *session, u32 *cmd);
void y2r_service(n3ds *s, n3ds_obj *session, u32 *cmd);
void ro_free(n3ds *s);

/* The GPU (pica*.c) */
int pica_init(n3ds *s);
void pica_free(n3ds *s);
void pica_run_list(n3ds *s, u32 va, u32 size);             /* a command list in the game's memory */
void pica_display_transfer(n3ds *s, const u32 *cmd);       /* GX command 3 */
void pica_texture_copy(n3ds *s, const u32 *cmd);           /* GX command 4 */
void pica_memory_fill(n3ds *s, u32 start, u32 value, u32 end, u32 control);   /* GX command 2 */
/* Drawing, display transfers and fills run on their own threads, in order. Anything else
 * that touches the memory they use (DMA, the screens, the "done" interrupt the game waits
 * on) waits for them first: pica_sync for all, pica_sync_to(mark) for the jobs queued
 * before pica_job_mark returned mark. */
void pica_sync(n3ds *s);
u32 pica_job_mark(n3ds *s);
void pica_sync_to(n3ds *s, u32 mark);
u32 pica_jobs_done(n3ds *s);   /* the mark reached so far (no waiting) */
/* At vblank: queues a copy of what both screens show now, for n3ds_screen */
void pica_present(n3ds *s);
/* The picture on a screen (0 = top 400x240, 1 = bottom 320x240) as RGB rows from the top
 * left; 0 if nothing is shown there yet. With the GPU on its own threads this is the
 * frame before the last vblank's, so the game can go on while the GPU finishes. */
int n3ds_screen(n3ds *s, int screen, u8 *rgb);

/* Page guards (mem.c). The GPU's jobs run while the game goes on, so the pages they write
 * are hidden from the CPU, and the ones they read are made read-only, until they are done.
 * Touching one (the CPU through its page table's holes, our services through mem_host and
 * friends) waits for the job first. A page also mapped somewhere we don't watch makes the
 * guards unsafe: then the "done" interrupts wait for the GPU, as they used to. */
enum { GUARD_R = 1, GUARD_W = 2, GUARD_LOST = 4 };
void mem_guard(n3ds *s, const u8 *lo, const u8 *hi, int bits, u32 mark);
void mem_guard_release(n3ds *s);       /* lifts the guards of the jobs done so far */
void mem_guard_drain(n3ds *s);         /* waits for the GPU and lifts every guard */
void mem_set_page(n3ds *s, u32 vpage, u8 *host);  /* the only way to change s->pt */
u8 *mem_cpu_fault(n3ds *s, u32 va, int write);   /* the CPU hit a hole: host byte, or NULL */
u8 *mem_host_gpu(n3ds *s, u32 va, u32 len);      /* mem_host without the guards (GPU jobs) */
const u8 *mem_host_ro(n3ds *s, u32 va, u32 len); /* mem_host for reading only */
const u8 *mem_phys_ro(n3ds *s, u32 pa, u32 len); /* mem_phys for reading, after the GPU's writes */

/* Save states (state.c): pieces write to a growing buffer and read from a bounded one.
 * A short read or a value out of range sets err; the reader then returns zeros. */
typedef struct { u8 *p; size_t n, cap; int err; } n3ds_sw;
typedef struct { const u8 *p; size_t n, at; int err; } n3ds_sr;
void sw_put(n3ds_sw *w, const void *data, size_t n);
static inline void sw_u32(n3ds_sw *w, u32 v) { sw_put(w, &v, 4); }
const u8 *sr_get(n3ds_sr *r, size_t n);    /* n bytes, or NULL (err set) past the end */
void sr_take(n3ds_sr *r, void *out, size_t n);   /* copies, or zeros past the end */
u32 sr_u32(n3ds_sr *r);
void mem_state_save(n3ds *s, n3ds_sw *w);
void mem_state_load(n3ds *s, n3ds_sr *r);
void fs_state_save(n3ds *s, n3ds_sw *w);
void fs_state_load(n3ds *s, n3ds_sr *r);
void ro_state_save(n3ds *s, n3ds_sw *w);
void ro_state_load(n3ds *s, n3ds_sr *r);
void pica_state_save(n3ds *s, n3ds_sw *w);
void pica_state_load(n3ds *s, n3ds_sr *r);

/* Copies between the game's memory and the host, page by page; returns bytes copied
 * (short if the game's buffer runs into unmapped memory) */
u32 mem_copy_out(n3ds *s, u32 va, const void *src, u32 len);
u32 mem_copy_in(n3ds *s, void *dst, u32 va, u32 len);
u32 mem_move(n3ds *s, u32 dst, u32 src, u32 len);   /* inside the game's memory */

#endif

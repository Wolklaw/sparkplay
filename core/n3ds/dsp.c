/* Spark Play 3DS core: dsp::DSP, the audio processor.
 *
 * A game loads the audio firmware (LoadComponent), then talks to it through pipes: it
 * writes a state command to the audio pipe (2), and the firmware answers with the
 * addresses of its structures in DSP memory (3dbrew, "DSP Memory Region"). Those live
 * twice, in two regions the firmware alternates between each audio frame; the game reads
 * whichever has the newer frame counter.
 *
 * Mixing isn't done yet. We answer the handshake with the documented addresses, tick the
 * frame counters and fire the pipe interrupt, so the game's audio thread keeps running
 * and the rest of the game doesn't wait on it. */
#include "n3ds.h"
#include <string.h>

#define PIPE_AUDIO 2
#define IRQ_PIPE 2

/* DSP data memory words map to the ARM at 0x1FF40000 + word * 2 */
#define DSP_TO_ARM(w) (0x1FF40000u + (u32)(w) * 2)
#define REGION1_OFFSET 0x20000u   /* region 1 sits this far after region 0 */
#define FRAME_COUNTER_WORD 0xBFFFu

/* The structure addresses the audio firmware reports, in order (3dbrew) */
static const u16 audio_structs[15] = {
    0xBFFF, /* frame counter */
    0x9E92, /* source configurations */
    0x8680, /* source statuses */
    0xA792, /* ADPCM coefficients */
    0x9430, /* DSP configuration */
    0x8400, /* DSP status */
    0x8540, /* final samples */
    0x9492, /* intermediate mix samples */
    0x8710, /* compressor table */
    0x8410, /* debug */
    0xA912, 0xAA12, 0xAAD2, 0xAC52, 0xAC5C,
};

static void reply(u32 *cmd, u32 id, int normal, int translate, u32 rc) {
    cmd[0] = IPC_HDR(id, normal, translate);
    cmd[1] = rc;
}

static void pipe_push(n3ds_dsp *d, int pipe, const void *data, u32 len) {
    if (pipe < 0 || pipe >= 4) return;
    u32 room = sizeof d->pipe[pipe] - d->pipe_len[pipe];
    if (len > room) len = room;
    memcpy(d->pipe[pipe] + d->pipe_len[pipe], data, len);
    d->pipe_len[pipe] += len;
}

static u32 pipe_pop(n3ds_dsp *d, int pipe, void *out, u32 want) {
    if (pipe < 0 || pipe >= 4) return 0;
    u32 n = want < d->pipe_len[pipe] ? want : d->pipe_len[pipe];
    memcpy(out, d->pipe[pipe], n);
    memmove(d->pipe[pipe], d->pipe[pipe] + n, d->pipe_len[pipe] - n);
    d->pipe_len[pipe] -= n;
    return n;
}

static void irq(n3ds *s, int type, int channel) {
    if (type < 0 || type >= 3 || channel < 0 || channel >= 4) return;
    u16 ev = s->audio.irq_obj[type][channel];
    if (ev) kernel_signal_event(s, ev);
}

/* The game wrote to a pipe: the audio pipe takes state commands */
static void pipe_write(n3ds *s, int pipe, const u8 *data, u32 len) {
    n3ds_dsp *d = &s->audio;
    if (pipe != PIPE_AUDIO || len < 2) return;
    u16 state;   /* a 16-bit state; the rest of the write is padding */
    memcpy(&state, data, 2);
    switch (state) {
    case 0: { /* initialize: answer with the structure addresses */
        u16 msg[16];
        msg[0] = 15;
        memcpy(msg + 1, audio_structs, sizeof audio_structs);
        d->pipe_len[PIPE_AUDIO] = 0;
        pipe_push(d, PIPE_AUDIO, msg, sizeof msg);
        d->running = 1;
        break;
    }
    case 1:   /* shutdown */
        d->running = 0;
        break;
    case 2:   /* wake up */
        d->running = 1;
        break;
    case 3:   /* sleep */
        d->running = 0;
        break;
    }
    irq(s, IRQ_PIPE, PIPE_AUDIO);
}

/* ~3.4 audio frames (160 samples at 32728 Hz) go by per video frame; one tick per video
 * frame is enough while nothing is mixed */
void dsp_update(n3ds *s) {
    n3ds_dsp *d = &s->audio;
    if (s->halted || !d->running) return;
    d->frame++;
    u32 at = DSP_TO_ARM(FRAME_COUNTER_WORD) + (d->frame & 1 ? REGION1_OFFSET : 0);
    u8 *p = mem_phys(s, at, 2);
    if (p) memcpy(p, &d->frame, 2);
    irq(s, IRQ_PIPE, PIPE_AUDIO);
}

void dsp_service(n3ds *s, n3ds_obj *ses, u32 *cmd) {
    n3ds_dsp *d = &s->audio;
    u32 id = cmd[0] >> 16;
    switch (id) {
    case 0x0001:   /* RecvData(register): the firmware says it's ready */
        reply(cmd, id, 2, 0, R_OK);
        cmd[2] = 1;
        return;
    case 0x0002:   /* RecvDataIsReady */
    case 0x0004:   /* SendDataIsEmpty */
        reply(cmd, id, 2, 0, R_OK);
        cmd[2] = 1;
        return;
    case 0x0003:   /* SendData */
    case 0x0007:   /* SetSemaphore */
    case 0x0012:   /* UnloadComponent */
    case 0x0013:   /* FlushDataCache */
    case 0x0014:   /* InvalidateDataCache */
    case 0x0017:   /* SetSemaphoreMask */
    case 0x0021:   /* ForceHeadphoneOut */
        reply(cmd, id, 1, 0, R_OK);
        return;
    case 0x000C:   /* ConvertProcessAddressFromDspDram(word address) */
        reply(cmd, id, 2, 0, R_OK);
        cmd[2] = DSP_TO_ARM(cmd[1] & 0xFFFF);
        return;
    case 0x000D: { /* WriteProcessPipe(pipe, size, data in static buffer) */
        u8 buf[64];
        u32 len = cmd[2] < sizeof buf ? cmd[2] : sizeof buf;
        u32 got = mem_copy_in(s, buf, cmd[4], len);
        if (s->trace) n3ds_log(s, "dsp: pipe %u, %u bytes written", cmd[1], got);
        pipe_write(s, (int)cmd[1], buf, got);
        reply(cmd, id, 1, 0, R_OK);
        return;
    }
    case 0x000E:   /* ReadPipe(pipe, peer, size) */
    case 0x0010: { /* ReadPipeIfPossible(pipe, peer, size): size read, data */
        u8 buf[64];
        u32 want = (cmd[3] & 0xFFFF) < sizeof buf ? (cmd[3] & 0xFFFF) : sizeof buf;
        u32 n = pipe_pop(d, (int)cmd[1], buf, want);
        u32 addr = ipc_static_out(s, 0, buf, n);
        if (s->trace) n3ds_log(s, "dsp: pipe %u, %u of %u bytes read", cmd[1], n, want);
        if (id == 0x0010) {
            reply(cmd, id, 2, 2, R_OK);
            cmd[2] = n;
            cmd[3] = n << 14 | 2;
            cmd[4] = addr;
        } else {
            reply(cmd, id, 1, 2, R_OK);
            cmd[2] = n << 14 | 2;
            cmd[3] = addr;
        }
        return;
    }
    case 0x000F:   /* GetPipeReadableSize(pipe, peer) */
        reply(cmd, id, 2, 0, R_OK);
        cmd[2] = cmd[1] < 4 ? d->pipe_len[cmd[1]] : 0;
        return;
    case 0x0011: { /* LoadComponent(size, program mask, data mask, buffer): loaded */
        u32 desc = cmd[4], addr = cmd[5];
        reply(cmd, id, 2, 2, R_OK);
        cmd[2] = 1;
        cmd[3] = desc;
        cmd[4] = addr;
        return;
    }
    case 0x0015: { /* RegisterInterruptEvents(interrupt, channel, event; 0 = remove) */
        u32 type = cmd[1], ch = cmd[2];
        if (type >= 3 || ch >= 4) {
            reply(cmd, id, 1, 0, 0xD9001806u);   /* out of range */
            return;
        }
        u16 *slot = &d->irq_obj[type][ch];
        if (*slot) kernel_obj_put(s, *slot);
        *slot = 0;
        if (cmd[4]) {
            int ev = kernel_obj_index(s, cmd[4], KO_EVENT);
            if (ev < 0) {
                reply(cmd, id, 1, 0, R_INVALID_HANDLE);
                return;
            }
            s->objs[ev].refs++;
            *slot = (u16)ev;
        }
        reply(cmd, id, 1, 0, R_OK);
        return;
    }
    case 0x0016: { /* GetSemaphoreEventHandle */
        u32 h = 0;
        if (!d->sem_obj) {
            int o = kernel_new_event(s, RESET_ONESHOT);
            if (o > 0) d->sem_obj = (u16)o;
        }
        if (d->sem_obj) h = kernel_handle_to(s, d->sem_obj);
        reply(cmd, id, 1, 2, h ? R_OK : R_OUT_OF_HANDLES);
        cmd[2] = 0;   /* copy handle */
        cmd[3] = h;
        return;
    }
    case 0x001F:   /* GetHeadphoneStatus: none plugged in */
        reply(cmd, id, 2, 0, R_OK);
        cmd[2] = 0;
        return;
    }
    ipc_stub(s, ses, cmd);
}

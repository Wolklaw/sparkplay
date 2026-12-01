/* Spark Play 3DS core: messages between the game and the system services.
 *
 * A game talks to a service through a session handle: it writes a command into its
 * thread's IPC buffer (TLS + 0x80) and calls SendSyncRequest; the reply comes back in the
 * same buffer. Here the services are C functions that answer in place. Sessions to
 * services we don't have yet answer every command with success and log it once, so the
 * log says what to write next.
 *
 * Command layout (3dbrew, "IPC"): word 0 is (command << 16) | (normal words << 6) |
 * translate words, then the normal words, then the translate descriptors. */
#include "n3ds.h"
#include <string.h>

static void srv_service(n3ds *s, n3ds_obj *ses, u32 *cmd);
static void errf_service(n3ds *s, n3ds_obj *ses, u32 *cmd);

static const struct {
    const char *name;
    n3ds_service_fn fn;
} handlers[] = {
    {"srv:", srv_service},
    {"err:f", errf_service},
    {"APT:U", apt_service},
    {"APT:A", apt_service},
    {"APT:S", apt_service},
    {"fs:USER", fs_service},
    {"gsp::Gpu", gsp_service},
    {"hid:USER", hid_service},
    {"hid:SPVR", hid_service},
    {"ir:USER", ir_service},
    {"ir:rst", irrst_service},
    {"dsp::DSP", dsp_service},
    {"cfg:u", cfg_service},
    {"cfg:s", cfg_service},
    {"cfg:i", cfg_service},
    {"ldr:ro", ro_service},
    {"y2r:u", y2r_service},
    {"fs:file", fs_file_service},   /* sessions fs: hands out, never through srv: */
    {"fs:dir", fs_dir_service},
};

static n3ds_service_fn handler_for(const char *name) {
    for (size_t i = 0; i < sizeof handlers / sizeof handlers[0]; i++)
        if (!strcmp(handlers[i].name, name)) return handlers[i].fn;
    return NULL;
}

int ipc_find_service(n3ds *s, const char *name) {
    for (int i = 0; i < s->service_count; i++)
        if (!strcmp(s->service_names[i], name)) return i;
    if (s->service_count >= 64) return -1;
    int i = s->service_count++;
    strncpy(s->service_names[i], name, sizeof s->service_names[i] - 1);
    s->service_names[i][sizeof s->service_names[i] - 1] = 0;
    return i;
}

u32 ipc_open_session(n3ds *s, int service, u32 *handle) {
    int obj = kernel_new_obj(s, KO_SESSION);
    if (obj < 0) return R_OUT_OF_HANDLES;
    s->objs[obj].u.ses.service = (u16)service;
    u32 h = kernel_new_handle(s, obj);
    if (!h) {
        kernel_obj_put(s, obj);
        return R_OUT_OF_HANDLES;
    }
    *handle = h;
    return R_OK;
}

u32 ipc_connect_port(n3ds *s, const char *name, u32 *handle) {
    *handle = 0;
    if (strcmp(name, "srv:") && strcmp(name, "err:f")) {
        n3ds_log(s, "ConnectToPort \"%s\": no such port", name);
        return R_NOT_FOUND;
    }
    int svc = ipc_find_service(s, name);
    if (svc < 0) return R_OUT_OF_HANDLES;
    return ipc_open_session(s, svc, handle);
}

static u8 *cur_tls(n3ds *s) {
    n3ds_thread *t = kernel_current(s);
    return s->tls + (t->tls - N3DS_TLS_VADDR);
}

/* Logs (service, command) the first time it's seen */
static void log_once(n3ds *s, int svc, u32 header, const char *what) {
    u32 key = (u32)svc << 16 | header >> 16;
    for (int i = 0; i < s->log_seen_n; i++)
        if (s->log_seen[i] == key) return;
    if (s->log_seen_n < 256) s->log_seen[s->log_seen_n++] = key;
    n3ds_log(s, "%s %s command %04x (header %08x)", s->service_names[svc], what, header >> 16,
             header);
}

/* Answers a command we don't know with success and no data */
void ipc_stub(n3ds *s, n3ds_obj *ses, u32 *cmd) {
    log_once(s, ses->u.ses.service, cmd[0], "stub:");
    cmd[0] = (cmd[0] & 0xFFFF0000u) | 0x40;
    cmd[1] = R_OK;
}

u32 ipc_request(n3ds *s, n3ds_obj *ses) {
    u8 *buf = cur_tls(s) + N3DS_IPC_CMDBUF;
    u32 cmd[64];
    memcpy(cmd, buf, sizeof cmd);
    if (s->trace)
        n3ds_log(s, "ipc %s %08x %08x %08x %08x", s->service_names[ses->u.ses.service], cmd[0],
                 cmd[1], cmd[2], cmd[3]);
    n3ds_service_fn fn = handler_for(s->service_names[ses->u.ses.service]);
    (fn ? fn : ipc_stub)(s, ses, cmd);
    memcpy(buf, cmd, sizeof cmd);
    return R_OK;
}

u32 ipc_static_out(n3ds *s, int id, const void *data, u32 len) {
    u8 *sb = cur_tls(s) + N3DS_IPC_STATICBUF + id * 8;
    u32 desc, addr;
    memcpy(&desc, sb, 4);
    memcpy(&addr, sb + 4, 4);
    if ((desc & 0xF) != 2 || !addr) return 0;
    u32 room = desc >> 14;
    if (len > room) len = room;
    const u8 *p = data;
    for (u32 i = 0; i < len; i++) arm11_write8(&s->cpu, addr + i, p[i]);
    return addr;
}

/* ───────────── srv: the service manager ───────────── */

static void srv_service(n3ds *s, n3ds_obj *ses, u32 *cmd) {
    u32 id = cmd[0] >> 16;
    switch (id) {
    case 0x0001:   /* RegisterClient */
        cmd[0] = 0x00010040;
        cmd[1] = R_OK;
        return;
    case 0x0002: { /* EnableNotification: a semaphore that counts notifications */
        int obj = kernel_new_obj(s, KO_SEMAPHORE);
        u32 h = obj >= 0 ? kernel_new_handle(s, obj) : 0;
        if (!h) {
            if (obj >= 0) kernel_obj_put(s, obj);
            cmd[0] = 0x00020040;
            cmd[1] = R_OUT_OF_HANDLES;
            return;
        }
        s->objs[obj].u.sem.max = 64;
        cmd[0] = 0x00020042;
        cmd[1] = R_OK;
        cmd[2] = 0;
        cmd[3] = h;
        return;
    }
    case 0x0005: { /* GetServiceHandle: name (8 bytes), length, flags */
        char name[9];
        memcpy(name, &cmd[1], 8);
        u32 len = cmd[3] < 8 ? cmd[3] : 8;
        name[len] = 0;
        int svc = ipc_find_service(s, name);
        u32 h = 0, rc = svc < 0 ? R_OUT_OF_HANDLES : ipc_open_session(s, svc, &h);
        if (rc == R_OK && !handler_for(name)) n3ds_log(s, "service %s opened (stubbed)", name);
        cmd[0] = 0x00050042;
        cmd[1] = rc;
        cmd[2] = 0x10;   /* move handle */
        cmd[3] = h;
        return;
    }
    case 0x0009:   /* Subscribe */
    case 0x000A:   /* Unsubscribe */
    case 0x000C:   /* PublishToSubscriber */
        cmd[0] = id << 16 | 0x40;
        cmd[1] = R_OK;
        return;
    case 0x000B:   /* ReceiveNotification */
        cmd[0] = 0x000B0080;
        cmd[1] = R_OK;
        cmd[2] = 0;
        return;
    case 0x000E:   /* IsServiceRegistered */
        cmd[0] = 0x000E0080;
        cmd[1] = R_OK;
        cmd[2] = 1;
        return;
    }
    ipc_stub(s, ses, cmd);
}

/* ───────────── err:f: fatal errors ───────────── */

static void errf_service(n3ds *s, n3ds_obj *ses, u32 *cmd) {
    if (cmd[0] >> 16 == 0x0001) {   /* ThrowFatalError */
        n3ds_halt(s, "the game reported a fatal error: type %u, result %08x, at %08x",
                  cmd[1] & 0xFF, cmd[2], cmd[3]);
        cmd[0] = 0x00010040;
        cmd[1] = R_OK;
        return;
    }
    ipc_stub(s, ses, cmd);
}

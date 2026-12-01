/* Spark Play 3DS core: APT, the applet manager.
 *
 * APT tells an application when it may run, passes parameters between applets (the
 * HOME Menu, the keyboard, ...) and owns the lock that keeps two applets from changing
 * the system state at once. A game only ever runs alone here, so APT boils down to:
 * hand out the lock and the two events, then, once the game says it's ready (Enable),
 * leave it a "wake up" parameter from the HOME Menu, which is how a real launch starts.
 *
 * The commands are the same on APT:U, APT:A and APT:S (3dbrew, "NS and APT Services"). */
#include "n3ds.h"
#include <string.h>

#define APPID_HOMEMENU 0x101
#define APTCMD_WAKEUP 1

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

/* Leaves a parameter for the game and signals it */
static void post_param(n3ds *s, u32 sender, u32 command) {
    n3ds_apt *a = &s->apt;
    a->has_param = 1;
    a->param_sender = sender;
    a->param_cmd = command;
    a->param_size = 0;
    a->param_handle_obj = 0;
    if (a->param_obj) kernel_signal_event(s, a->param_obj);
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
    cmd[6] = 0;
    cmd[7] = size << 14 | 2;
    cmd[8] = addr;
    if (take) a->has_param = 0;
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
    case 0x0009:   /* IsRegistered(appid): only the game and the HOME Menu exist */
        reply(cmd, id, 2, 0, R_OK);
        cmd[2] = cmd[1] == APPID_HOMEMENU || (cmd[1] & 0xFFF) == 0x300;
        return;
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

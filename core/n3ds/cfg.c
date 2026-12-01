/* Spark Play 3DS core: cfg, the system settings.
 *
 * Games read settings as numbered blocks (3dbrew, "Config Savegame"): the language, the
 * country, the user's name, the 3D camera calibration, ... We answer the ones games use
 * with what the frontend chose (s->cfg) or factory values, and zeros for the rest (zeros
 * also mean "no parental restrictions"). */
#include "n3ds.h"
#include <string.h>

#define COUNTRY_CANADA 18
#define COUNTRY_USA 49

static void reply(u32 *cmd, u32 id, int normal, int translate, u32 rc) {
    cmd[0] = IPC_HDR(id, normal, translate);
    cmd[1] = rc;
}

/* Fills block `blk` into out (size bytes, already zeroed) */
static void block(n3ds *s, u32 blk, u8 *out, u32 size) {
    switch (blk) {
    case 0x00050005: { /* stereo camera calibration, the factory values */
        static const float cam[8] = {62.0f, 289.0f, 76.80000305f, 46.08000183f,
                                     10.0f, 5.0f, 55.58000183f, 21.56999969f};
        memcpy(out, cam, size < sizeof cam ? size : sizeof cam);
        return;
    }
    case 0x000A0000: { /* user name, UTF-16, then the bad-word flag */
        static const char name[] = "Spark";
        for (u32 i = 0; name[i] && i * 2 + 1 < size && i < 10; i++) out[i * 2] = (u8)name[i];
        return;
    }
    case 0x000A0001:   /* birthday: month, day */
        if (size >= 2) out[0] = out[1] = 1;
        return;
    case 0x000A0002:   /* language */
        if (size >= 1) out[0] = s->cfg.language;
        return;
    case 0x000B0000:   /* country: unknown, unknown, province, country */
        if (size >= 4) {
            out[2] = 1;
            out[3] = s->cfg.country;
        }
        return;
    case 0x000B0001: { /* the country's name, UTF-16, 0x40 bytes for each of 16 languages */
        const char *name = s->cfg.country == COUNTRY_USA ? "United States"
                         : s->cfg.country == COUNTRY_CANADA ? "Canada" : "";
        for (u32 lang = 0; lang < 16; lang++)
            for (u32 i = 0; name[i] && i < 31 && lang * 0x40 + i * 2 + 1 < size; i++)
                out[lang * 0x40 + i * 2] = (u8)name[i];
        return;
    }
    case 0x000B0002:   /* the province's name (same layout): left empty */
    case 0x000B0003:   /* the province's coordinates: left zero */
        return;
    case 0x00070001:   /* sound output: stereo */
        if (size >= 1) out[0] = 1;
        return;
    case 0x000D0000:   /* accepted EULA version: the newest */
        if (size >= 2) out[0] = out[1] = 0x7F;
        return;
    case 0x000F0004:   /* system model: New 3DS */
        if (size >= 1) out[0] = 2;
        return;
    case 0x00030001:   /* user time offset */
    case 0x000C0000:   /* parental controls: none */
    case 0x000C0001:
    case 0x00050001:   /* backlight */
        return;
    }
    n3ds_log(s, "cfg: block %08x (%u bytes) not known, zeros", blk, size);
}

/* GetConfigInfoBlk2/8: size, block id, then the output buffer's descriptor and address */
static void get_block(n3ds *s, u32 *cmd, u32 id) {
    u32 size = cmd[1], blk = cmd[2], desc = cmd[3], addr = cmd[4];
    u8 buf[0x800];   /* the largest block, the country and province names */
    if (size > sizeof buf) size = sizeof buf;
    memset(buf, 0, size);
    block(s, blk, buf, size);
    mem_copy_out(s, addr, buf, size);
    reply(cmd, id, 1, 2, R_OK);
    cmd[2] = desc;
    cmd[3] = addr;
}

void cfg_service(n3ds *s, n3ds_obj *ses, u32 *cmd) {
    u32 id = cmd[0] >> 16;
    switch (id) {
    case 0x0001:   /* GetConfigInfoBlk2 */
    case 0x0401:   /* GetConfigInfoBlk8 (cfg:s, cfg:i) */
    case 0x0801:
        get_block(s, cmd, id);
        return;
    case 0x0002:   /* SecureInfoGetRegion */
    case 0x0406:
    case 0x0816:
        reply(cmd, id, 2, 0, R_OK);
        cmd[2] = s->cfg.region;
        return;
    case 0x0003:   /* GenHashConsoleUnique(salt): any stable value */
        reply(cmd, id, 3, 0, R_OK);
        cmd[2] = 0x53504B31u ^ (cmd[1] & 0xFFFFF);
        cmd[3] = 0x00000001u;
        return;
    case 0x0004:   /* GetRegionCanadaUSA */
        reply(cmd, id, 2, 0, R_OK);
        cmd[2] = s->cfg.country == COUNTRY_CANADA || s->cfg.country == COUNTRY_USA;
        return;
    case 0x0005:   /* GetSystemModel: New 3DS */
        reply(cmd, id, 2, 0, R_OK);
        cmd[2] = 2;
        return;
    case 0x0006:   /* GetModelNintendo2DS: 1 = not a 2DS */
        reply(cmd, id, 2, 0, R_OK);
        cmd[2] = 1;
        return;
    }
    ipc_stub(s, ses, cmd);
}

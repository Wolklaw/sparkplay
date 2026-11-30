/* The sc_ API: picks the GB or GBA core for a ROM and forwards every call to it. */
#include <stdlib.h>
#include "spark_core.h"
#include "gb/gb.h"
#include "gba/gba.h"

struct sc_core {
    int family;          /* SC_GB (also used for GBC) or SC_GBA */
    void *impl;
};

#define GB(c) ((gb_core *)(c)->impl)
#define GBA(c) ((gba_core *)(c)->impl)
#define FWD(c, gbcall, gbacall) ((c)->family == SC_GBA ? (gbacall) : (gbcall))

sc_core *sc_create(const uint8_t *rom, size_t rom_len, const uint8_t *bios, size_t bios_len,
                   int force_dmg) {
    sc_core *c = calloc(1, sizeof *c);
    if (!c)
        return NULL;
    if (gba_detect(rom, rom_len)) {
        c->family = SC_GBA;
        c->impl = gba_create(rom, rom_len, bios, bios_len, force_dmg);
    } else if (gb_detect(rom, rom_len)) {
        c->family = SC_GB;
        c->impl = gb_create(rom, rom_len, bios, bios_len, force_dmg);
    }
    if (!c->impl) {
        free(c);
        return NULL;
    }
    return c;
}

void sc_destroy(sc_core *c) {
    if (!c)
        return;
    sc_unlink(c);
    FWD(c, (gb_destroy(GB(c)), 0), (gba_destroy(GBA(c)), 0));
    free(c);
}

int sc_system(const sc_core *c) { return FWD(c, gb_system(GB(c)), gba_system(GBA(c))); }
const char *sc_title(const sc_core *c) { return FWD(c, gb_title(GB(c)), gba_title(GBA(c))); }
void sc_reset(sc_core *c) { FWD(c, (gb_reset(GB(c)), 0), (gba_reset(GBA(c)), 0)); }
void sc_set_keys(sc_core *c, uint32_t k) {
    FWD(c, (gb_set_keys(GB(c), k), 0), (gba_set_keys(GBA(c), k), 0));
}
void sc_run_frame(sc_core *c) { FWD(c, (gb_run_frame(GB(c)), 0), (gba_run_frame(GBA(c)), 0)); }
const uint32_t *sc_framebuffer(const sc_core *c, int *w, int *h) {
    return FWD(c, gb_framebuffer(GB(c), w, h), gba_framebuffer(GBA(c), w, h));
}
size_t sc_audio(sc_core *c, int16_t *out, size_t max) {
    return FWD(c, gb_audio(GB(c), out, max), gba_audio(GBA(c), out, max));
}
size_t sc_save_size(const sc_core *c) { return FWD(c, gb_save_size(GB(c)), gba_save_size(GBA(c))); }
size_t sc_save_get(const sc_core *c, uint8_t *out, size_t max) {
    return FWD(c, gb_save_get(GB(c), out, max), gba_save_get(GBA(c), out, max));
}
int sc_save_put(sc_core *c, const uint8_t *d, size_t len) {
    return FWD(c, gb_save_put(GB(c), d, len), gba_save_put(GBA(c), d, len));
}
int sc_save_dirty(sc_core *c) { return FWD(c, gb_save_dirty(GB(c)), gba_save_dirty(GBA(c))); }
size_t sc_state_size(const sc_core *c) {
    return FWD(c, gb_state_size(GB(c)), gba_state_size(GBA(c)));
}
size_t sc_state_save(const sc_core *c, uint8_t *out, size_t max) {
    return FWD(c, gb_state_save(GB(c), out, max), gba_state_save(GBA(c), out, max));
}
int sc_state_load(sc_core *c, const uint8_t *d, size_t len) {
    return FWD(c, gb_state_load(GB(c), d, len), gba_state_load(GBA(c), d, len));
}
void sc_set_rtc_offset(sc_core *c, int64_t s) {
    FWD(c, (gb_set_rtc_offset(GB(c), s), 0), (gba_set_rtc_offset(GBA(c), s), 0));
}

#define MAX_LINK 4

int sc_link(sc_core **cores, int n) {
    if (n < 2 || n > MAX_LINK)
        return -1;
    void *impl[MAX_LINK];
    for (int i = 0; i < n; i++) {
        if (cores[i]->family != cores[0]->family)
            return -1;
        impl[i] = cores[i]->impl;
    }
    if (cores[0]->family == SC_GBA)
        return gba_link((gba_core **)impl, n);
    if (n != 2)
        return -1;
    return gb_link((gb_core **)impl, n);
}

void sc_unlink(sc_core *c) { FWD(c, (gb_unlink(GB(c)), 0), (gba_unlink(GBA(c)), 0)); }

void sc_run_frame_linked(sc_core **cores, int n) {
    void *impl[MAX_LINK];
    if (n < 1 || n > MAX_LINK)
        return;
    for (int i = 0; i < n; i++)
        impl[i] = cores[i]->impl;
    if (cores[0]->family == SC_GBA)
        gba_run_frame_linked((gba_core **)impl, n);
    else
        gb_run_frame_linked((gb_core **)impl, n);
}

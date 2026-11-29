/* Game Boy / Game Boy Color core. Same contract as spark_core.h with gb_ names. */
#ifndef SPARK_GB_H
#define SPARK_GB_H

#include <stddef.h>
#include <stdint.h>

#include "../spark_core.h"

typedef struct gb_core gb_core;

/* SC_GB, SC_GBC or 0 if this is not a Game Boy ROM. */
int gb_detect(const uint8_t *rom, size_t len);

gb_core *gb_create(const uint8_t *rom, size_t rom_len, const uint8_t *bios, size_t bios_len,
                   int force_dmg);
void gb_destroy(gb_core *g);
int gb_system(const gb_core *g);
const char *gb_title(const gb_core *g);
void gb_reset(gb_core *g);

void gb_set_keys(gb_core *g, uint32_t pressed);
void gb_run_frame(gb_core *g);
const uint32_t *gb_framebuffer(const gb_core *g, int *w, int *h);
size_t gb_audio(gb_core *g, int16_t *out, size_t max_frames);

size_t gb_save_size(const gb_core *g);
size_t gb_save_get(const gb_core *g, uint8_t *out, size_t max);
int gb_save_put(gb_core *g, const uint8_t *data, size_t len);
int gb_save_dirty(gb_core *g);

size_t gb_state_size(const gb_core *g);
size_t gb_state_save(const gb_core *g, uint8_t *out, size_t max);
int gb_state_load(gb_core *g, const uint8_t *data, size_t len);

void gb_set_rtc_offset(gb_core *g, int64_t seconds);

int gb_link(gb_core **cores, int n);
void gb_unlink(gb_core *g);
void gb_run_frame_linked(gb_core **cores, int n);

#endif

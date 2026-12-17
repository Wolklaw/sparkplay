/* Reading GameCube discs (disc.c): plain images (.iso, .gcm) and Dolphin's compressed
 * formats (.rvz, .wia), giving back the disc's bytes as the drive would read them. */
#ifndef GC_DISC_H
#define GC_DISC_H

#include <stdint.h>

typedef struct gc_disc gc_disc;

/* path is UTF-8. Returns NULL with err filled (a sentence for the user) if the file can't
 * be opened or isn't a disc image this reads. */
gc_disc *disc_open(const char *path, char *err, int errlen);
void disc_close(gc_disc *d);
/* The size of the whole disc in bytes (1,459,978,240 for a full GameCube disc), or where the
 * last overlay ends if that's further */
uint64_t disc_size(gc_disc *d);
/* Reads len bytes at offset into buf. Returns 0, or -1 if the image is damaged or the
 * range is past the end (buf is then undefined). */
int disc_read(gc_disc *d, uint64_t offset, void *buf, uint32_t len);
/* From now on, reads of the len bytes at offset give these instead of the image's. It may lie
 * past the image's end: a seed adds its files there. Later ones win. data is copied. Returns
 * 0, or -1. */
int disc_overlay(gc_disc *d, uint64_t offset, const void *data, uint32_t len);

#endif

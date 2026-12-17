/* Majora's Mask's masks, taken from a Majora's Mask ROM (N64 US) so Ocarina of Time can draw them on
 * Link (OOT_ENH_MM_MASK). The masks' models are read out of the ROM the player supplies; nothing of
 * Majora's Mask is in this source. See mm_masks.c. */
#ifndef MM_MASKS_H
#define MM_MASKS_H

#include "n64.h"

#define MM_MASK_COUNT 24          /* Majora's Mask's mask numbers 1..24, Mask of Truth to Deku */

/* Where the image goes in the guest's RAM (physical): in the expansion pak's 4 MB, past where an
 * 8 MB Ocarina of Time ends its frame buffers (0x44BE80) and short of the randomizer's models
 * (0x600000, rando/oot_run.py). The image is about 0xAB000 bytes. */
#define MM_MASKS_AT 0x00480000u
#define MM_MASKS_ROOM 0x00100000u

typedef struct mm_masks {
    u8 *img;                      /* the image as it goes in RAM at MM_MASKS_AT, or NULL */
    u32 size;
    u32 dl[MM_MASK_COUNT];        /* each mask's display list (physical address), 0 = can't be drawn */
    u32 scale_mtx;                /* a matrix slot in the image the drawer may write (physical) */
} mm_masks;

/* Builds the image from a Majora's Mask N64 US ROM (big-endian .z64, byte-swapped .v64 or
 * little-endian .n64). Returns how many masks can be drawn, 0 if the ROM isn't that game. */
int mm_masks_build(mm_masks *m, const u8 *rom, size_t len);
void mm_masks_free(mm_masks *m);
/* 1 when the image is in the guest's RAM, put there now if the room for it is free (all zero) or
 * holds an older copy; 0 if something else is using the room. */
int mm_masks_place(n64 *n, const mm_masks *m);

#endif

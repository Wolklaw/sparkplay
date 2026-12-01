/* Spark Play 3DS core: an AAC-LC decoder (ISO/IEC 14496-3, the low complexity profile).
 *
 * The audio firmware decodes AAC for games (their music, mostly) through the DSP's
 * binary pipe; dsp.c hands each ADTS frame here. Everything the LC profile has is
 * decoded: all element types, all 11 spectral codebooks with escapes, pulse data,
 * mid/side and intensity stereo, perceptual noise substitution, temporal noise shaping,
 * long, start, stop and short windows with sine and KBD shapes. More than two channels
 * are mixed down to stereo. The coupling channel element is read past but not applied.
 * Not decoded: other profiles (Main prediction, SSR, LTP) and SBR/PS extensions. */
#ifndef N3DS_AAC_H
#define N3DS_AAC_H

#include "arm11.h"

#define AAC_MAX_CH 8
#define AAC_FRAME 1024             /* samples per channel in a raw data block */

typedef struct aac_dec aac_dec;

typedef struct {
    int sample_rate;               /* Hz */
    int channels;                  /* channels in the stream */
    int blocks;                    /* raw data blocks decoded, AAC_FRAME samples each */
    u32 frame_bytes;               /* length of the ADTS frame */
} aac_info;

aac_dec *aac_new(void);
void aac_free(aac_dec *d);
void aac_reset(aac_dec *d);        /* a new stream: forget the previous frame's overlap */

/* Decodes one ADTS frame from data (len bytes) into 16-bit samples, left and right
 * (a mono stream goes to both), at most max samples each. Returns the samples per
 * channel written, or -1 if the frame is broken or not AAC-LC (info still says what
 * the header claimed if it could be read). */
int aac_decode_adts(aac_dec *d, const u8 *data, u32 len, s16 *left, s16 *right, u32 max,
                    aac_info *info);

/* Save states: the decoder's state between frames in aac_state_size() bytes.
 * aac_state_load returns -1 (nothing changed) if the bytes can't be a decoder's. */
size_t aac_state_size(void);
void aac_state_save(const aac_dec *d, u8 *out);
int aac_state_load(aac_dec *d, const u8 *in);

#endif

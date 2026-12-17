/* A Zstandard decoder (zstd.c), written from RFC 8878. Frames only: no dictionaries, and
 * the window isn't limited (the whole output stays in the caller's buffer, so matches can
 * reach back as far as the frame started). */
#ifndef GC_ZSTD_H
#define GC_ZSTD_H

#include <stddef.h>
#include <stdint.h>

typedef struct zstd_dctx zstd_dctx;

/* A decoder holds scratch memory (the entropy tables); reuse one for many calls. Not
 * thread-safe: one context per thread. */
zstd_dctx *zstd_dctx_new(void);
void zstd_dctx_free(zstd_dctx *z);

/* Decodes every frame in src (skippable frames are skipped) into dst, back to back.
 * Returns the number of bytes written, or -1 if the data is corrupt, uses a dictionary, or
 * doesn't fit in dstcap. Content checksums are verified when a frame has one. */
int64_t zstd_decompress(zstd_dctx *z, const void *src, size_t srclen, void *dst, size_t dstcap);

#endif

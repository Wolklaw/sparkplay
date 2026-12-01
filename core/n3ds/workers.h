/* Spark Play 3DS core: a small pool of helper threads.
 *
 * workers_run splits one job into parts: the helpers take parts 1..n and the caller
 * takes part 0, and it returns when every part is done. */
#ifndef N3DS_WORKERS_H
#define N3DS_WORKERS_H

typedef struct n3ds_workers n3ds_workers;
typedef void (*workers_fn)(void *ctx, int part, int parts);

int workers_cpus(void);                    /* logical CPUs, at least 1 */
n3ds_workers *workers_new(int helpers);    /* NULL if threads can't start */
int workers_parts(const n3ds_workers *w);  /* helpers + 1 */
void workers_run(n3ds_workers *w, workers_fn fn, void *ctx);
void workers_free(n3ds_workers *w);

#endif

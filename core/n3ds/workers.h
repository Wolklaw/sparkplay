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

/* A stream: threads that each work through the same ordered ring of jobs, so the caller
 * can queue work and carry on. Every job runs once per thread (fn gets the job's slot and
 * the thread's part), the threads in order but not in step: thread 2 may be three jobs
 * ahead of thread 5. A job pushed with wait set starts on each thread only once every
 * thread has finished the first `after` jobs (after <= its own number), for work that
 * reads what other parts of earlier jobs write. One thread (the producer) queues:
 * stream_slot gives the slot to fill (waiting while the ring is full), stream_push hands
 * it over; the job's number is stream_pushed() just before the push. */
typedef struct n3ds_stream n3ds_stream;
typedef void (*stream_fn)(void *ctx, unsigned slot, int part, int parts);

n3ds_stream *stream_new(int threads, unsigned ring, stream_fn fn, void *ctx);   /* NULL if none start */
int stream_parts(const n3ds_stream *st);
unsigned stream_slot(n3ds_stream *st);
void stream_push(n3ds_stream *st, int wait, unsigned after);
void stream_sync(n3ds_stream *st);         /* waits until every queued job is done */
unsigned stream_pushed(const n3ds_stream *st);         /* jobs queued so far */
unsigned stream_completed(const n3ds_stream *st);      /* jobs every thread has finished */
void stream_sync_to(n3ds_stream *st, unsigned jobs);   /* waits for the first `jobs` of them */
void stream_free(n3ds_stream *st);         /* finishes the queue, then stops the threads */

#endif

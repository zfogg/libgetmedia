#ifndef GETMEDIA_INTERNAL_RUNTIME_H
#define GETMEDIA_INTERNAL_RUNTIME_H

#include <curl/curl.h>
#include <stddef.h>
#include <stdint.h>

typedef struct gm_runtime gm_runtime;

typedef struct gm_task gm_task;

typedef struct gm_task gm_stream;

/* Called once on the runtime thread. Bytes remain valid while task is held.
 * Callbacks may submit work or cancel tasks, but must not close the runtime. */
typedef void (*gm_task_done_fn)(gm_task *task, CURLcode code, long status,
                                const unsigned char *bytes, size_t length,
                                void *user);

int gm_runtime_create(int allow_private, gm_runtime **out);

/* Internal references keep the runtime allocation alive after close. They do
 * not keep it open or permit submissions after close. */
void gm_runtime_retain(gm_runtime *runtime);

void gm_runtime_release(gm_runtime *runtime);

int gm_runtime_is_loop_thread(gm_runtime *runtime);

/* Thread-safe shutdown observation for retained runtime users. */
int gm_runtime_is_stopping(gm_runtime *runtime);

/* Copies url. Accepted work invokes done exactly once, possibly before return.
 * max_bytes bounds retained response data. The returned task is caller-owned.
 */
int gm_runtime_get(gm_runtime *runtime, const char *url, long timeout_ms,
                   size_t max_bytes, gm_task_done_fn done, void *user,
                   gm_task **out);

int gm_runtime_get_range(gm_runtime *runtime, const char *url, long timeout_ms,
                         size_t max_bytes, uint64_t offset, uint64_t length,
                         gm_task_done_fn done, void *user, gm_task **out);

/* Probe metadata is borrowed from task and valid while task is held. */
int gm_runtime_probe(gm_runtime *runtime, const char *url, long timeout_ms,
                     gm_task_done_fn done, void *user, gm_task **out);

void gm_task_probe_metadata(gm_task *task, uint64_t *total, const char **etag);

void gm_task_retain(gm_task *task);

void gm_task_release(gm_task *task);

void gm_task_cancel(gm_task *task);

/* Open a bounded pull stream. Capacity must be at least CURL_MAX_WRITE_SIZE.
 * A caller owns the returned handle and must close it. Reads block the calling
 * thread, never the runtime thread. Only one reader may be active at a time.
 * Each thread must hold a task reference while using the stream. Close cancels
 * pending reads and releases its caller's reference. */
int gm_runtime_open_stream(gm_runtime *runtime, const char *url,
                           long timeout_ms, size_t capacity, gm_stream **out);

int gm_runtime_open_youtube_post(gm_runtime *runtime, const char *url,
                                 const char *body, const char *visitor,
                                 long timeout_ms, size_t capacity,
                                 gm_stream **out);

int gm_runtime_open_validated_range(gm_runtime *runtime, const char *url,
                                    long timeout_ms, size_t capacity,
                                    uint64_t offset, uint64_t length,
                                    const char *strong_etag, gm_stream **out);

/* Returns 0 for bytes, 1 for EOF, -1 for error. Bytes can be returned before
 * a later error; on error *error receives the transport status. */
int gm_stream_read(gm_stream *stream, void *buffer, size_t capacity,
                   size_t *read_count, CURLcode *error);

void gm_stream_close(gm_stream *stream);

/* Close from a non-runtime thread, cancel/drain all work and join. A submitter
 * racing with close must hold its own runtime reference; it is rejected once
 * shutdown starts. Retained task handles remain releasable. */
int gm_runtime_close(gm_runtime *runtime);

#endif

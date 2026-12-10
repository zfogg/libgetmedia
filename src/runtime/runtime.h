#ifndef GETMEDIA_INTERNAL_RUNTIME_H
#define GETMEDIA_INTERNAL_RUNTIME_H

#include <curl/curl.h>
#include <stddef.h>

typedef struct gm_runtime gm_runtime;
typedef struct gm_task gm_task;
/* Called once on the runtime thread. Bytes remain valid while task is held.
 * Callbacks may submit work or cancel tasks, but must not close the runtime. */
typedef void (*gm_task_done_fn)(gm_task *task, CURLcode code, long status,
                                const unsigned char *bytes, size_t length,
                                void *user);

int gm_runtime_create(int allow_private, gm_runtime **out);
/* Copies url. Accepted work invokes done exactly once, possibly before return.
 * max_bytes bounds retained response data. The returned task is caller-owned.
 */
int gm_runtime_get(gm_runtime *runtime, const char *url, long timeout_ms,
                   size_t max_bytes, gm_task_done_fn done, void *user,
                   gm_task **out);
void gm_task_retain(gm_task *task);
void gm_task_release(gm_task *task);
void gm_task_cancel(gm_task *task);
/* Close from a non-runtime thread, cancel/drain all work and join. No new
 * submissions may race with close; retained task handles remain releasable. */
int gm_runtime_close(gm_runtime *runtime);

#endif

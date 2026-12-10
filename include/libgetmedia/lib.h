#ifndef GETMEDIA_LIB_H
#define GETMEDIA_LIB_H

#include <libgetmedia/export.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** A prime iterator. Each instance is owned by the caller. */
typedef struct getmedia_iterator getmedia_iterator;

typedef enum getmedia_status {
  GETMEDIA_OK = 0,
  GETMEDIA_INVALID_ARGUMENT,
  GETMEDIA_OUT_OF_MEMORY,
  GETMEDIA_EXHAUSTED,
  GETMEDIA_STOPPED
} getmedia_status;

/** Called synchronously with each prime and the caller's context. Return
 * nonzero to continue, or zero to stop the traversal. The callback and context
 * are borrowed for the duration of the call and are never retained. */
typedef int (*getmedia_prime_callback)(uint64_t prime, void *context);

/** Create an iterator. Destroy it with getmedia_iterator_destroy.
 * Independent iterators may be used concurrently; access to one iterator must
 * be synchronized by the caller. The output is NULL on failure. */
GETMEDIA_EXPORT getmedia_status
getmedia_iterator_create(getmedia_iterator **out);
/** Write the next prime to out. No ownership is transferred. */
GETMEDIA_EXPORT getmedia_status
getmedia_iterator_next(getmedia_iterator *iterator, uint64_t *out);
/** Destroy an iterator. NULL is accepted. */
GETMEDIA_EXPORT void
getmedia_iterator_destroy(getmedia_iterator *iterator);
/** Find the one-based nth prime. Zero is invalid. */
GETMEDIA_EXPORT getmedia_status getmedia_nth(uint64_t n,
                                                         uint64_t *out);
/** Fill count caller-owned entries with the first count primes. NULL is valid
 * only for count zero. */
GETMEDIA_EXPORT getmedia_status getmedia_first(size_t count,
                                                           uint64_t *out);
/** Visit the first count primes in order, without storing the result list.
 * A zero count succeeds without invoking the callback. callback must be
 * non-NULL; context may be NULL. Returns GETMEDIA_STOPPED if the callback
 * stops the traversal, or the iterator error if generation fails. Independent
 * calls can run concurrently when their callbacks and contexts permit it. */
GETMEDIA_EXPORT getmedia_status getmedia_for_each_prime(
    uint64_t count, getmedia_prime_callback callback, void *context);
/** Return a library-owned, immutable version string valid for the process
 * lifetime. */
GETMEDIA_EXPORT const char *getmedia_version(void);

#ifdef __cplusplus
}
#endif
#endif

#ifndef CXX_TEMPLATE_LIB_H
#define CXX_TEMPLATE_LIB_H

#include <cxx-template/export.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** A prime iterator. Each instance is owned by the caller. */
typedef struct cxx_template_iterator cxx_template_iterator;

typedef enum cxx_template_status {
  CXX_TEMPLATE_OK = 0,
  CXX_TEMPLATE_INVALID_ARGUMENT,
  CXX_TEMPLATE_OUT_OF_MEMORY,
  CXX_TEMPLATE_EXHAUSTED,
  CXX_TEMPLATE_STOPPED
} cxx_template_status;

/** Called synchronously with each prime and the caller's context. Return
 * nonzero to continue, or zero to stop the traversal. The callback and context
 * are borrowed for the duration of the call and are never retained. */
typedef int (*cxx_template_prime_callback)(uint64_t prime, void *context);

/** Create an iterator. Destroy it with cxx_template_iterator_destroy.
 * Independent iterators may be used concurrently; access to one iterator must
 * be synchronized by the caller. The output is NULL on failure. */
CXX_TEMPLATE_EXPORT cxx_template_status
cxx_template_iterator_create(cxx_template_iterator **out);
/** Write the next prime to out. No ownership is transferred. */
CXX_TEMPLATE_EXPORT cxx_template_status
cxx_template_iterator_next(cxx_template_iterator *iterator, uint64_t *out);
/** Destroy an iterator. NULL is accepted. */
CXX_TEMPLATE_EXPORT void
cxx_template_iterator_destroy(cxx_template_iterator *iterator);
/** Find the one-based nth prime. Zero is invalid. */
CXX_TEMPLATE_EXPORT cxx_template_status cxx_template_nth(uint64_t n,
                                                         uint64_t *out);
/** Fill count caller-owned entries with the first count primes. NULL is valid
 * only for count zero. */
CXX_TEMPLATE_EXPORT cxx_template_status cxx_template_first(size_t count,
                                                           uint64_t *out);
/** Visit the first count primes in order, without storing the result list.
 * A zero count succeeds without invoking the callback. callback must be
 * non-NULL; context may be NULL. Returns CXX_TEMPLATE_STOPPED if the callback
 * stops the traversal, or the iterator error if generation fails. Independent
 * calls can run concurrently when their callbacks and contexts permit it. */
CXX_TEMPLATE_EXPORT cxx_template_status cxx_template_for_each_prime(
    uint64_t count, cxx_template_prime_callback callback, void *context);
/** Return a library-owned, immutable version string valid for the process
 * lifetime. */
CXX_TEMPLATE_EXPORT const char *cxx_template_version(void);

#ifdef __cplusplus
}
#endif
#endif

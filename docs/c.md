# C API

Include `<libgetmedia/lib.h>` and link to the installed static or shared
CMake target. Create an iterator with `getmedia_iterator_create`,
read values with `getmedia_iterator_next`, and release it with
`getmedia_iterator_destroy`. Outputs are owned by the caller. Independent
iterators can be used from different threads; callers must synchronize access
to a shared iterator.

To process the first N primes without allocating an output array, pass a
callback and optional context to `getmedia_for_each_prime`. The callback is
called synchronously for each value; return nonzero to continue or zero to
stop. A stopped traversal returns `GETMEDIA_STOPPED`. A zero count invokes
no callbacks. The existing iterator interface is useful when the caller wants
to pull values at its own pace.

```c
#include <inttypes.h>
#include <libgetmedia/lib.h>
#include <stdio.h>

static int print_prime(uint64_t prime, void *context) {
  FILE *stream = context;
  return fprintf(stream, "%" PRIu64 "\n", prime) >= 0;
}

/* getmedia_for_each_prime(10, print_prime, stdout); */
```

The example uses a segmented Sieve of Eratosthenes. Each segment covers 32,768
integers; a temporary base sieve covers values through the square root of the
segment's upper bound. Memory is O(segment size + sqrt(upper bound)), and the
base sieve is recomputed per segment for simplicity. Very large inputs can
exhaust memory before reaching the `uint64_t` limit; the API reports errors.

See the [repository README](https://github.com/zfogg/libgetmedia#readme) for
setup, installation, examples and command-line usage.

For site support, see the [built-in extractor interface](extractors.md).

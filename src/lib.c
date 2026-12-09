#include <cxx-template/lib.h>
#include <recast/recast.h>

#include <stdlib.h>
#include <string.h>

enum { SEGMENT_SIZE = 32768 };

struct cxx_template_iterator {
  uint64_t low;
  size_t position;
  size_t length;
  unsigned char composite[SEGMENT_SIZE];
};

/* floor(sqrt(n)), without floating-point rounding or multiplication overflow.
 */
static uint64_t integer_sqrt(uint64_t n) {
  uint64_t lo = 0, hi = UINT32_MAX;
  while (lo < hi) {
    uint64_t mid = lo + (hi - lo + 1) / 2;
    if (mid <= n / mid)
      lo = mid;
    else
      hi = mid - 1;
  }
  return lo;
}

static cxx_template_status fill_segment(cxx_template_iterator *it) {
  uint64_t low = it->low;
  if (it->length != 0) {
    if (low > UINT64_MAX - (uint64_t)it->length)
      return CXX_TEMPLATE_EXHAUSTED;
    low += (uint64_t)it->length;
  }
  const uint64_t remaining = UINT64_MAX - low;
  const size_t length =
      remaining < SEGMENT_SIZE - 1 ? (size_t)remaining + 1 : SEGMENT_SIZE;
  const uint64_t high = low + (uint64_t)length - 1;
  const uint64_t root = integer_sqrt(high);
  if (root >= SIZE_MAX)
    return CXX_TEMPLATE_OUT_OF_MEMORY;
  unsigned char *base = (unsigned char *)calloc((size_t)root + 1, 1);
  if (!base)
    return CXX_TEMPLATE_OUT_OF_MEMORY;
  defer(free(base));
  memset(it->composite, 0, length);
  for (uint64_t p = 2; p <= root; ++p) {
    if (base[p])
      continue;
    if (p <= root / p) {
      for (uint64_t j = p * p; j <= root; j += p)
        base[j] = 1;
    }
    uint64_t first = low / p + (low % p != 0);
    if (first > UINT64_MAX / p)
      continue;
    first *= p;
    if (p <= high / p && first < p * p)
      first = p * p;
    for (uint64_t j = first; j <= high;) {
      it->composite[(size_t)(j - low)] = 1;
      if (high - j < p)
        break;
      j += p;
    }
  }
  it->low = low;
  it->length = length;
  it->position = 0;
  return CXX_TEMPLATE_OK;
}

cxx_template_status cxx_template_iterator_create(cxx_template_iterator **out) {
  if (!out)
    return CXX_TEMPLATE_INVALID_ARGUMENT;
  *out = (cxx_template_iterator *)calloc(1, sizeof(**out));
  if (!*out)
    return CXX_TEMPLATE_OUT_OF_MEMORY;
  (*out)->low = 2;
  return CXX_TEMPLATE_OK;
}

cxx_template_status cxx_template_iterator_next(cxx_template_iterator *it,
                                               uint64_t *out) {
  if (!it || !out)
    return CXX_TEMPLATE_INVALID_ARGUMENT;
  for (;;) {
    if (it->position == it->length) {
      cxx_template_status status = fill_segment(it);
      if (status != CXX_TEMPLATE_OK)
        return status;
    }
    while (it->position < it->length) {
      size_t i = it->position++;
      if (!it->composite[i]) {
        *out = it->low + (uint64_t)i;
        return CXX_TEMPLATE_OK;
      }
    }
  }
}

void cxx_template_iterator_destroy(cxx_template_iterator *it) { free(it); }

cxx_template_status cxx_template_nth(uint64_t n, uint64_t *out) {
  if (!n || !out)
    return CXX_TEMPLATE_INVALID_ARGUMENT;
  cxx_template_iterator *it;
  cxx_template_status status = cxx_template_iterator_create(&it);
  if (status != CXX_TEMPLATE_OK)
    return status;
  defer(cxx_template_iterator_destroy(it));
  for (uint64_t i = 0; i < n; ++i) {
    status = cxx_template_iterator_next(it, out);
    if (status != CXX_TEMPLATE_OK)
      break;
  }
  return status;
}

cxx_template_status cxx_template_first(size_t count, uint64_t *out) {
  if (count && !out)
    return CXX_TEMPLATE_INVALID_ARGUMENT;
  cxx_template_iterator *it;
  cxx_template_status status = cxx_template_iterator_create(&it);
  if (status != CXX_TEMPLATE_OK)
    return status;
  defer(cxx_template_iterator_destroy(it));
  for (size_t i = 0; i < count; ++i) {
    status = cxx_template_iterator_next(it, &out[i]);
    if (status != CXX_TEMPLATE_OK)
      break;
  }
  return status;
}

cxx_template_status cxx_template_for_each_prime(
    uint64_t count, cxx_template_prime_callback callback, void *context) {
  if (!callback)
    return CXX_TEMPLATE_INVALID_ARGUMENT;
  if (!count)
    return CXX_TEMPLATE_OK;
  cxx_template_iterator *it;
  cxx_template_status status = cxx_template_iterator_create(&it);
  if (status != CXX_TEMPLATE_OK)
    return status;
  defer(cxx_template_iterator_destroy(it));
  closure(visit, int, (uint64_t value), (copy(callback), copy(context)),
          { return callback(value, context); });
  for (uint64_t i = 0; i < count; ++i) {
    uint64_t prime;
    status = cxx_template_iterator_next(it, &prime);
    if (status != CXX_TEMPLATE_OK)
      break;
    if (!visit(prime)) {
      status = CXX_TEMPLATE_STOPPED;
      break;
    }
  }
  return status;
}

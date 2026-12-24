#pragma once

#include <libgetmedia/export.h>
#ifdef __cplusplus
extern "C" {
#endif
/** Return a library-owned, immutable version string valid for the process. */
GETMEDIA_API const char *getmedia_version(void);
#ifdef __cplusplus
}
#endif

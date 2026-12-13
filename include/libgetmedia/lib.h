#ifndef GETMEDIA_LIB_H
#define GETMEDIA_LIB_H
#include <libgetmedia/export.h>
#ifdef __cplusplus
extern "C" {
#endif
/** Return a library-owned, immutable version string valid for the process. */
GETMEDIA_EXPORT const char *getmedia_version(void);
#ifdef __cplusplus
}
#endif
#endif

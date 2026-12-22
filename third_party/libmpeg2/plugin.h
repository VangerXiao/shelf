#ifndef SHELF_MPEG2_PLUGIN_H
#define SHELF_MPEG2_PLUGIN_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* Freestanding stand-ins for the Rockbox plugin macros. */
#define IBSS_ATTR
#define ICONST_ATTR
#define IDATA_ATTR
#define SHAREDBSS_ATTR
#define SHAREDDATA_ATTR
#define INIT_ATTR
#ifndef MIN
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#endif
#ifndef MAX
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#endif
#ifndef ARRAYLEN
#define ARRAYLEN(a) (sizeof(a) / sizeof((a)[0]))
#endif
#define DEBUGF(...) ((void) 0)

void mpeg2_free(void * buf);

#endif

#include "third_party/libmpeg2/mpeg2.h"

#include <stdlib.h>
#include <string.h>

/* libmpeg2 calls these four entry points. The decoder only needs a small
 * number of allocations, so a plain zero-filled heap is enough for the first
 * Shelf port; the final video player can replace this with a bounded pool. */
void * mpeg2_malloc(unsigned size, mpeg2_alloc_t reason)
{
    (void) reason;
    if (size == 0) size = 1;
    void * p = NULL;
    if (posix_memalign(&p, 16, size) != 0)
        return NULL;
    memset(p, 0, size);
    return p;
}

void mpeg2_free(void * buf)
{
    free(buf);
}

void * mpeg2_bufalloc(unsigned size, mpeg2_alloc_t reason)
{
    return mpeg2_malloc(size, reason);
}

void mpeg2_mem_reset(void)
{
}

void mpeg2_alloc_init(unsigned char * buf, int mallocsize)
{
    (void) buf;
    (void) mallocsize;
}

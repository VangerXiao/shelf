/* Development helper: scan the Shelf library and print the cached result. */
#include "shelf_library.h"

#include <stdio.h>

int main(void)
{
    shelf_library_t lib = {0};
    shelf_library_scan(&lib);
    for (int i = 0; i < lib.count; i++) {
        shelf_track_t * t = &lib.tracks[i];
        printf("%4d  %-4s  disc=%d track=%d  %6llu ms  %s  |  %s  |  %s  |  %s\n",
               i + 1, t->format, t->tags.disc, t->tags.track,
               (unsigned long long) t->tags.duration_ms,
               t->tags.artist, t->tags.album, t->tags.title, t->path);
    }
    shelf_library_free(&lib);
    return 0;
}

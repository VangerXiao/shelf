/* Development helper: print the metadata shelf_tags reads for each FILE. */
#include "shelf_tags.h"

#include <stdio.h>

int main(int argc, char ** argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s FILE...\n", argv[0]);
        return 2;
    }
    for (int i = 1; i < argc; i++) {
        shelf_tags_t t;
        shelf_tags_read(argv[i], &t);
        printf("FILE %s\n", argv[i]);
        printf("  title=<%s>\n  artist=<%s>\n  album=<%s>\n  album_artist=<%s>\n",
               t.title, t.artist, t.album, t.album_artist);
        printf("  genre=<%s> track=%d disc=%d year=%d duration=%llu ms rate=%u ch=%u\n",
               t.genre, t.track, t.disc, t.year,
               (unsigned long long) t.duration_ms, t.sample_rate, t.channels);
    }
    return 0;
}

/* Development helper: inspect embedded cover/lyrics and artist splitting. */
#include "src/shelf_artist.h"
#include "src/shelf_embedded.h"
#include "src/shelf_lyrics.h"

#include <stdio.h>
#include <string.h>

int main(int argc, char ** argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s FILE...\n", argv[0]);
        return 2;
    }
    for (int i = 1; i < argc; i++) {
        const char * path = argv[i];
        shelf_embedded_t emb;
        bool ok = shelf_embedded_read(path, SHELF_EMBED_COVER | SHELF_EMBED_LYRICS, &emb);
        printf("FILE %s\n", path);
        printf("  embedded=%d cover=%zu front=%d lyrics=%s\n", ok ? 1 : 0,
               emb.cover_size, emb.cover_front ? 1 : 0,
               emb.lyrics ? "yes" : "no");
        if (emb.lyrics) {
            const char * nl = strchr(emb.lyrics, '\n');
            int n = nl ? (int) (nl - emb.lyrics) : (int) strlen(emb.lyrics);
            printf("  lyrics[%.*s]\n", n, emb.lyrics);
        }
        shelf_embedded_free(&emb);

        shelf_lyrics_t lyr;
        if (shelf_lyrics_load(path, NULL, &lyr)) {
            printf("  loaded=%d synced=%d source=%s\n", lyr.count, lyr.synced ? 1 : 0,
                   lyr.source);
            for (int k = 0; k < lyr.count && k < 4; k++)
                printf("    %llu ms: %s\n", (unsigned long long) lyr.lines[k].time_ms,
                       lyr.lines[k].text);
            shelf_lyrics_free(&lyr);
        } else {
            printf("  loaded=0\n");
        }
    }

    static const char * const samples[] = {
        "Alpha & Beta",
        "AC/DC",
        "A feat. B & C",
        "A (feat. B & C)",
        "Rock (Hard/Soft)",
        "Alpha、Beta",
        "Earth, Wind & Fire",
        "Malcolm X",
        "A x B",
        "A vs. B",
    };
    for (size_t i = 0; i < sizeof(samples) / sizeof(samples[0]); i++) {
        char names[SHELF_ARTIST_PARTS_MAX][SHELF_ARTIST_NAME_MAX];
        int n = shelf_artist_split_names(samples[i], SHELF_ARTIST_SEP_DEFAULT, names, 16);
        printf("SPLIT [%s] -> %d", samples[i], n);
        if (n > 0) {
            for (int k = 0; k < n; k++) printf(" [%s]", names[k]);
        }
        printf("\n");
    }
    {
        char names[SHELF_ARTIST_PARTS_MAX][SHELF_ARTIST_NAME_MAX];
        int n = shelf_artist_split_names("A x B",
                                         SHELF_ARTIST_SEP_DEFAULT | SHELF_ARTIST_SEP_X,
                                         names, 16);
        printf("SPLITX [A x B] -> %d", n);
        for (int k = 0; k < n; k++) printf(" [%s]", names[k]);
        printf("\n");
        n = shelf_artist_split_names("A vs. B",
                                     SHELF_ARTIST_SEP_DEFAULT | SHELF_ARTIST_SEP_VS,
                                     names, 16);
        printf("SPLITVS [A vs. B] -> %d", n);
        for (int k = 0; k < n; k++) printf(" [%s]", names[k]);
        printf("\n");
    }
    return 0;
}

#ifndef SHELF_MUSIC_STYLE_H
#define SHELF_MUSIC_STYLE_H

enum {
    SHELF_MUSIC_STYLE_APPLE = 0,
    SHELF_MUSIC_STYLE_QQ = 1,
    SHELF_MUSIC_STYLE_CLASSIC = 2,
    SHELF_MUSIC_STYLE_COUNT = 3,
};

int shelf_music_style_get(void);
void shelf_music_style_set(int style);
const char * shelf_music_style_key(int style);
const char * shelf_music_style_title(int style);

#endif

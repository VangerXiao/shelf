#ifndef ONS_SHIM_SDL_IMAGE_H
#define ONS_SHIM_SDL_IMAGE_H

#include "SDL.h"

#ifdef __cplusplus
extern "C" {
#endif

#define IMG_FMT_YUY2 0x32595559
#define IMG_FMT_YV12 0x32315659

int IMG_Init(int flags);
void IMG_Quit(void);
SDL_Surface *IMG_Load_RW(SDL_RWops *src, int freesrc);
SDL_Surface *IMG_LoadJPG_RW(SDL_RWops *src);
int IMG_isPNG(SDL_RWops *src);
const char *IMG_GetError(void);

#ifdef __cplusplus
}
#endif

#endif

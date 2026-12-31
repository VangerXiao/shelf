#ifndef SHELF_VOL_HUD_H
#define SHELF_VOL_HUD_H

#include "shelf.h"

void shelf_vol_hud_init(void);
void shelf_vol_hud_refresh_theme(void);
void shelf_vol_hud_on_key(int volume_pct);
void shelf_vol_hud_dismiss(void);

#ifdef HOST_PREVIEW
/* state: 0=hidden, 1=wide, 2=thin, 3=mid-collapse */
void shelf_vol_hud_preview(int state, int volume_pct);
#endif

#endif

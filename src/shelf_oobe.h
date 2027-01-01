#ifndef SHELF_OOBE_H
#define SHELF_OOBE_H

#include <stdbool.h>

/* First-Boot Setup Wizard (OOBE):
 * 5-step Material 3 guided setup running in parallel with initial music.sdb
 * indexing:
 *   0. Language selection (live i18n switch)
 *   1. Wi-Fi connection (skipable, integrated IME keyboard)
 *   2. Timezone & network auto-time sync
 *   3. Personalization (Light / Dark mode + Icon Pack preview)
 *   4. Music library scan gate (instant Ready if finished, strict wait if still scanning)
 */

bool shelf_oobe_needed(void);
bool shelf_oobe_is_active(void);
void shelf_oobe_launch(void);
void shelf_oobe_mark_done(void);
void shelf_oobe_reset(void);

#ifdef HOST_PREVIEW
void shelf_oobe_preview_step(int step);
#endif

#endif

#ifndef SHELF_OOBE_H
#define SHELF_OOBE_H

#include <stdbool.h>

/* First-Boot Setup Wizard (OOBE 2.0):
 * Seamless pure-black morph from AriaOS Boot Splash into Welcome + 5 guided steps
 * running in parallel with initial music.sdb indexing:
 *   0. Welcome (Boot Splash morph -> multi-language cycling greetings + circular arrow)
 *   1. Language selection (live i18n switch, default English)
 *   2. Wi-Fi connection (skipable, integrated IME keyboard)
 *   3. Timezone & network auto-time sync (live clock)
 *   4. Appearance (Dark/Light mode + Icon Pack preview, default Dark)
 *   5. Music library scan gate (instant Ready if finished, strict wait if scanning)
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

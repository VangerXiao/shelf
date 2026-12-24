#ifndef SHELF_UI_CONFIG_H
#define SHELF_UI_CONFIG_H

/* Page transition style shared by Settings and Gallery.
 * 0 = horizontal (new page slides in from the right)
 * 1 = vertical (new page slides in from below) */
#define SHELF_UI_TRANSITION_HORIZONTAL 0
#define SHELF_UI_TRANSITION_VERTICAL 1
#define SHELF_UI_TRANSITION_HORIZONTAL_SMOOTH 2

void shelf_ui_config_load(void);
int shelf_ui_transition_style(void);
void shelf_ui_set_transition_style(int style);

#endif

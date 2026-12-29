#ifndef NS_SHELF_PLOT_H
#define NS_SHELF_PLOT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "utils/errors.h"
#include "netsurf/types.h"
#include "netsurf/plotters.h"
#include "netsurf/bitmap.h"
#include "netsurf/layout.h"

#define NS_VIEW_W 480
#define NS_VIEW_H 720

/* Initialize FreeType fonts and RGB565 viewport buffer. */
bool ns_shelf_plot_init(const char * font_dir);
void ns_shelf_plot_shutdown(void);

/* Access viewport RGB565 pixel buffer (NS_VIEW_W x NS_VIEW_H). */
uint16_t * ns_shelf_plot_buffer(void);
void ns_shelf_plot_clear(uint32_t rgb24);

/* Draw caret indicator on viewport after browser_window_redraw. */
void ns_shelf_plot_draw_caret(int x, int y, int h);

/* Tables passed to NetSurf core. */
extern const struct plotter_table ns_shelf_plotters;
extern struct gui_layout_table ns_shelf_layout_table;
extern struct gui_bitmap_table ns_shelf_bitmap_table;

#endif

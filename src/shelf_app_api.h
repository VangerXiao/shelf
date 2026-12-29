#ifndef SHELF_APP_API_H
#define SHELF_APP_API_H

#include "shelf.h"

/* Built-in app modules implement this small lifecycle interface. The launcher
 * only discovers the module by manifest id and calls these ops; it never grows
 * another per-app branch. External apps (future process runtime) will use the
 * same manifest identity but a process/surface protocol instead of this ABI. */
typedef struct {
    const char * id;
    void (*create)(lv_obj_t * parent, const shelf_app_t * app);
    void (*tick)(void);      /* optional; called by the launcher timer while foreground */
    void (*destroy)(void);   /* optional; called before the app view is freed */
    void (*on_pause)(void);  /* optional; called when hidden into recent LRU cache */
    void (*on_resume)(void); /* optional; called when restored from recent LRU cache */
} shelf_app_ops_t;

void shelf_app_register(const shelf_app_ops_t * ops);
const shelf_app_ops_t * shelf_app_ops_find(const char * id);

/* Calls shelf_app_register(&ops) from an ELF constructor. A built-in app
 * source only needs to define its ops and add itself to UI_COMMON_SRCS. */
#define SHELF_APP_REGISTER(ops) \
    static void __attribute__((constructor)) shelf_register_##ops(void) { \
        shelf_app_register(&(ops)); \
    }

#endif

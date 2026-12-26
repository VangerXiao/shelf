#include "shelf_persist.h"

#include <string.h>

#define SHELF_PERSIST_MAX_APPS 32

static const shelf_persist_app_t * g_apps[SHELF_PERSIST_MAX_APPS];
static int g_app_count;

void shelf_persist_register_app(const shelf_persist_app_t * app)
{
    if (!app || !app->app_id || !app->app_id[0]) return;
    for (int i = 0; i < g_app_count; i++) {
        if (strcmp(g_apps[i]->app_id, app->app_id) == 0) {
            g_apps[i] = app;
            return;
        }
    }
    if (g_app_count < SHELF_PERSIST_MAX_APPS)
        g_apps[g_app_count++] = app;
}

int shelf_persist_app_count(void)
{
    return g_app_count;
}

const shelf_persist_app_t * shelf_persist_app_get(int index)
{
    if (index < 0 || index >= g_app_count) return NULL;
    return g_apps[index];
}

#include "shelf_app_api.h"

#include <string.h>

#define SHELF_APP_MODULE_MAX 32

static const shelf_app_ops_t * g_ops[SHELF_APP_MODULE_MAX];
static int g_ops_count;

void shelf_app_register(const shelf_app_ops_t * ops)
{
    if (!ops || !ops->id || !ops->id[0]) return;
    for (int i = 0; i < g_ops_count; i++)
        if (strcmp(g_ops[i]->id, ops->id) == 0) return;
    if (g_ops_count >= SHELF_APP_MODULE_MAX) return;
    g_ops[g_ops_count++] = ops;
}

const shelf_app_ops_t * shelf_app_ops_find(const char * id)
{
    if (!id) return NULL;
    for (int i = 0; i < g_ops_count; i++)
        if (strcmp(g_ops[i]->id, id) == 0) return g_ops[i];
    return NULL;
}

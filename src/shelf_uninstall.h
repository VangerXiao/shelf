#ifndef SHELF_UNINSTALL_H
#define SHELF_UNINSTALL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "shelf_update.h"

typedef enum {
    SHELF_UNINSTALL_HIBY = 0,
    SHELF_UNINSTALL_COMPAS,
    SHELF_UNINSTALL_SONIX,
    SHELF_UNINSTALL_ROCKBOX,
    SHELF_UNINSTALL_TARGET_COUNT,
} shelf_uninstall_target_t;

typedef enum {
    SHELF_UNINSTALL_INSTALL_OK = 0,
    SHELF_UNINSTALL_INSTALL_DOWNLOAD_FAILED,
    SHELF_UNINSTALL_INSTALL_VERIFY_FAILED,
} shelf_uninstall_result_t;

typedef struct {
    int target;
    char version[64];
    char upt_url[768];
    char md5[40];
    uint64_t upt_size;
} shelf_uninstall_info_t;

const char * shelf_uninstall_target_name(int target);
const char * shelf_uninstall_target_key(int target);

/* Fetch the latest version and firmware URL for a target. */
bool shelf_uninstall_fetch_info(int target, shelf_uninstall_info_t * out,
                                volatile bool * cancel,
                                char * err_out, size_t err_cap);

bool shelf_uninstall_battery_ok(void);
bool shelf_uninstall_space_ok(void);

/* Persistent marker for the "installation was interrupted" notification. */
bool shelf_uninstall_mark_started(void);
void shelf_uninstall_clear_marker(void);
void shelf_uninstall_check_interrupted(void);

/* Download/verify firmware (and extract Rockbox .rockbox) into the TF card.
 * progress reports stage "download" with 0..100 in done/total, then "verify". */
shelf_uninstall_result_t shelf_uninstall_install(
    const shelf_uninstall_info_t * info,
    shelf_update_progress_cb_t progress, void * user,
    volatile bool * cancel,
    char * err_out, size_t err_cap);

#endif

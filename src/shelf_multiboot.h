#ifndef SHELF_MULTIBOOT_H
#define SHELF_MULTIBOOT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    SHELF_MB_HIBY = 0,
    SHELF_MB_COMPAS,
    SHELF_MB_SONIX,
    SHELF_MB_ROCKBOX,
    SHELF_MB_GABAGOOL,
    SHELF_MB_TARGET_COUNT
} shelf_mb_target_t;

#define SHELF_MB_MAX_CANDIDATES 2

typedef struct {
    int target;
    int channel;              /* 0 = multiboot/default, 1 = Compas CN_Enhanced */
    char version[64];         /* numeric/commit version, e.g. "1.6.6" or "0efaa9a83e" */
    char label[96];           /* display label, e.g. "1.6.6 Mutiboot" */
    char tag[64];
    char asset_name[128];
    char asset_url[768];
    char sums_url[768];
} shelf_mb_candidate_t;

typedef struct {
    bool installed;
    int channel;
    char version[80];         /* display version, e.g. "1.6.5 Mutiboot" */
    char raw[80];             /* raw label/version for comparisons */
} shelf_mb_local_t;

typedef void (*shelf_mb_progress_cb_t)(uint64_t received, uint64_t total,
                                       const char * stage, void * user);

const char * shelf_mb_target_name(int target);
const char * shelf_mb_detail_title(int target);
const char * shelf_mb_delete_label(int target);

bool shelf_mb_is_installed(int target);
bool shelf_mb_local_info(int target, shelf_mb_local_t * out);

/* Check the target's upstream source. For an installed system, returns only
 * candidates newer than the installed version (or sets *out_up_to_date).
 * For a system not installed, returns the latest installable candidates. */
int shelf_mb_check(int target, bool installed, int installed_channel,
                   const char * installed_version,
                   shelf_mb_candidate_t * out, int max_out,
                   bool * out_up_to_date,
                   char * err, size_t err_cap);

bool shelf_mb_install(const shelf_mb_candidate_t * candidate,
                      shelf_mb_progress_cb_t progress, void * user,
                      char * err, size_t err_cap);

bool shelf_mb_delete(int target, char * err, size_t err_cap);

#endif

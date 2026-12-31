#ifndef SHELF_UPDATE_H
#define SHELF_UPDATE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Shelf System Update engine:
 * Supports 4 maintainable update paths:
 *   1. Online custom system package (.sup) — updates system binaries/assets only
 *   2. Online HiBy R1 firmware package (r1.upt) — downloads to TF root & reboots into Recovery
 *   3. Local TF card root r1.upt — verifies ISO9660/OTA structure & reboots into Recovery
 *   4. Local TF card root .sup — verifies update.json & SHA-256, applies atomically & reboots
 */

#define SHELF_OS_VERSION_DEFAULT "0.9.5"
#define SHELF_OS_BUILD_DEFAULT   "20261230"

typedef struct {
    bool available;
    char version[32];
    char build[32];
    char url[512];
    char sha256[68];
    uint64_t size;
    char changelog[512];
} shelf_update_entry_t;

typedef struct {
    bool checked;
    bool ok;
    char error[192];
    shelf_update_entry_t sys;   /* Online .sup incremental system update */
    shelf_update_entry_t upt;   /* Online r1.upt major firmware update */
} shelf_update_manifest_t;

typedef struct {
    bool valid;
    char path[512];
    char filename[128];
    char version[32];
    char build[32];
    char changelog[512];
    uint64_t archive_bytes;
    uint64_t payload_bytes;
    int file_count;
} shelf_sup_info_t;

typedef struct {
    bool valid;
    char path[512];
    char filename[128];
    uint64_t size_bytes;
    char volume_id[40];
} shelf_upt_info_t;

typedef void (*shelf_update_progress_cb_t)(uint64_t done, uint64_t total,
                                           const char * stage, void * user);

/* Read current installed Shelf OS version/build (from system_version.cfg or built-in default). */
void shelf_update_current_version(char * ver_out, size_t ver_cap,
                                  char * build_out, size_t build_cap);

/* Fetch online update manifest from GitHub (using WLAN GitHub proxy + mirror fallback). */
bool shelf_update_fetch_manifest(shelf_update_manifest_t * out);

/* Compute lowercase hex SHA-256 of a local file. */
bool shelf_update_sha256_file(const char * path, char out_hex[65]);

/* Find & verify HiBy R1 UPT firmware at TF card root (/card/r1.upt). */
bool shelf_update_find_local_upt(shelf_upt_info_t * out, char * err_out, size_t err_cap);
bool shelf_update_verify_upt(const char * path, shelf_upt_info_t * out,
                             char * err_out, size_t err_cap);

/* Find & inspect custom .sup system update package at TF card root (/card/shelf-update.sup or *.sup). */
bool shelf_update_find_local_sup(shelf_sup_info_t * out, char * err_out, size_t err_cap);
bool shelf_update_inspect_sup(const char * path, shelf_sup_info_t * out,
                              char * err_out, size_t err_cap);

/* Verify every file's SHA-256 and atomically apply a .sup package to /opt/shelf/.
 * Caller should call shelf_update_reboot() on success. */
bool shelf_update_apply_sup(const char * path,
                            shelf_update_progress_cb_t progress, void * user,
                            char * err_out, size_t err_cap);

/* Download an online .sup package, verify SHA-256, and apply atomically. */
bool shelf_update_download_and_apply_sup(const shelf_update_entry_t * entry,
                                         shelf_update_progress_cb_t progress, void * user,
                                         volatile bool * cancel,
                                         char * err_out, size_t err_cap);

/* Download an online r1.upt package to TF card root, verify SHA-256 & ISO9660/OTA structure.
 * Caller should call shelf_update_enter_recovery() on success. */
bool shelf_update_download_upt(const shelf_update_entry_t * entry,
                               shelf_update_progress_cb_t progress, void * user,
                               volatile bool * cancel,
                               char * err_out, size_t err_cap);

/* Write HiBy R1 recovery boot flag ("ota:kernel2") to /dev/mtd5 block 0, sync, and reboot. */
bool shelf_update_enter_recovery(char * err_out, size_t err_cap);

/* Sync filesystems and reboot into the updated Shelf system. */
void shelf_update_reboot(void);

#endif

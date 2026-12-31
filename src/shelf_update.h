#ifndef SHELF_UPDATE_H
#define SHELF_UPDATE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Shelf System Update engine:
 *   - Unified online check: auto-distinguishes Major (r1.upt via Recovery) vs
 *     Minor (.sup system files only) updates from manifest.json.
 *   - Local TF card root fallback:
 *       * r1.upt (ISO9660 + HiBy OTA check -> mtd5 Recovery reboot)
 *       * *.sup  (gzip ustar + update.json + per-file SHA-256 -> atomic apply + reboot)
 */

#define SHELF_OS_VERSION_DEFAULT  "0.9.5"
#define SHELF_OS_BUILD_DEFAULT    "20261230"
#define SHELF_UPT_VERSION_DEFAULT "2.0.0"

typedef enum {
    SHELF_UPD_KIND_NONE = 0,
    SHELF_UPD_KIND_MINOR_SUP,  /* System files only (.sup) -> reboot */
    SHELF_UPD_KIND_MAJOR_UPT,  /* Major firmware (r1.upt) -> HiBy Recovery */
} shelf_update_kind_t;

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
    bool has_update;
    shelf_update_kind_t kind;
    shelf_update_entry_t target; /* Auto-selected update (major UPT or minor .sup) */
    char error[192];
    shelf_update_entry_t sys;    /* Raw minor .sup entry */
    shelf_update_entry_t upt;    /* Raw major r1.upt entry */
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

/* Read current installed Shelf OS version/build (from system_version.cfg or defaults). */
void shelf_update_current_version(char * ver_out, size_t ver_cap,
                                  char * build_out, size_t build_cap);

/* Compare dotted numeric versions (e.g. "0.10.0" > "0.9.5"). Returns >0 if a > b. */
int shelf_update_version_compare(const char * a, const char * b);

/* Fetch online update manifest from GitHub and auto-resolve major vs minor update. */
bool shelf_update_fetch_manifest(shelf_update_manifest_t * out);

/* Compute lowercase hex SHA-256 of a local file. */
bool shelf_update_sha256_file(const char * path, char out_hex[65]);

/* Find & verify HiBy R1 UPT firmware at TF card root (/card/r1.upt). */
bool shelf_update_find_local_upt(shelf_upt_info_t * out, char * err_out, size_t err_cap);
bool shelf_update_verify_upt(const char * path, shelf_upt_info_t * out,
                             char * err_out, size_t err_cap);

/* Find & inspect custom .sup system update package at TF card root. */
bool shelf_update_find_local_sup(shelf_sup_info_t * out, char * err_out, size_t err_cap);
bool shelf_update_inspect_sup(const char * path, shelf_sup_info_t * out,
                              char * err_out, size_t err_cap);

/* Verify every file's SHA-256 and atomically apply a .sup package to /opt/shelf/. */
bool shelf_update_apply_sup(const char * path,
                            shelf_update_progress_cb_t progress, void * user,
                            char * err_out, size_t err_cap);

/* Download an online .sup package, verify SHA-256, and apply atomically. */
bool shelf_update_download_and_apply_sup(const shelf_update_entry_t * entry,
                                         shelf_update_progress_cb_t progress, void * user,
                                         volatile bool * cancel,
                                         char * err_out, size_t err_cap);

/* Download an online r1.upt package to TF card root, verify SHA-256 & ISO9660/OTA. */
bool shelf_update_download_upt(const shelf_update_entry_t * entry,
                               shelf_update_progress_cb_t progress, void * user,
                               volatile bool * cancel,
                               char * err_out, size_t err_cap);

/* Write HiBy R1 recovery boot flag ("ota:kernel2") to /dev/mtd5 block 0, sync, and reboot. */
bool shelf_update_enter_recovery(char * err_out, size_t err_cap);

/* Sync filesystems and reboot into the updated Shelf system. */
void shelf_update_reboot(void);

#endif

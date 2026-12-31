#ifndef SHELF_PKG_H
#define SHELF_PKG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    SHELF_PKG_NONE = 0,
    SHELF_PKG_APP,       /* .spkg — Shelf App Package (tar.gz with app.json) */
    SHELF_PKG_ICON_PACK, /* .sipk — Shelf Icon Pack (tar.gz with pack.json)  */
} shelf_pkg_kind_t;

typedef struct {
    shelf_pkg_kind_t kind;
    char id[33];
    char name[65];
    char version[24];
    char app_type[16]; /* "miniapp" or "external" for SHELF_PKG_APP */
    char exec[64];     /* executable/entry filename from app.json */
    char author[64];
    char license[32];
    char summary[192];
    uint64_t archive_bytes;
    uint64_t total_bytes;
    int file_count;
} shelf_pkg_info_t;

typedef void (*shelf_pkg_progress_cb_t)(uint64_t done_bytes,
                                        uint64_t total_bytes,
                                        void * user);

shelf_pkg_kind_t shelf_pkg_kind_from_name(const char * filename);

bool shelf_pkg_inspect(const char * pkg_path, shelf_pkg_info_t * out,
                       char * err_out, size_t err_cap);

bool shelf_pkg_install(const char * pkg_path, const shelf_pkg_info_t * info,
                       shelf_pkg_progress_cb_t progress, void * user,
                       char * err_out, size_t err_cap);

#endif

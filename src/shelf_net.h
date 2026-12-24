#ifndef SHELF_NET_H
#define SHELF_NET_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SHELF_NET_DATA_BYTES 512
#define SHELF_NET_CMD_BYTES 256

/* Runs argv[0] and captures merged stdout/stderr into out. Returns true only
 * when the child exited within timeout_ms with status 0. */
bool shelf_net_run(char *const argv[], char * out, size_t out_cap, int timeout_ms);

/* Detached daemon launcher (double fork, stdio redirected to
 * /tmp/shelf-net.log). Returns false if fork failed. */
bool shelf_net_spawn_daemon(char *const argv[]);

int shelf_proc_count(const char * comm_name);
void shelf_proc_kill_all(const char * comm_name);

bool shelf_net_write_file(const char * path, const char * text);
bool shelf_net_read_text(const char * path, char * out, size_t cap);
void shelf_net_data_path(const char * rel, char * out, size_t cap);
bool shelf_net_variant_is_aic(void);
void shelf_net_prepare_wireless(void);

/* Serializes WiFi/BT radio bring-up and tear-down (critical on combo AIC chips). */
void shelf_net_radio_lock(void);
void shelf_net_radio_unlock(void);

/* Longest-prefix matching helper for helpers that read sysfs. */
bool shelf_net_exists(const char * path);

#endif

#ifndef SHELF_DLNA_H
#define SHELF_DLNA_H

#include <stdbool.h>

/* DLNA / UPnP-AV MediaRenderer receiver.
 *
 * Uses the stock /usr/bin/dmrd daemon from the R1 firmware for SSDP and
 * UPnP-AV control. dmrd talks to this companion over /data/dmr_streamer;
 * downloads use the shared shelf_http client and playback goes through
 * shelf-musicd's play_path command. Receiver only: no server, no video. */
bool shelf_dlna_start(void);
void shelf_dlna_stop(void);
bool shelf_dlna_is_active(void);
bool shelf_dlna_is_ready(void);
bool shelf_dlna_is_playing(void);

/* Called periodically from the UI timer. Starts/restarts dmrd once Wi-Fi has
 * an IP address; the stock dmrd cannot initialize without a usable network. */
void shelf_dlna_poll(void);
bool shelf_dlna_network_ready(void);
#ifdef HOST_PREVIEW
void shelf_dlna_preview_set(bool active, bool ready, bool playing);
#endif

#endif

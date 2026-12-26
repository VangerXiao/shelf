#ifndef SHELF_RECEIVERS_H
#define SHELF_RECEIVERS_H

/* Persisted AirPlay/DLNA receiver selection.
 *
 * The enabled state survives a reboot so DLNA/AirPlay can automatically come
 * back once Wi-Fi is available (DLNA then waits for an IP and launches dmrd).
 * Only one receiver is enabled at a time. */
void shelf_receivers_save(void);
void shelf_receivers_restore(void);

#endif

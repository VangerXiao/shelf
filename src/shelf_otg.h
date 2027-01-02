#ifndef SHELF_OTG_H
#define SHELF_OTG_H

#include <stdbool.h>
#include <stdint.h>

#define SHELF_OTG_MAX_DRIVES 4

typedef struct {
    char device[16];
    char mount[128];
    char label[64];
    char fstype[16];
} shelf_otg_drive_t;

typedef struct {
    bool enabled;
    bool busy;
    char message[96];
    int count;
    shelf_otg_drive_t drives[SHELF_OTG_MAX_DRIVES];
    uint32_t seq;
} shelf_otg_state_t;

void shelf_otg_init(void);
void shelf_otg_get_state(shelf_otg_state_t * out);
void shelf_otg_set_enabled(bool enabled);
void shelf_otg_rescan(void);

/* A device-mode gadget (USB ADB or mass storage) owns the OTG port while
 * claimed: pause host polling and unmount attached drives, or restore
 * host/DRP behavior when released. */
void shelf_otg_set_usb_claim(bool active, const char * reason);
void shelf_otg_set_mtp_drp(bool active);
void shelf_otg_set_adb_active(bool active);
bool shelf_otg_usb_claimed(void);
bool shelf_otg_adb_active(void);

#ifdef HOST_PREVIEW
void shelf_otg_preview_set(const shelf_otg_state_t * st);
#endif

#endif

#ifndef SHELF_USB_HID_H
#define SHELF_USB_HID_H

#include <stdbool.h>
#include <stdint.h>

/* USB HID Consumer Control used while the USB DAC function is active.
 *
 * The HID function is part of the same configfs gadget as uac_sa (and
 * optionally ffs.mtp).  R1's mapped media-key actions are forwarded to the PC
 * as standard Consumer Page usages; Windows routes them to the active media
 * application.  Only the USB DAC modes expose this interface.
 */
#define SHELF_USB_HID_REPORT_PATH "/tmp/shelf_hid_report.bin"

#define SHELF_HID_USAGE_PLAY_PAUSE 0x00CDu
#define SHELF_HID_USAGE_NEXT       0x00B5u
#define SHELF_HID_USAGE_PREV       0x00B6u
#define SHELF_HID_USAGE_FF         0x00B3u
#define SHELF_HID_USAGE_REW        0x00B4u

/* Write the binary report descriptor consumed by the configfs hid function. */
bool shelf_usb_hid_write_report(void);

/* Create /dev/hidg0 from /sys/class/hidg/hidg0/dev if needed. */
bool shelf_usb_hid_ensure_node(void);

/* True once the HID class device exists (gadget bound). */
bool shelf_usb_hid_ready(void);

/* Send a press+release Consumer Control report to the host. */
bool shelf_usb_hid_send_consumer(uint16_t usage);

/* Remove our /dev/hidg0 node when the gadget is torn down. */
void shelf_usb_hid_cleanup(void);

#endif

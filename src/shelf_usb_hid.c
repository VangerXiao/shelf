#include "shelf_usb_hid.h"
#include "shelf.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>

#define HIDG_DEVICE "/dev/hidg0"
#define HIDG_SYSFS_DEV "/sys/class/hidg/hidg0/dev"

/* Standard Consumer Control report: one 16-bit usage per report (0 = none). */
static const uint8_t g_hid_report_desc[] = {
    0x05, 0x0C,        /* Usage Page (Consumer) */
    0x09, 0x01,        /* Usage (Consumer Control) */
    0xA1, 0x01,        /* Collection (Application) */
    0x15, 0x00,        /* Logical Minimum (0) */
    0x26, 0xFF, 0x03,  /* Logical Maximum (0x3FF) */
    0x19, 0x00,        /* Usage Minimum (0) */
    0x2A, 0xFF, 0x03,  /* Usage Maximum (0x3FF) */
    0x75, 0x10,        /* Report Size (16) */
    0x95, 0x01,        /* Report Count (1) */
    0x81, 0x00,        /* Input (Data, Array, Absolute) */
    0xC0               /* End Collection */
};

bool shelf_usb_hid_write_report(void)
{
    FILE * f = fopen(SHELF_USB_HID_REPORT_PATH, "wb");
    if (!f) {
        shelf_log("usbhid: cannot write %s: %s", SHELF_USB_HID_REPORT_PATH, strerror(errno));
        return false;
    }
    size_t n = fwrite(g_hid_report_desc, 1, sizeof(g_hid_report_desc), f);
    fflush(f);
    int fd = fileno(f);
    if (fd >= 0) fsync(fd);
    fclose(f);
    if (n != sizeof(g_hid_report_desc)) {
        shelf_log("usbhid: short report descriptor write (%u/%u)",
                  (unsigned) n, (unsigned) sizeof(g_hid_report_desc));
        return false;
    }
    return true;
}

bool shelf_usb_hid_ready(void)
{
    return access(HIDG_SYSFS_DEV, F_OK) == 0;
}

bool shelf_usb_hid_ensure_node(void)
{
    if (access(HIDG_DEVICE, F_OK) == 0) return true;
    FILE * f = fopen(HIDG_SYSFS_DEV, "r");
    if (!f) return false;
    unsigned int maj = 0, min = 0;
    bool ok = fscanf(f, "%u:%u", &maj, &min) == 2;
    fclose(f);
    if (!ok) {
        shelf_log("usbhid: cannot parse %s", HIDG_SYSFS_DEV);
        return false;
    }
    unlink(HIDG_DEVICE);
    if (mknod(HIDG_DEVICE, S_IFCHR | 0666, makedev(maj, min)) != 0) {
        shelf_log("usbhid: mknod %s (%u:%u) failed: %s",
                  HIDG_DEVICE, maj, min, strerror(errno));
        return false;
    }
    chmod(HIDG_DEVICE, 0666);
    shelf_log("usbhid: created %s (%u:%u)", HIDG_DEVICE, maj, min);
    return true;
}

static bool write_report(int fd, const uint8_t * report, size_t len)
{
    for (int i = 0; i < 60; i++) {
        ssize_t n = write(fd, report, len);
        if (n == (ssize_t) len) return true;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
            usleep(5000);
            continue;
        }
        if (n < 0) {
            shelf_log("usbhid: write failed: %s", strerror(errno));
            return false;
        }
        usleep(5000);
    }
    return false;
}

bool shelf_usb_hid_send_consumer(uint16_t usage)
{
    if (!shelf_usb_hid_ensure_node()) return false;
    int fd = open(HIDG_DEVICE, O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        shelf_log("usbhid: open %s failed: %s", HIDG_DEVICE, strerror(errno));
        return false;
    }
    uint8_t press[2] = { (uint8_t) (usage & 0xFF), (uint8_t) (usage >> 8) };
    uint8_t release[2] = { 0, 0 };
    bool ok = write_report(fd, press, sizeof(press));
    if (ok) {
        usleep(20000);
        (void) write_report(fd, release, sizeof(release));
    }
    close(fd);
    if (!ok) shelf_log("usbhid: failed to send usage 0x%04x", (unsigned) usage);
    return ok;
}

void shelf_usb_hid_cleanup(void)
{
    unlink(HIDG_DEVICE);
}

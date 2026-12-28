# uMTP-Responder (vendored for Shelf)

Upstream: https://github.com/viveris/uMTP-Responder  
Vendored commit: `c79faa212108cce4909ab28dfafe6abca82d2d1c` (v2.0.0, 2026-12-26)  
License: GNU GPL v3 (see `LICENSE`).

Only `src/`, `inc/`, `LICENSE`, `README.md` and our Shelf-specific
`conf/umtprd.conf` are kept here.  Tests, examples and packaging scripts are
left out.

Shelf builds this as a static MIPS binary (`build_target/umtprd`) and copies it
to `/usr/bin/umtprd` in the card rootfs, with `conf/umtprd.conf` installed as
`/etc/umtprd/umtprd.conf`.  `shelf_mtp.c` builds the configfs gadget from the
user's independent switches:

- USB 声卡 only: `uac_sa.a` (UAC2 sound card) + `hid.usb0` (Consumer Control).
- MTP only: `ffs.mtp` (uMTP-Responder over FunctionFS).
- Both: `uac_sa.a` + `hid.usb0` + `ffs.mtp` in one gadget.

`hid.usb0` forwards R1's mapped media-key actions to the PC while the USB DAC
is active (play/pause, next/previous, seek); `shelf_usb_hid.c` writes the
report descriptor, creates `/dev/hidg0` and sends the Consumer Page usages.
MTP-only has no HID interface, so the keys keep controlling local playback.

For MTP it mounts FunctionFS at `/dev/ffs-mtp`, starts `umtprd`, and only then
binds the UDC.  `shelf_usb_dac.c` bridges the host audio stream from
`/dev/uac_sa` into `shelf-audiod`; MTP-only leaves local playback untouched.
The storage root is `/card`, so the TF card stays mounted while the PC both
plays audio to R1 and transfers files over MTP.  Changing a switch while active
rebuilds the gadget (brief USB re-enumeration).  USB IDs are `0x32BB:0x0006`.
The gadget's fixed `c_srate` is selected in Shelf from 44.1/48/88.2/96/176.4/
192/352.8/384 kHz (default 48 kHz); `shelf-audiod` and `shelf_aout` scale the
internal ALSA period with the rate so 384 kHz stays stable.

The upstream README is kept for reference (`README.md`).

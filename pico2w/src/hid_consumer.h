// SPDX-License-Identifier: GPL-3.0-only
//
// USB HID Consumer Control (media keys): play/pause, next/prev, volume, mute.
// Ported from giiyms/usbpods-max.
//
// This header is TinyUSB- and BTstack-free so the Bluetooth side can latch
// keys. TinyUSB's hid.h and BTstack's btstack_hid.h both typedef
// hid_report_type_t, so only hid_consumer.c may include tusb.h.
//

#ifndef USBPODS_HID_CONSUMER_H
#define USBPODS_HID_CONSUMER_H

#include <stdint.h>
#include <stdbool.h>

// TinyUSB HID instance index (order in the config descriptor).
#define HID_INST_CONSUMER  0

// 1-byte report bits — must match desc_hid_consumer_report[] in usb_descriptors.c.
#define HID_CC_VOL_UP     (1u << 0)
#define HID_CC_VOL_DOWN   (1u << 1)
#define HID_CC_MUTE       (1u << 2)
#define HID_CC_PLAY_PAUSE (1u << 3)
#define HID_CC_NEXT       (1u << 4)
#define HID_CC_PREV       (1u << 5)
#define HID_CC_PLAY       (1u << 6)
#define HID_CC_PAUSE      (1u << 7)

// Latch a key press (safe from the BTstack context). The USB task sends the
// press followed by a release.
void hid_consumer_press(uint8_t bits);
void hid_consumer_play_pause(void);
void hid_consumer_play(void);
void hid_consumer_pause(void);
void hid_consumer_next(void);
void hid_consumer_prev(void);

// Drain the latch into TinyUSB. Call from tinyusb_task() only (tud_task context).
void hid_consumer_task(void);

#endif // USBPODS_HID_CONSUMER_H

// SPDX-License-Identifier: GPL-3.0-only
#ifndef USB_BL616_H
#define USB_BL616_H

#include <stdbool.h>
#include <stdint.h>

// Register the descriptors and start the device controller. Call it after the
// Bluetooth controller is up (it resets the USB PHY) and after the audio queue
// exists (speaker data goes straight into it).
void usb_bl616_init(void);

// Housekeeping that must run on the BTstack thread (it calls into the A2DP
// code): speaker volume -> AirPods, "host stopped sending" detection, and a
// kick for the log port. Call every 50 ms or so.
void usb_bl616_service(uint32_t now_ms);

// Latched by the USB mic interface callbacks, taken by the BTstack task.
bool usb_mic_take_start_request(void);
bool usb_mic_take_stop_request(void);

#endif

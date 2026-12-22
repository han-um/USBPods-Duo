// SPDX-License-Identifier: GPL-3.0-only
#ifndef USB_BL616_H
#define USB_BL616_H

#include <stdbool.h>

void usb_bl616_init(void);

// Latched by the USB mic interface callbacks, taken by the BTstack task.
bool usb_mic_take_start_request(void);
bool usb_mic_take_stop_request(void);

#endif

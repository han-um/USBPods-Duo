// SPDX-License-Identifier: GPL-3.0-only
//
// Placeholder for the USB side (CherryUSB: UAC2 speaker + mic, CDC log).
// Not written yet: with this file the firmware builds and Bluetooth can be
// brought up, but the device does not enumerate.

#include "usb_bl616.h"

void usb_bl616_init(void) {}

bool usb_mic_take_start_request(void) { return false; }
bool usb_mic_take_stop_request(void)  { return false; }

// SPDX-License-Identifier: GPL-3.0-only
//
// CherryUSB configuration for the BL616 build. Everything not set here keeps
// the SDK template's default.

#ifndef USBPODS_USB_CONFIG_H
#define USBPODS_USB_CONFIG_H

#include "cherryusb_config_template.h"

// BL616's device controller is high speed.
#undef CONFIG_USB_HS
#define CONFIG_USB_HS

#endif // USBPODS_USB_CONFIG_H

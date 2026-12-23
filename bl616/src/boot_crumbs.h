// SPDX-License-Identifier: GPL-3.0-only
#ifndef BOOT_CRUMBS_H
#define BOOT_CRUMBS_H

#include <stdint.h>

#ifndef USBPODS_BOOT_CRUMBS
#define USBPODS_BOOT_CRUMBS 0
#endif

// Marks, in the order a healthy boot leaves them:
//   01 HW  02 clock  03 interrupts  04 console+heap+board
//   05 USB start entered  06 USB start done
//   07 services (kv store)  08 before scheduler  09 scheduler runs  0A RF init done
//   0B main entered  0C main done  0D bt task  0E hci_init done  0F btstack_main done
//   14 HCI working (USB is started here)
//   10 first service tick  11 1 s alive  12 5 s alive  13 mic decoder opened
//   70/71/72 register snapshot before USB start / after / at 5 s
//   51 USB reset  52 USB configured  53 USB disconnected  EE trap (registers at +0x100)
#if USBPODS_BOOT_CRUMBS
void boot_crumb(uint8_t id);
void boot_crumb_trap(void);
void boot_crumb_regs(uint8_t slot);
#else
static inline void boot_crumb(uint8_t id) { (void)id; }
static inline void boot_crumb_trap(void) {}
static inline void boot_crumb_regs(uint8_t slot) { (void)slot; }
#endif

#endif

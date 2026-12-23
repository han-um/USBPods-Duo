// SPDX-License-Identifier: GPL-3.0-only
//
// Bring-up aid: a trail of one-byte marks in a flash sector, one per start-up
// stage, plus the trap registers after a crash. Read it back through the
// bootloader (BLFlashCommand --read --start 0x370000 --len 0x200) when the
// firmware gives no other sign of life - it needs neither USB nor a UART.
//
// The sector lies in the "mfg" partition, which this firmware does not use.
// Built only when USBPODS_BOOT_CRUMBS is set in the environment at configure
// time (see CMakeLists.txt).

#include "boot_crumbs.h"

#if USBPODS_BOOT_CRUMBS

#include <stdint.h>
#include "bflb_flash.h"
#include "sysinit.h"

#define CRUMB_ADDR      0x370000u
#define CRUMB_MAX       0xF0u
#define CRUMB_TRAP_OFS  0x100u

static uint32_t crumb_count;
static uint8_t  crumb_started;

void boot_crumb(uint8_t id)
{
    if (!crumb_started) {
        crumb_started = 1;
        bflb_flash_erase(CRUMB_ADDR, 4096);
    }
    if (crumb_count >= CRUMB_MAX) return;
    bflb_flash_write(CRUMB_ADDR + crumb_count++, &id, 1);
}

void boot_crumb_trap(void)
{
    uint32_t r[4];
    __asm__ volatile("csrr %0, mcause" : "=r"(r[0]));
    __asm__ volatile("csrr %0, mepc"   : "=r"(r[1]));
    __asm__ volatile("csrr %0, mtval"  : "=r"(r[2]));
    r[3] = 0x504D5254;   // "TRMP" marker: the three words before it are valid
    boot_crumb(0xEE);
    bflb_flash_write(CRUMB_ADDR + CRUMB_TRAP_OFS, (uint8_t *)r, sizeof(r));
}

static void crumb_rec(const void *arg) { boot_crumb((uint8_t)(uintptr_t)arg); }

// After the SDK's own records of each stage. The flash driver is set up by the
// very first record (HW, FIRST), so everything from here on can leave a mark.
SYSINIT(crumb_hw,       SI_SUB_HW,         SI_ORDER_LAST, crumb_rec, 0x01);
SYSINIT(crumb_clock,    SI_SUB_CLOCK,      SI_ORDER_LAST, crumb_rec, 0x02);
SYSINIT(crumb_intr,     SI_SUB_INTR,       SI_ORDER_LAST, crumb_rec, 0x03);
SYSINIT(crumb_drv,      SI_SUB_DRIVERS,    SI_ORDER_FIFTH, crumb_rec, 0x04);  // console, heap, board done
SYSINIT(crumb_services, SI_SUB_SERVICES,   SI_ORDER_LAST, crumb_rec, 0x07);   // boot2, kv store done
SYSINIT(crumb_presched, SI_SUB_PRE_SCHED,  SI_ORDER_LAST, crumb_rec, 0x08);
SYSINIT(crumb_events,   SI_SUB_EVENTS,     SI_ORDER_LAST, crumb_rec, 0x09);   // scheduler runs
SYSINIT(crumb_net,      SI_SUB_NET,        SI_ORDER_LAST, crumb_rec, 0x0A);   // RF init done

#endif

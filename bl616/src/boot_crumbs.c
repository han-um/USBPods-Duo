// SPDX-License-Identifier: GPL-3.0-only
//
// Bring-up aid: a trail of one-byte marks in a flash sector, one per start-up
// stage, plus the trap registers after a crash. Read it back through the
// bootloader (BLFlashCommand --read --start 0x370000 --len 0x200) when the
// firmware gives no other sign of life - it needs neither USB nor a UART.
//
// The sector lies in the "mfg" partition, which this firmware does not use.
// Built only with -DUSBPODS_BOOT_CRUMBS=1.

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

// Snapshot of the registers USB depends on, 16 words per slot (0..2) from +0x120:
// PDS usb_ctl, usb_phy_ctrl; GLB wifi_pll_cfg10, cgen_cfg1, cgen_cfg2;
// USB otg_csr, glb_isr, glb_int, dev_ctl, dev_tst, phy_tst, dev_migr, dev_igr,
// dev_isg0, dev_isg1, dev_isg2.
void boot_crumb_regs(uint8_t slot)
{
    static const uint32_t addr[16] = {
        0x2000e500, 0x2000e504, 0x20000838, 0x20000584, 0x20000588,
        0x20072080, 0x200720C0, 0x200720C4, 0x20072100, 0x20072108, 0x20072114,
        0x20072130, 0x20072140, 0x20072144, 0x20072148, 0x2007214C,
    };
    uint32_t v[16];
    if (slot > 2) return;
    for (int i = 0; i < 16; i++) v[i] = *(volatile uint32_t *)addr[i];
    boot_crumb((uint8_t)(0x70 + slot));
    bflb_flash_write(CRUMB_ADDR + 0x120 + slot * 0x40u, (uint8_t *)v, sizeof(v));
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

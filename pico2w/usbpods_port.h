// SPDX-License-Identifier: GPL-3.0-only
//
// Port layer, Pico 2 W (Pico SDK) flavour.
//
// common/ never includes Pico SDK headers. It includes "usbpods_port.h" and
// each board directory supplies its own file of that name with the same set
// of names, implemented on that board's SDK:
//
//   up_queue_t, up_queue_init/try_add/try_remove/level
//       fixed-size queue, safe between an IRQ and the BTstack context
//   up_time_us, up_sleep_ms, up_sleep_us
//   up_heap_info
//
// Everything here is a thin inline wrapper, so the Pico build is unchanged.

#ifndef USBPODS_PORT_H
#define USBPODS_PORT_H

#include <stdint.h>
#include <stdbool.h>
#include <malloc.h>

#include "pico/time.h"
#include "pico/util/queue.h"

// --- queue (Pico SDK queue_t: spin-lock protected, IRQ and multicore safe) ---
typedef queue_t up_queue_t;

static inline void up_queue_init(up_queue_t *q, unsigned element_size, unsigned element_count) {
    queue_init(q, element_size, element_count);
}
static inline bool up_queue_try_add(up_queue_t *q, const void *element) {
    return queue_try_add(q, element);
}
static inline bool up_queue_try_remove(up_queue_t *q, void *element) {
    return queue_try_remove(q, element);
}
static inline unsigned up_queue_level(up_queue_t *q) {
    return queue_get_level(q);
}

// --- time ---
static inline uint32_t up_time_us(void)          { return time_us_32(); }
static inline void     up_sleep_ms(uint32_t ms)  { sleep_ms(ms); }
static inline void     up_sleep_us(uint32_t us)  { sleep_us(us); }

// --- heap statistics (for the encoder/decoder allocation logs) ---
typedef struct {
    uint32_t region;   // total heap area the linker script provides
    uint32_t arena;    // heap claimed from the system so far
    uint32_t inuse;    // bytes allocated
    uint32_t free;     // bytes free inside the arena
} up_heap_info_t;

static inline void up_heap_info(up_heap_info_t *h) {
    extern char __StackLimit[];
    extern char end[];   // linker: end of .bss = start of heap
    struct mallinfo mi = mallinfo();
    h->region = (uint32_t)(__StackLimit - end);
    h->arena  = (uint32_t) mi.arena;
    h->inuse  = (uint32_t) mi.uordblks;
    h->free   = (uint32_t) mi.fordblks;
}

#endif // USBPODS_PORT_H

// SPDX-License-Identifier: GPL-3.0-only
//
// Port layer, BL616 (bouffalo_sdk + FreeRTOS) flavour. Same names as
// pico2w/usbpods_port.h; see that file for what common/ expects.

#ifndef USBPODS_PORT_H
#define USBPODS_PORT_H

#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "FreeRTOS.h"
#include "task.h"
#include "bflb_irq.h"
#include "bflb_mtimer.h"
#include "mm.h"

// --- queue ---
// Fixed-size ring guarded by an interrupt lock, so the same calls work from
// the USB interrupt and from the BTstack task (a FreeRTOS queue would need
// different calls in each).
typedef struct {
    uint8_t *data;
    uint16_t element_size;
    uint16_t element_count;
    uint16_t head;      // next slot to write
    uint16_t tail;      // next slot to read
    uint16_t level;
} up_queue_t;

static inline void up_queue_init(up_queue_t *q, unsigned element_size, unsigned element_count) {
    q->data = (uint8_t *)malloc(element_size * element_count);
    q->element_size  = (uint16_t)element_size;
    q->element_count = q->data ? (uint16_t)element_count : 0;
    q->head = q->tail = q->level = 0;
}
static inline bool up_queue_try_add(up_queue_t *q, const void *element) {
    bool ok = false;
    uintptr_t flags = bflb_irq_save();
    if (q->level < q->element_count) {
        memcpy(q->data + (size_t)q->head * q->element_size, element, q->element_size);
        q->head = (uint16_t)((q->head + 1) % q->element_count);
        q->level++;
        ok = true;
    }
    bflb_irq_restore(flags);
    return ok;
}
static inline bool up_queue_try_remove(up_queue_t *q, void *element) {
    bool ok = false;
    uintptr_t flags = bflb_irq_save();
    if (q->level > 0) {
        memcpy(element, q->data + (size_t)q->tail * q->element_size, q->element_size);
        q->tail = (uint16_t)((q->tail + 1) % q->element_count);
        q->level--;
        ok = true;
    }
    bflb_irq_restore(flags);
    return ok;
}
static inline unsigned up_queue_level(up_queue_t *q) {
    return q->level;
}

// --- time ---
static inline uint32_t up_time_us(void)          { return (uint32_t)bflb_mtimer_get_time_us(); }
static inline void     up_sleep_ms(uint32_t ms)  { vTaskDelay(pdMS_TO_TICKS(ms)); }
static inline void     up_sleep_us(uint32_t us)  { bflb_mtimer_delay_us(us); }

// --- heap statistics ---
typedef struct {
    uint32_t region;   // total heap area (not reported by the SDK allocator: 0)
    uint32_t arena;    // heap claimed so far (not reported: 0)
    uint32_t inuse;    // bytes allocated (not reported: 0)
    uint32_t free;     // bytes free, all heaps
} up_heap_info_t;

static inline void up_heap_info(up_heap_info_t *h) {
    h->region = 0;
    h->arena  = 0;
    h->inuse  = 0;
    h->free   = (uint32_t)kfree_size(0);
}

#endif // USBPODS_PORT_H

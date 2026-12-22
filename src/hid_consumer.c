// SPDX-License-Identifier: GPL-3.0-only
//
// TinyUSB HID Consumer Control. Include tusb.h here only, never btstack.h.
// Ported from giiyms/usbpods-max.
//

#include "hid_consumer.h"

#include "tusb.h"

// Single-producer (BTstack context) / single-consumer (USB task) ring:
// the producer only writes q_tail, the consumer only writes q_head.
#define HID_CC_Q_LEN 8

static volatile uint8_t q_bits[HID_CC_Q_LEN];
static volatile uint8_t q_head = 0;
static volatile uint8_t q_tail = 0;
static bool             need_release = false;

void hid_consumer_press(uint8_t bits) {
    if (bits == 0) return;
    uint8_t tail = q_tail;
    uint8_t next = (uint8_t)((tail + 1) % HID_CC_Q_LEN);
    if (next == q_head) return;   // full: drop the key
    q_bits[tail] = bits;
    q_tail = next;
}

void hid_consumer_play_pause(void) { hid_consumer_press(HID_CC_PLAY_PAUSE); }
void hid_consumer_play(void)       { hid_consumer_press(HID_CC_PLAY); }
void hid_consumer_pause(void)      { hid_consumer_press(HID_CC_PAUSE); }
void hid_consumer_next(void)       { hid_consumer_press(HID_CC_NEXT); }
void hid_consumer_prev(void)       { hid_consumer_press(HID_CC_PREV); }

void hid_consumer_task(void) {
    if (!tud_hid_n_ready(HID_INST_CONSUMER)) return;

    if (need_release) {
        uint8_t z = 0;
        tud_hid_n_report(HID_INST_CONSUMER, 0, &z, 1);
        need_release = false;
        return;
    }

    uint8_t head = q_head;
    if (head == q_tail) return;
    uint8_t bits = q_bits[head];
    q_head = (uint8_t)((head + 1) % HID_CC_Q_LEN);
    tud_hid_n_report(HID_INST_CONSUMER, 0, &bits, 1);
    need_release = true;
}

//--------------------------------------------------------------------+
// TinyUSB HID callbacks (required by the class driver). The interface is
// input-only: nothing to return for GET_REPORT, nothing to accept.
//--------------------------------------------------------------------+

uint16_t tud_hid_get_report_cb(uint8_t instance, uint8_t report_id,
                               hid_report_type_t report_type, uint8_t *buffer, uint16_t reqlen) {
    (void) instance;
    (void) report_id;
    (void) report_type;
    (void) buffer;
    (void) reqlen;
    return 0;
}

void tud_hid_set_report_cb(uint8_t instance, uint8_t report_id,
                           hid_report_type_t report_type, uint8_t const *buffer, uint16_t bufsize) {
    (void) instance;
    (void) report_id;
    (void) report_type;
    (void) buffer;
    (void) bufsize;
}

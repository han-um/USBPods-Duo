// SPDX-License-Identifier: GPL-3.0-only
//
// Software mic boost - see mic_gain.h.
// Adapted from giiyms/usbpods-max (src/mic_gain.c, GPL-3.0-only).

#include "mic_gain.h"

#include <stdio.h>
#include <string.h>

#include "usbpods_board.h"

// Q8 linear multipliers: round(256 * 10^(dB/20)) for dB = 0..36.
static const uint16_t gain_q8[MIC_GAIN_DB_MAX + 1] = {
      256,   287,   322,   362,   406,   455,   511,   573,   643,   722,
      810,   908,  1019,  1144,  1283,  1440,  1615,  1812,  2033,  2282,
     2560,  2872,  3223,  3616,  4057,  4552,  5108,  5731,  6430,  7215,
     8095,  9083, 10192, 11435, 12830, 14396, 16153
};

static volatile uint8_t gain_db = 0;
static volatile bool    muted   = false;

// set_db() may run in interrupt context, where there is no clock to read; it
// only raises `changed`, and the main-loop task turns that into a deadline.
static volatile bool changed         = false;
static bool          persist_pending = false;
static uint32_t      persist_at_ms   = 0;

#define PERSIST_DELAY_MS 2000   // a slider drag sends many values; store the last

void mic_gain_init(void) {
    uint8_t db = read_mic_gain_flash();
    if (db > MIC_GAIN_DB_MAX) db = 0;
    gain_db = db;
    muted = false;
    changed = false;
    persist_pending = false;
    printf("[GAIN] mic boost %u dB (stored)\n", (unsigned) db);
}

void mic_gain_set_db(uint8_t db) {
    if (db > MIC_GAIN_DB_MAX) db = MIC_GAIN_DB_MAX;
    if (db == gain_db) return;
    gain_db = db;
    changed = true;
}

uint8_t mic_gain_get_db(void) {
    return gain_db;
}

void mic_gain_set_mute(bool mute) {
    muted = mute;
}

bool mic_gain_get_mute(void) {
    return muted;
}

// Linear up to a knee at 0.75 full scale, 1/4 slope above it, then a hard
// clamp. Loud peaks get squashed instead of wrapping or clipping square.
static inline int16_t soft_clip(int32_t y) {
    const int32_t MAX  = 32767;
    const int32_t KNEE = 24576;
    if (y > KNEE) {
        y = KNEE + ((y - KNEE) >> 2);
        if (y > MAX) y = MAX;
    } else if (y < -KNEE) {
        y = -KNEE + ((y + KNEE) >> 2);
        if (y < -MAX) y = -MAX;
    }
    return (int16_t) y;
}

void mic_gain_apply(int16_t *samples, uint32_t n) {
    if (muted) {
        memset(samples, 0, n * sizeof(int16_t));
        return;
    }
    uint8_t db = gain_db;
    if (db == 0) return;

    int32_t mul = gain_q8[db];
    for (uint32_t i = 0; i < n; i++) {
        samples[i] = soft_clip(((int32_t) samples[i] * mul) >> 8);
    }
}

void mic_gain_persist_task(uint32_t now_ms, bool allow_store) {
    if (changed) {
        changed = false;
        persist_pending = true;
        persist_at_ms = now_ms + PERSIST_DELAY_MS;
        printf("[GAIN] mic boost %u dB\n", (unsigned) gain_db);
    }
    if (!persist_pending) return;
    if ((int32_t) (now_ms - persist_at_ms) < 0) return;
    if (!allow_store) return;

    persist_pending = false;
    uint8_t db = gain_db;
    if (db == read_mic_gain_flash()) return;
    if (write_mic_gain_flash(db)) {
        printf("[GAIN] stored %u dB\n", (unsigned) db);
    } else {
        printf("[GAIN] storing %u dB FAILED\n", (unsigned) db);
    }
}

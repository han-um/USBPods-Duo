// SPDX-License-Identifier: GPL-3.0-only
//
// Software mic boost, applied to the decoded PCM after the AAC-ELD decoder and
// before the USB mic endpoint. AirPods have no gain opcode for the hi-res mic,
// so this is plain digital gain with a soft-clip limiter.
//
// Adapted from giiyms/usbpods-max (src/mic_gain.c, GPL-3.0-only). Board
// independent: time comes in as an argument, storage goes through
// usbpods_board.h.

#ifndef MIC_GAIN_H
#define MIC_GAIN_H

#include <stdint.h>
#include <stdbool.h>

#define MIC_GAIN_DB_MIN  0
// usbpods-max stops at 24 dB. The AirPods mic is quiet enough that 24 dB is
// only about right for speech, so leave room above it.
#define MIC_GAIN_DB_MAX  36

// Load the stored gain (0 dB if nothing valid is stored). Call once at boot.
void mic_gain_init(void);

// Safe from interrupt context: they only write RAM. set_db clamps to 0..36 dB
// and marks the value for storing by mic_gain_persist_task().
void    mic_gain_set_db(uint8_t db);
uint8_t mic_gain_get_db(void);

// Mute from the host's recording mute control. Not stored.
void mic_gain_set_mute(bool mute);
bool mic_gain_get_mute(void);

// Boost + limiter, in place. Does nothing at 0 dB unmuted.
void mic_gain_apply(int16_t *samples, uint32_t n);

// Store a changed gain once it has been stable for a moment. Call from the
// main loop, never from an interrupt. With allow_store false the change stays
// pending: writing flash stalls the system for tens of ms, so the caller holds
// it back while audio is running.
void mic_gain_persist_task(uint32_t now_ms, bool allow_store);

#endif // MIC_GAIN_H

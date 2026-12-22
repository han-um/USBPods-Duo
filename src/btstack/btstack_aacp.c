// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 han-um
// Derived from librepods (https://github.com/librepods-org/librepods), GPL-3.0.
//
// AACP (Apple Accessory Protocol) channel — the AirPods hi-res mic transport.
//
// Opens an outgoing L2CAP channel on PSM 0x1001 over the existing ACL link,
// runs the fixed init sequence (handshake / SET_FEATURE_FLAGS /
// REQUEST_NOTIFICATIONS), then drives the microphone stream: a START opcode
// makes the AirPods push type-0x58 SDUs carrying AAC-ELD access units, which
// are demuxed here and handed to the decoder (aacp_mic_dec.c).
//
// All byte sequences and the 0x58 demux layout are ports of librepods
// (linux-rust branch, GPL-3.0) — see that project's aacp_audio.rs.
//
// LOGGING RULE: these handlers run in the BTstack run loop, where a burst of
// blocking log output has caused A2DP underruns. No per-packet logging on the
// audio path; telemetry is aggregated and printed at most once per second.
//

#include <stdio.h>
#include <string.h>

#include "btstack.h"
#include "btstack_aacp.h"
#include "aacp_mic_dec.h"
#include "btstack_avdtp_source.h"
#include "aacp_ear.h"
#include "../hid_consumer.h"

#define AACP_PSM              0x1001
// Requested local MTU. BTstack clamps this to l2cap_max_mtu() =
// HCI_ACL_PAYLOAD_SIZE - 4 (currently 1691), which is what actually gets
// advertised. Measured audio SDUs top out around 354 bytes, well under that;
// if larger SDUs ever get dropped, raise HCI_ACL_PAYLOAD_SIZE in
// btstack_config.h rather than this constant.
#define AACP_LOCAL_MTU        4096
#define AACP_CONNECT_DELAY_MS 1500   // let A2DP settle before opening the channel
#define AACP_RETRY_DELAY_MS   3000   // delay between connect retries
#define AACP_MAX_ATTEMPTS     3      // initial attempt + retries per A2DP session

// Mic lifecycle: the ONLY trigger is the USB alt setting — main.c calls
// aacp_mic_start()/aacp_mic_stop() when the host opens/closes the recording
// stream. If the host opens the mic before the AACP channel is up (or the
// channel drops mid-capture), the start is remembered and fired as soon as
// the first control packet confirms the channel.

// --- Fixed init byte sequences (verbatim from librepods) ---

// 1) Handshake: 16 bytes sent raw (the 04 00 04 00 data header is part of it).
static const uint8_t aacp_handshake[] = {
    0x00, 0x00, 0x04, 0x00, 0x01, 0x00, 0x02, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
};

// 2) SET_FEATURE_FLAGS (opcode 0x004D): 04 00 04 00 | 4D 00 | FF 00 00 00 00 00 00 00
static const uint8_t aacp_set_feature_flags[] = {
    0x04, 0x00, 0x04, 0x00, 0x4D, 0x00,
    0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
};

// 3) REQUEST_NOTIFICATIONS (opcode 0x000F): 04 00 04 00 | 0F 00 | FF FF FF FF
static const uint8_t aacp_request_notifications[] = {
    0x04, 0x00, 0x04, 0x00, 0x0F, 0x00,
    0xFF, 0xFF, 0xFF, 0xFF
};

// --- Dual-connect ownership (control command 0x0009; librepods ids) ---
// Ported from giiyms/usbpods-max. id 0x06 "owns connection": 01 = this host
// claims the audio stream, 00 = gives it up. id 0x20 "connect automatically"
// = 01 keeps the AirPods coming back to this host.
static const uint8_t aacp_owns_claim[] = {
    0x04, 0x00, 0x04, 0x00, 0x09, 0x00, 0x06, 0x01, 0x00, 0x00, 0x00
};
static const uint8_t aacp_owns_giveup[] = {
    0x04, 0x00, 0x04, 0x00, 0x09, 0x00, 0x06, 0x00, 0x00, 0x00, 0x00
};
static const uint8_t aacp_autocon_on[] = {
    0x04, 0x00, 0x04, 0x00, 0x09, 0x00, 0x20, 0x01, 0x00, 0x00, 0x00
};
// 0x0011 smart-routing response carrying this key = "you no longer own it".
static const char aacp_own_false_key[] = "SetOwnershipToFalse";

// --- Mic stream control byte sequences (verbatim from librepods) ---

static const uint8_t aacp_mic_start_bytes[] = {
    0x04, 0x00, 0x04, 0x00, 0x58, 0x00, 0x00, 0x00,
    0x09, 0x00, 0x00, 0x01, 0x82, 0x00, 0x00, 0x00,
    0x04, 0x96, 0x00
};

static const uint8_t aacp_mic_stop_bytes[] = {
    0x04, 0x00, 0x04, 0x00, 0x58, 0x00, 0x00, 0x00,
    0x02, 0x00, 0x03, 0x01
};

// --- TX queue (ordered; one packet sent per CAN_SEND_NOW event) ---
// Entries reference static const byte arrays only, so no payload copies.
typedef struct {
    const uint8_t *data;
    uint16_t       len;
} aacp_pkt_t;

#define AACP_TX_QUEUE_LEN 8
static aacp_pkt_t aacp_tx_queue[AACP_TX_QUEUE_LEN];
static uint8_t    aacp_tx_head = 0;   // next slot to send
static uint8_t    aacp_tx_count = 0;  // pending packets

static uint16_t   aacp_cid       = 0;
static bool       aacp_connected = false;
static bd_addr_t  aacp_addr;
static uint8_t    aacp_attempts  = 0;      // connect attempts this A2DP session
static bool       aacp_got_control = false; // first valid AACP control packet seen
static uint8_t    aacp_owns = AACP_OWNS_UNKNOWN;

// --- Ear detection -> host media keys (ported from giiyms/usbpods-max) ---
// Debounced in/out-of-ear state. Taking them out sends HID Pause only when
// the host is actually playing; putting them back sends HID Play only if we
// paused. The first report after connect never sends a key.
static uint8_t aacp_ear_a = 0xFF;          // last raw report (primary)
static uint8_t aacp_ear_b = 0xFF;          // last raw report (secondary)
static bool    aacp_ear_known       = false;
static bool    aacp_ear_off         = false;
static bool    aacp_ear_pending     = false;
static bool    aacp_ear_pending_off = false;
static bool    aacp_resume_pending  = false;
static btstack_timer_source_t aacp_ear_timer;

static void aacp_ear_reset(void) {
    btstack_run_loop_remove_timer(&aacp_ear_timer);
    aacp_ear_a = aacp_ear_b = 0xFF;
    aacp_ear_known      = false;
    aacp_ear_off        = false;
    aacp_ear_pending    = false;
    aacp_resume_pending = false;
}

static btstack_timer_source_t aacp_connect_timer;

// --- Mic stream state ---

// type-0x58 audio SDU layout: 22-byte header, then N x [ts:u32 LE][len:u8][au].
#define TYPE58_HEADER_LEN 22

static bool aacp_mic_running = false;   // START sent, STOP not yet sent
static bool aacp_mic_want    = false;   // host wants the mic (USB alt 1),
                                        // start deferred until channel is up
static btstack_timer_source_t aacp_mic_stats_timer;    // 1 Hz report

// RX statistics — cumulative since START, plus per-interval rates.
static struct {
    uint32_t sdu_total;     // audio SDUs seen
    uint32_t au_total;      // AUs demuxed
    uint32_t sdu_interval;  // audio SDUs this report interval
    uint32_t au_interval;   // AUs this report interval
    uint32_t au_bytes_interval;
    uint16_t au_min, au_max;        // AU size bounds (cumulative)
    uint16_t sdu_max;               // largest audio SDU seen (cumulative)
    uint16_t demux_short;           // SDUs whose trailer didn't parse cleanly
    uint32_t last_sdu_ms;           // for stall observation in the report
} mic_stats;

static void aacp_packet_handler(uint8_t packet_type, uint16_t channel, uint8_t *packet, uint16_t size);

// ------------------------------------------------------------------

void aacp_init(void) {
    aacp_cid         = 0;
    aacp_connected   = false;
    aacp_tx_head     = 0;
    aacp_tx_count    = 0;
    aacp_mic_running = false;
}

static void aacp_do_connect(btstack_timer_source_t *ts) {
    UNUSED(ts);
    if (aacp_cid != 0) return;  // already connecting/connected
    aacp_attempts++;
    printf("[AACP] connecting to %s PSM 0x%04x (attempt %u/%u, local mtu %u) ...\n",
           bd_addr_to_str(aacp_addr), AACP_PSM, aacp_attempts, AACP_MAX_ATTEMPTS,
           btstack_min(AACP_LOCAL_MTU, l2cap_max_mtu()));
    uint8_t status = l2cap_create_channel(aacp_packet_handler, aacp_addr, AACP_PSM,
                                          AACP_LOCAL_MTU, &aacp_cid);
    if (status != ERROR_CODE_SUCCESS) {
        printf("[AACP] l2cap_create_channel failed: 0x%02x\n", status);
        aacp_cid = 0;
    }
}

// Re-arm the connect timer for a retry, if attempts remain.
static void aacp_schedule_retry(void) {
    if (aacp_attempts >= AACP_MAX_ATTEMPTS) {
        printf("[AACP] giving up after %u attempts. If this persists: re-pair "
               "(BOOTSEL long press) so the AirPods pick up our DID record.\n", aacp_attempts);
        return;
    }
    printf("[AACP] retrying in %d ms\n", AACP_RETRY_DELAY_MS);
    btstack_run_loop_remove_timer(&aacp_connect_timer);
    btstack_run_loop_set_timer_handler(&aacp_connect_timer, aacp_do_connect);
    btstack_run_loop_set_timer(&aacp_connect_timer, AACP_RETRY_DELAY_MS);
    btstack_run_loop_add_timer(&aacp_connect_timer);
}

void aacp_connect(bd_addr_t addr) {
    if (aacp_cid != 0) {
        printf("[AACP] connect ignored, channel already active (cid 0x%04x)\n", aacp_cid);
        return;
    }
    memcpy(aacp_addr, addr, sizeof(bd_addr_t));
    aacp_attempts    = 0;
    aacp_got_control = false;
    printf("[AACP] scheduling connect in %d ms\n", AACP_CONNECT_DELAY_MS);
    btstack_run_loop_remove_timer(&aacp_connect_timer);
    btstack_run_loop_set_timer_handler(&aacp_connect_timer, aacp_do_connect);
    btstack_run_loop_set_timer(&aacp_connect_timer, AACP_CONNECT_DELAY_MS);
    btstack_run_loop_add_timer(&aacp_connect_timer);
}

static void aacp_mic_teardown(void);   // fwd

void aacp_disconnect(void) {
    btstack_run_loop_remove_timer(&aacp_connect_timer);
    aacp_mic_teardown();
    if (aacp_cid != 0) {
        l2cap_disconnect(aacp_cid);
    }
    aacp_cid       = 0;
    aacp_connected = false;
    aacp_tx_head   = 0;
    aacp_tx_count  = 0;
    aacp_owns      = AACP_OWNS_UNKNOWN;
    aacp_ear_reset();
}

bool aacp_is_connected(void) {
    return aacp_connected;
}

uint8_t aacp_get_owns(void) {
    return aacp_owns;
}

// ------------------------------------------------------------------
// TX queue

static bool aacp_tx_enqueue(const uint8_t *data, uint16_t len) {
    if (aacp_tx_count >= AACP_TX_QUEUE_LEN) {
        printf("[AACP] TX queue full, dropping %u-byte packet\n", len);
        return false;
    }
    uint8_t slot = (uint8_t)((aacp_tx_head + aacp_tx_count) % AACP_TX_QUEUE_LEN);
    aacp_tx_queue[slot].data = data;
    aacp_tx_queue[slot].len  = len;
    aacp_tx_count++;
    if (aacp_cid != 0) l2cap_request_can_send_now_event(aacp_cid);
    return true;
}

static void aacp_handle_can_send_now(void) {
    if (aacp_tx_count == 0) return;
    aacp_pkt_t *p = &aacp_tx_queue[aacp_tx_head];
    uint8_t status = l2cap_send(aacp_cid, (uint8_t *) p->data, p->len);
    if (status != ERROR_CODE_SUCCESS) {
        printf("[AACP] l2cap_send failed: 0x%02x (retrying)\n", status);
        l2cap_request_can_send_now_event(aacp_cid);  // retry same packet
        return;
    }
    printf("[AACP] sent %u bytes (%u queued)\n", p->len, (unsigned)(aacp_tx_count - 1));
    aacp_tx_head = (uint8_t)((aacp_tx_head + 1) % AACP_TX_QUEUE_LEN);
    aacp_tx_count--;
    if (aacp_tx_count > 0) l2cap_request_can_send_now_event(aacp_cid);
}

static void aacp_queue_init_sequence(void) {
    aacp_tx_enqueue(aacp_handshake,             sizeof(aacp_handshake));
    aacp_tx_enqueue(aacp_set_feature_flags,     sizeof(aacp_set_feature_flags));
    aacp_tx_enqueue(aacp_request_notifications, sizeof(aacp_request_notifications));
    // Claim the stream for this host and keep auto-connect on, so a
    // dual-connected iPhone does not silently keep/steal the sink.
    aacp_tx_enqueue(aacp_owns_claim,            sizeof(aacp_owns_claim));
    aacp_tx_enqueue(aacp_autocon_on,            sizeof(aacp_autocon_on));
    aacp_owns = AACP_OWNS_YES;
}

void aacp_reassert_ownership(void) {
    if (aacp_cid == 0 || !aacp_connected) {
        printf("[AACP] reassert owns skipped (channel down)\n");
        return;
    }
    aacp_tx_enqueue(aacp_owns_claim, sizeof(aacp_owns_claim));
    aacp_tx_enqueue(aacp_autocon_on, sizeof(aacp_autocon_on));
    aacp_owns = AACP_OWNS_YES;
    printf("[AACP] reassert owns=1 auto-conn=1\n");
}

static bool aacp_pkt_contains(const uint8_t *pkt, uint16_t len, const char *needle) {
    uint16_t nlen = (uint16_t) strlen(needle);
    if (len < nlen) return false;
    for (uint16_t i = 0; (uint32_t) i + nlen <= len; i++) {
        if (memcmp(pkt + i, needle, nlen) == 0) return true;
    }
    return false;
}

// Ownership notifications from the AirPods. Only state transitions are
// logged, so this stays quiet on the control channel.
static void aacp_handle_ownership(const uint8_t *pkt, uint16_t size) {
    uint16_t opcode = little_endian_read_16(pkt, 4);
    if (opcode == 0x0009 && size >= 8 && pkt[6] == 0x06) {
        uint8_t prev = aacp_owns;
        aacp_owns = pkt[7];
        // We had claimed it and the AirPods now say otherwise: the other
        // host is playing. Stop fighting until USB asks for the sink again.
        if (prev == AACP_OWNS_YES && aacp_owns == AACP_OWNS_NO) {
            printf("[AACP] owns 1->0 (another host took the stream)\n");
            avdtp_dual_connect_note_they_own();
        }
        return;
    }
    if (opcode == 0x0011 && aacp_pkt_contains(pkt, size, aacp_own_false_key)) {
        printf("[AACP] 0x11 SetOwnershipToFalse - yielding the stream\n");
        if (avdtp_usb_is_streaming()) {
            // The other device asked for the AirPods: stop the host player
            // rather than let it play into nothing.
            hid_consumer_pause();
        }
        aacp_tx_enqueue(aacp_owns_giveup, sizeof(aacp_owns_giveup));
        aacp_owns = AACP_OWNS_NO;
        avdtp_dual_connect_note_they_own();
    }
}

// ------------------------------------------------------------------
// Mic stream

// 1 Hz statistics report. Two short lines per second — safe log volume.
// Doubles as the stream stall watchdog: no audio SDU for >2000ms while
// capture is active → STOP + START to restart the stream.
static void aacp_mic_stats_report(btstack_timer_source_t *ts) {
    uint32_t now = btstack_run_loop_get_time_ms();
    // Covers BOTH stall cases: stream died mid-capture AND "START ignored"
    // (no SDU ever arrived — happens when START lands too soon after the
    // AACP handshake, e.g. host opened the mic before/during BT connect;
    // last_sdu_ms is initialized to the START time so the retry kicks in
    // 2s later either way).
    bool stalled = (now - mic_stats.last_sdu_ms) > 2000;
    uint32_t avg = mic_stats.au_interval ? (mic_stats.au_bytes_interval / mic_stats.au_interval) : 0;
    printf("[MIC] sdu/s=%lu au/s=%lu au min/avg/max=%u/%lu/%u sdu_max=%u total_au=%lu%s%s\n",
           (unsigned long) mic_stats.sdu_interval,
           (unsigned long) mic_stats.au_interval,
           mic_stats.au_min == 0xFFFF ? 0 : mic_stats.au_min,
           (unsigned long) avg,
           mic_stats.au_max,
           mic_stats.sdu_max,
           (unsigned long) mic_stats.au_total,
           mic_stats.demux_short ? " DEMUX_SHORT!" : "",
           stalled ? " STALLED>2s" : "");
    aacp_mic_dec_report();
    mic_stats.sdu_interval = 0;
    mic_stats.au_interval = 0;
    mic_stats.au_bytes_interval = 0;

    if (stalled && aacp_cid != 0 && aacp_connected) {
        printf("[MIC] stall watchdog: restarting stream (STOP + START)\n");
        aacp_tx_enqueue(aacp_mic_stop_bytes,  sizeof(aacp_mic_stop_bytes));
        aacp_tx_enqueue(aacp_mic_start_bytes, sizeof(aacp_mic_start_bytes));
        mic_stats.last_sdu_ms = now;   // give the restart a fresh 2s window
    }

    btstack_run_loop_set_timer(ts, 1000);
    btstack_run_loop_add_timer(ts);
}

void aacp_mic_start(void) {
    aacp_mic_want = true;
    if (aacp_cid == 0 || !aacp_connected) {
        printf("[MIC] start deferred — AACP channel not open yet\n");
        return;
    }
    if (aacp_mic_running) return;
    aacp_mic_running = true;

    memset(&mic_stats, 0, sizeof(mic_stats));
    mic_stats.au_min = 0xFFFF;
    mic_stats.last_sdu_ms = btstack_run_loop_get_time_ms();

    // The decoder was opened at boot (thread context — opening it here, in
    // the BTstack callback, hung the system). Stats-only if boot init failed.
    if (!aacp_mic_dec_ready()) {
        printf("[MIC] WARNING: decoder unavailable, continuing stats-only\n");
    }
    aacp_mic_dec_reset_stats();
    aacp_mic_pcm_reset();   // fresh USB PCM session

    printf("[MIC] sending START (hi-res mic, AAC-ELD mono 64kHz expected)\n");
    aacp_tx_enqueue(aacp_mic_start_bytes, sizeof(aacp_mic_start_bytes));

    btstack_run_loop_remove_timer(&aacp_mic_stats_timer);
    btstack_run_loop_set_timer_handler(&aacp_mic_stats_timer, aacp_mic_stats_report);
    btstack_run_loop_set_timer(&aacp_mic_stats_timer, 1000);
    btstack_run_loop_add_timer(&aacp_mic_stats_timer);
}

void aacp_mic_stop(void) {
    aacp_mic_want = false;
    if (!aacp_mic_running) return;
    printf("[MIC] sending STOP (total: %lu SDUs, %lu AUs)\n",
           (unsigned long) mic_stats.sdu_total, (unsigned long) mic_stats.au_total);
    if (aacp_cid != 0 && aacp_connected) {
        aacp_tx_enqueue(aacp_mic_stop_bytes, sizeof(aacp_mic_stop_bytes));
    }
    aacp_mic_teardown();
}

bool aacp_mic_active(void) {
    return aacp_mic_running;
}

// Stop timers / clear state without sending anything (channel may be gone).
static void aacp_mic_teardown(void) {
    aacp_mic_running = false;
    btstack_run_loop_remove_timer(&aacp_mic_stats_timer);
}

// --- type-0x58 audio SDU handling (port of librepods aacp_audio.rs) ---

// Predicate for 0x58 *audio* frames (subtype 0x0001).
static bool aacp_is_audio_sdu(const uint8_t *sdu, uint16_t size) {
    return size >= 8
        && sdu[0] == 0x04
        && sdu[2] == 0x04
        && little_endian_read_16(sdu, 4) == 0x0058
        && little_endian_read_16(sdu, 6) == 0x0001;
}

// Walk the sub-frames of one 0x58 audio SDU: 22-byte header, then
// N x [timestamp:u32 LE][au_len:u8][AU bytes]. Each AU goes to the AAC-ELD
// decoder; size statistics feed the 1 Hz report.
static void aacp_handle_audio_sdu(const uint8_t *sdu, uint16_t size) {
    mic_stats.sdu_total++;
    mic_stats.sdu_interval++;
    if (size > mic_stats.sdu_max) mic_stats.sdu_max = size;
    mic_stats.last_sdu_ms = btstack_run_loop_get_time_ms();

    uint16_t off = TYPE58_HEADER_LEN;
    while ((uint32_t) off + 5 <= size) {
        uint8_t au_len = sdu[off + 4];
        uint16_t start = off + 5;
        uint32_t end   = (uint32_t) start + au_len;
        if (end > size) {          // truncated trailer — count and stop
            mic_stats.demux_short++;
            break;
        }
        aacp_mic_dec_decode(&sdu[start], au_len);
        mic_stats.au_total++;
        mic_stats.au_interval++;
        mic_stats.au_bytes_interval += au_len;
        if (au_len < mic_stats.au_min) mic_stats.au_min = au_len;
        if (au_len > mic_stats.au_max) mic_stats.au_max = au_len;
        off = (uint16_t) end;
    }
}

// ------------------------------------------------------------------
// Ear detection (opcode 0x0006) and stem presses (opcode 0x0019)

static void aacp_ear_timer_fired(btstack_timer_source_t *ts) {
    UNUSED(ts);
    if (!aacp_ear_pending) return;
    aacp_ear_pending = false;
    bool now_off = aacp_ear_pending_off;
    if (!aacp_ear_known) {
        aacp_ear_known = true;
        aacp_ear_off   = now_off;
        return;   // first report after connect: never start/stop media
    }
    if (now_off == aacp_ear_off) return;
    aacp_ear_off = now_off;

    if (now_off) {
        // Pause only if the host is really playing through us; otherwise a
        // later put-on would start media the user never had running.
        if (check_is_streaming() && avdtp_usb_is_streaming()) {
            hid_consumer_pause();
            aacp_resume_pending = true;
            printf("[AACP] out of ear: HID Pause (resume pending)\n");
        }
    } else if (aacp_resume_pending) {
        aacp_resume_pending = false;
        hid_consumer_play();
        printf("[AACP] back in ear: HID Play\n");
    }
}

static void aacp_ear_consider(uint8_t a, uint8_t b) {
    if (a == 0xFF || b == 0xFF) return;   // unknown: ignore
    bool off = aacp_ear_is_off_head(a, b);
    if (aacp_ear_pending && aacp_ear_pending_off == off) return;
    if (aacp_ear_known && !aacp_ear_pending && aacp_ear_off == off) return;
    aacp_ear_pending     = true;
    aacp_ear_pending_off = off;
    btstack_run_loop_remove_timer(&aacp_ear_timer);
    btstack_run_loop_set_timer_handler(&aacp_ear_timer, aacp_ear_timer_fired);
    btstack_run_loop_set_timer(&aacp_ear_timer, aacp_ear_commit_delay_ms(off, aacp_resume_pending));
    btstack_run_loop_add_timer(&aacp_ear_timer);
}

static void aacp_handle_ear_and_stem(const uint8_t *pkt, uint16_t size) {
    uint16_t opcode = little_endian_read_16(pkt, 4);
    if (opcode == 0x0006 && size >= 7) {
        uint8_t a = pkt[6];
        uint8_t b = (size >= 8) ? pkt[7] : pkt[6];
        if (a != aacp_ear_a || b != aacp_ear_b) {
            aacp_ear_a = a;
            aacp_ear_b = b;
            printf("[AACP] ear %u/%u (0=in 1=out 2=case)\n", (unsigned) a, (unsigned) b);
            aacp_ear_consider(a, b);
        }
        return;
    }
    // Stem press: 04 00 04 00 19 00 <type> <bud>. librepods defaults:
    // single = play/pause, double = next, triple = previous. Long press
    // (0x08) is left to the AirPods (noise-control cycle).
    if (opcode == 0x0019 && size == 8 && (pkt[7] == 0x01 || pkt[7] == 0x02)) {
        switch (pkt[6]) {
            case 0x05: hid_consumer_play_pause(); break;
            case 0x06: hid_consumer_next();       break;
            case 0x07: hid_consumer_prev();       break;
            default: return;
        }
        printf("[AACP] stem press type=0x%02X bud=0x%02X\n", pkt[6], pkt[7]);
    }
}

// ------------------------------------------------------------------

static void aacp_packet_handler(uint8_t packet_type, uint16_t channel, uint8_t *packet, uint16_t size) {
    UNUSED(channel);
    switch (packet_type) {
        case HCI_EVENT_PACKET:
            switch (hci_event_packet_get_type(packet)) {
                case L2CAP_EVENT_CHANNEL_OPENED: {
                    uint8_t  status = l2cap_event_channel_opened_get_status(packet);
                    uint16_t cid    = l2cap_event_channel_opened_get_local_cid(packet);
                    if (status != ERROR_CODE_SUCCESS) {
                        printf("[AACP] channel open FAILED: status 0x%02x\n", status);
                        aacp_cid       = 0;
                        aacp_connected = false;
                        aacp_schedule_retry();
                        return;
                    }
                    aacp_cid       = cid;
                    aacp_connected = true;
                    printf("[AACP] channel OPEN cid 0x%04x remote_mtu %u — starting handshake\n",
                           cid, l2cap_event_channel_opened_get_remote_mtu(packet));
                    aacp_queue_init_sequence();
                    break;
                }
                case L2CAP_EVENT_CAN_SEND_NOW:
                    aacp_handle_can_send_now();
                    break;
                case L2CAP_EVENT_CHANNEL_CLOSED:
                    printf("[AACP] channel CLOSED\n");
                    aacp_cid       = 0;
                    aacp_connected = false;
                    aacp_tx_head   = 0;
                    aacp_tx_count  = 0;
                    aacp_owns      = AACP_OWNS_UNKNOWN;
                    aacp_ear_reset();
                    aacp_mic_teardown();
                    break;
                default:
                    break;
            }
            break;

        case L2CAP_DATA_PACKET:
            // Audio SDUs first (hot path once the mic runs — stats only, no logs).
            if (aacp_is_audio_sdu(packet, size)) {
                aacp_handle_audio_sdu(packet, size);
                break;
            }

            // Control packets: 04 00 04 00 data header + u16le opcode.
            // Not logged per packet — the AirPods send occasional multi-
            // hundred-byte info bursts that must not stall the run loop.
            if (size >= 6 && packet[0] == 0x04 && packet[1] == 0x00 &&
                packet[2] == 0x04 && packet[3] == 0x00) {
                aacp_handle_ownership(packet, size);
                aacp_handle_ear_and_stem(packet, size);
                if (!aacp_got_control) {
                    aacp_got_control = true;
                    printf("[AACP] control channel confirmed (first packet)\n");
                    // Host already holds the mic open (USB alt 1)? Fire the
                    // deferred START now that the channel is confirmed.
                    if (aacp_mic_want && !aacp_mic_running) {
                        printf("[MIC] firing deferred START\n");
                        aacp_mic_start();
                    }
                }
            }
            break;

        default:
            break;
    }
}

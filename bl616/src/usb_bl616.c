// SPDX-License-Identifier: GPL-3.0-only
//
// USB side of the BL616 build, on CherryUSB: a UAC2 headset (48 kHz stereo
// speaker, 64 kHz mono mic) plus a CDC-ACM port that carries the log.
// Counterpart of pico2w/src/tinyusb/ (uac.c, usb_descriptors.*, debug_cdc.c).
//
// USB must be started after the Bluetooth controller: the controller's start-up
// resets the power domain the USB PHY sits in (the SDK's ble_usb_router example
// says so, and on the board a USB started earlier got at most one bus reset
// and then stayed dead, its PHY power bit cleared). So usb_bl616_init() is
// called from the BTstack task once the controller reports itself working.
//
// What differs from the Pico build, and why:
//
// - BL616's device controller has four endpoints besides EP0 (numbers 1..4,
//   one direction each as used by the SDK's demos). They go to: speaker OUT,
//   mic IN, log IN, log OUT. So there is no audio interrupt endpoint (the host
//   is not told when the volume is changed on the AirPods) and no HID
//   interface. The CDC notification endpoint is declared as number 5, which
//   the controller driver accepts and ignores - the SDK's own CDC demo does
//   the same.
// - The SDK's audio class driver hard-codes the volume range to -100..0 dB, so
//   the class requests are handled here instead (speaker -50..0 dB, mic boost
//   0..+36 dB, two fixed clocks).
// - Endpoint callbacks run in the USB interrupt. They only move samples and
//   set flags; everything that calls BTstack runs from usb_bl616_service().

#include "usb_bl616.h"

#include <stdio.h>
#include <string.h>

#include "usbd_core.h"
#include "usbd_cdc_acm.h"
#include "usb_audio.h"
#include "bflb_irq.h"
#include "bflb_efuse.h"

#include "btstack_avdtp_source.h"
#include "aacp_mic_dec.h"
#include "mic_gain.h"
#include "boot_crumbs.h"

#define BUSID 0

// ---- identity ---------------------------------------------------------------
// Not the Pico build's PID: the descriptors differ, and Windows keeps what it
// learned about a VID/PID (see pico2w/src/tinyusb/usb_descriptors.c).
#define USBD_VID        0xCafe
#define USBD_PID        0x4300
#define USBD_MAX_POWER  200

// ---- interfaces, endpoints, entities ----------------------------------------
#define ITF_AUDIO_CONTROL  0
#define ITF_AUDIO_SPK      1
#define ITF_AUDIO_MIC      2
#define ITF_CDC            3   // + 4 for the data interface
#define ITF_TOTAL          5

#define EP_MIC_IN       0x81
#define EP_SPK_OUT      0x02
#define EP_CDC_IN       0x83
#define EP_CDC_OUT      0x04
#define EP_CDC_INT      0x85   // beyond the controller's four: accepted, ignored

// Same entity ids as the Pico build.
#define ENT_SPK_INPUT_TERMINAL   0x01
#define ENT_SPK_FEATURE_UNIT     0x02
#define ENT_SPK_OUTPUT_TERMINAL  0x03
#define ENT_SPK_CLOCK            0x04
#define ENT_MIC_INPUT_TERMINAL   0x11
#define ENT_MIC_FEATURE_UNIT     0x12
#define ENT_MIC_OUTPUT_TERMINAL  0x13
#define ENT_MIC_CLOCK            0x14

#define SPK_RATE        48000u
#define MIC_RATE        64000u
#define SPK_PACKET_MAX  (((SPK_RATE / 1000) + 1) * 4)   // 16-bit stereo, +1 sample
#define MIC_SAMPLES_MS  (MIC_RATE / 1000)               // 64, mono
#define MIC_PACKET      (MIC_SAMPLES_MS * 2)
#define MIC_PACKET_MAX  ((MIC_SAMPLES_MS + 1) * 2)

#define SPK_VOL_MIN_DB  (-50)

// ---- descriptors --------------------------------------------------------------
#define U16(x)  (uint8_t)((x) & 0xff), (uint8_t)(((x) >> 8) & 0xff)
#define U32(x)  (uint8_t)((x) & 0xff), (uint8_t)(((x) >> 8) & 0xff), \
                (uint8_t)(((x) >> 16) & 0xff), (uint8_t)(((x) >> 24) & 0xff)

#define CS_INTERFACE  0x24
#define CS_ENDPOINT   0x25

#define FU_CTRL_MUTE_VOLUME_RW  0x0000000Fu   // mute (bits 0-1) and volume (2-3), read/write

// Class-specific audio control descriptors after the header.
#define AC_CS_BODY_LEN  (8 + 17 + 18 + 12 + 8 + 17 + 14 + 12)
#define AS_ITF_LEN      (9 + 9 + 16 + 6 + 7 + 8)
#define AUDIO_FUNC_LEN  (8 + 9 + 9 + AC_CS_BODY_LEN + AS_ITF_LEN + AS_ITF_LEN)
#define CONFIG_TOTAL    (9 + AUDIO_FUNC_LEN + CDC_ACM_DESCRIPTOR_LEN)

// iso_itv: bInterval of the isochronous endpoints, 1 ms either way
// (4 = 2^3 microframes at high speed, 1 frame at full speed).
#define USBPODS_CONFIG_DESCRIPTOR(desc_type, iso_itv, cdc_mps)                                    \
    0x09, desc_type, U16(CONFIG_TOTAL), ITF_TOTAL, 0x01, 0x00, USB_CONFIG_BUS_POWERED,            \
        USB_CONFIG_POWER_MA(USBD_MAX_POWER),                                                      \
    /* IAD: audio function, 3 interfaces, UAC2 */                                                 \
    0x08, 0x0B, ITF_AUDIO_CONTROL, 0x03, 0x01, 0x00, 0x20, 0x00,                                  \
    /* audio control interface, no endpoint */                                                    \
    0x09, 0x04, ITF_AUDIO_CONTROL, 0x00, 0x00, 0x01, 0x01, 0x20, 0x00,                            \
    /* header: bcdADC 2.00, category headset */                                                   \
    0x09, CS_INTERFACE, 0x01, U16(0x0200), 0x04, U16(9 + AC_CS_BODY_LEN), 0x00,                   \
    /* speaker: clock (internal fixed, frequency readable) */                                     \
    0x08, CS_INTERFACE, 0x0A, ENT_SPK_CLOCK, 0x01, 0x01, 0x00, 0x00,                              \
    /* speaker: input terminal, USB streaming, 2 channels */                                      \
    0x11, CS_INTERFACE, 0x02, ENT_SPK_INPUT_TERMINAL, U16(0x0101), 0x00, ENT_SPK_CLOCK, 0x02,     \
        U32(0), 0x00, U16(0), 0x00,                                                               \
    /* speaker: feature unit, master mute + volume */                                             \
    0x12, CS_INTERFACE, 0x06, ENT_SPK_FEATURE_UNIT, ENT_SPK_INPUT_TERMINAL,                       \
        U32(FU_CTRL_MUTE_VOLUME_RW), U32(0), U32(0), 0x00,                                        \
    /* speaker: output terminal, headphones */                                                    \
    0x0C, CS_INTERFACE, 0x03, ENT_SPK_OUTPUT_TERMINAL, U16(0x0302), 0x00, ENT_SPK_FEATURE_UNIT,   \
        ENT_SPK_CLOCK, U16(0), 0x00,                                                              \
    /* mic: clock (internal fixed, frequency readable) */                                         \
    0x08, CS_INTERFACE, 0x0A, ENT_MIC_CLOCK, 0x01, 0x01, 0x00, 0x00,                              \
    /* mic: input terminal, generic microphone, 1 channel */                                      \
    0x11, CS_INTERFACE, 0x02, ENT_MIC_INPUT_TERMINAL, U16(0x0201), 0x00, ENT_MIC_CLOCK, 0x01,     \
        U32(0), 0x00, U16(0), 0x00,                                                               \
    /* mic: feature unit, master mute + volume (the boost) */                                     \
    0x0E, CS_INTERFACE, 0x06, ENT_MIC_FEATURE_UNIT, ENT_MIC_INPUT_TERMINAL,                       \
        U32(FU_CTRL_MUTE_VOLUME_RW), U32(0), 0x00,                                                \
    /* mic: output terminal, USB streaming */                                                     \
    0x0C, CS_INTERFACE, 0x03, ENT_MIC_OUTPUT_TERMINAL, U16(0x0101), 0x00, ENT_MIC_FEATURE_UNIT,   \
        ENT_MIC_CLOCK, U16(0), 0x00,                                                              \
    /* speaker streaming: alt 0 (idle), alt 1 (16-bit stereo PCM) */                              \
    0x09, 0x04, ITF_AUDIO_SPK, 0x00, 0x00, 0x01, 0x02, 0x20, 0x00,                                \
    0x09, 0x04, ITF_AUDIO_SPK, 0x01, 0x01, 0x01, 0x02, 0x20, 0x00,                                \
    0x10, CS_INTERFACE, 0x01, ENT_SPK_INPUT_TERMINAL, 0x00, 0x01, U32(1), 0x02, U32(0), 0x00,     \
    0x06, CS_INTERFACE, 0x02, 0x01, 0x02, 16,                                                     \
    /* isochronous OUT, adaptive (no feedback endpoint) */                                        \
    0x07, 0x05, EP_SPK_OUT, 0x09, U16(SPK_PACKET_MAX), iso_itv,                                   \
    0x08, CS_ENDPOINT, 0x01, 0x00, 0x00, 0x01, U16(1),                                            \
    /* mic streaming: alt 0 (idle), alt 1 (16-bit mono PCM) */                                    \
    0x09, 0x04, ITF_AUDIO_MIC, 0x00, 0x00, 0x01, 0x02, 0x20, 0x00,                                \
    0x09, 0x04, ITF_AUDIO_MIC, 0x01, 0x01, 0x01, 0x02, 0x20, 0x00,                                \
    0x10, CS_INTERFACE, 0x01, ENT_MIC_OUTPUT_TERMINAL, 0x00, 0x01, U32(1), 0x01, U32(0), 0x00,    \
    0x06, CS_INTERFACE, 0x02, 0x01, 0x02, 16,                                                     \
    /* isochronous IN, asynchronous */                                                            \
    0x07, 0x05, EP_MIC_IN, 0x05, U16(MIC_PACKET_MAX), iso_itv,                                    \
    0x08, CS_ENDPOINT, 0x01, 0x00, 0x00, 0x00, U16(0),                                            \
    /* log port */                                                                                \
    CDC_ACM_DESCRIPTOR_INIT(ITF_CDC, EP_CDC_INT, EP_CDC_OUT, EP_CDC_IN, cdc_mps, 0x00)

static const uint8_t device_descriptor[] = {
    USB_DEVICE_DESCRIPTOR_INIT(USB_2_0, 0xEF, 0x02, 0x01, USBD_VID, USBD_PID, 0x0100, 0x01)
};
static const uint8_t config_hs[] = {
    USBPODS_CONFIG_DESCRIPTOR(USB_DESCRIPTOR_TYPE_CONFIGURATION, 0x04, 512)
};
static const uint8_t config_fs[] = {
    USBPODS_CONFIG_DESCRIPTOR(USB_DESCRIPTOR_TYPE_CONFIGURATION, 0x01, 64)
};
static const uint8_t other_speed_hs[] = {   // what we would be at full speed
    USBPODS_CONFIG_DESCRIPTOR(USB_DESCRIPTOR_TYPE_OTHER_SPEED, 0x01, 64)
};
static const uint8_t other_speed_fs[] = {
    USBPODS_CONFIG_DESCRIPTOR(USB_DESCRIPTOR_TYPE_OTHER_SPEED, 0x04, 512)
};
static const uint8_t device_qualifier[] = {
    USB_DEVICE_QUALIFIER_DESCRIPTOR_INIT(USB_2_0, 0xEF, 0x02, 0x01, 0x01)
};
_Static_assert(sizeof(config_hs) == CONFIG_TOTAL, "config descriptor length");

static char serial_string[17] = "0000000000000000";

static const uint8_t *device_descriptor_cb(uint8_t speed) { (void)speed; return device_descriptor; }
static const uint8_t *config_descriptor_cb(uint8_t speed)
{
    return speed == USB_SPEED_HIGH ? config_hs : config_fs;
}
static const uint8_t *device_qualifier_cb(uint8_t speed) { (void)speed; return device_qualifier; }
static const uint8_t *other_speed_cb(uint8_t speed)
{
    return speed == USB_SPEED_HIGH ? other_speed_hs : other_speed_fs;
}
static const char langid_string[] = { 0x09, 0x04, 0x00 };   // English (US)

static const char *string_descriptor_cb(uint8_t speed, uint8_t index)
{
    (void)speed;
    switch (index) {
        case 0: return langid_string;
        case 1: return "USBPods";
        case 2: return "USBPods BL616";
        case 3: return serial_string;
        default: return NULL;
    }
}
static const struct usb_descriptor usbpods_descriptor = {
    .device_descriptor_callback = device_descriptor_cb,
    .config_descriptor_callback = config_descriptor_cb,
    .device_quality_descriptor_callback = device_qualifier_cb,
    .other_speed_descriptor_callback = other_speed_cb,
    .string_descriptor_callback = string_descriptor_cb,
};

// ---- state --------------------------------------------------------------------
static USB_NOCACHE_RAM_SECTION USB_MEM_ALIGNX uint8_t spk_buf[SPK_PACKET_MAX];
static USB_NOCACHE_RAM_SECTION USB_MEM_ALIGNX uint8_t mic_buf[MIC_PACKET];
static USB_NOCACHE_RAM_SECTION USB_MEM_ALIGNX uint8_t cdc_tx_buf[512];
static USB_NOCACHE_RAM_SECTION USB_MEM_ALIGNX uint8_t cdc_rx_buf[512];

static volatile bool configured;
static volatile bool spk_open, spk_armed;
static volatile bool mic_open, mic_armed;
static volatile bool spk_packet_seen;      // set per received packet, cleared by the service
static uint8_t       spk_idle_ticks;

static volatile bool mic_start_pending, mic_stop_pending;

// Speaker volume as the host set it (1/256 dB) and what the AirPods last got.
static volatile int16_t spk_volume;
static volatile uint8_t spk_mute;
static volatile bool    spk_volume_dirty;
static int16_t          spk_volume_last;
static uint8_t          spk_mute_last;

// ---- speaker ------------------------------------------------------------------
static void spk_arm(void)
{
    spk_armed = true;
    usbd_ep_start_read(BUSID, EP_SPK_OUT, spk_buf, sizeof(spk_buf));
}

// USB interrupt. One packet = 1 ms of 16-bit stereo.
static void spk_out_cb(uint8_t busid, uint8_t ep, uint32_t nbytes)
{
    (void)busid; (void)ep;
    if (nbytes >= 4) {
        const int16_t *pcm = (const int16_t *)spk_buf;
        spk_packet_seen = true;
        set_usb_streaming(true);
        avdtp_usb_note_pcm(pcm, (uint16_t)(nbytes / 2));
        audio_slot_push_samples(pcm, (uint16_t)(nbytes / 4));
    }
    if (spk_open) spk_arm();
    else          spk_armed = false;
}

// ---- mic ----------------------------------------------------------------------
// Queue 1 ms: 64 samples from the decoder's ring, silence for what is missing.
static void mic_arm(void)
{
    int16_t *pcm = (int16_t *)mic_buf;
    uint32_t got = aacp_mic_pcm_read(pcm, MIC_SAMPLES_MS);
    for (uint32_t i = got; i < MIC_SAMPLES_MS; i++) pcm[i] = 0;
    mic_gain_apply(pcm, MIC_SAMPLES_MS);
    mic_armed = true;
    usbd_ep_start_write(BUSID, EP_MIC_IN, mic_buf, MIC_PACKET);
}

static void mic_in_cb(uint8_t busid, uint8_t ep, uint32_t nbytes)
{
    (void)busid; (void)ep; (void)nbytes;
    if (mic_open) mic_arm();
    else          mic_armed = false;
}

bool usb_mic_take_start_request(void)
{
    uintptr_t f = bflb_irq_save();
    bool r = mic_start_pending;
    mic_start_pending = false;
    bflb_irq_restore(f);
    return r;
}
bool usb_mic_take_stop_request(void)
{
    uintptr_t f = bflb_irq_save();
    bool r = mic_stop_pending;
    mic_stop_pending = false;
    bflb_irq_restore(f);
    return r;
}

// ---- audio streaming interfaces: alt setting changes --------------------------
static void audio_stream_notify(uint8_t busid, uint8_t event, void *arg)
{
    (void)busid;
    if (event == USBD_EVENT_RESET) {
        spk_open = spk_armed = false;
        mic_open = mic_armed = false;
        return;
    }
    if (event != USBD_EVENT_SET_INTERFACE || arg == NULL) return;

    const struct usb_interface_descriptor *itf = arg;
    bool open = itf->bAlternateSetting != 0;

    if (itf->bInterfaceNumber == ITF_AUDIO_SPK) {
        spk_open = open;
        // Opening also latches a reconnect/reclaim request for the BT side.
        avdtp_set_usb_speaker_open(open);
        if (open && !spk_armed) spk_arm();
    } else if (itf->bInterfaceNumber == ITF_AUDIO_MIC) {
        mic_open = open;
        // Windows opens the stream as alt 1 -> 0 -> 1 within a few ms; only the
        // latest state counts (see pico2w/src/tinyusb/uac.c).
        if (open) { mic_stop_pending  = false; mic_start_pending = true; }
        else      { mic_start_pending = false; mic_stop_pending  = true; }
        if (open && !mic_armed) mic_arm();
    }
}

// ---- audio control interface: UAC2 class requests ------------------------------
#define UAC2_CUR    0x01
#define UAC2_RANGE  0x02
#define CS_SAM_FREQ     0x01
#define CS_CLOCK_VALID  0x02
#define FU_MUTE         0x01
#define FU_VOLUME       0x02

static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, (uint16_t)v); put16(p + 2, (uint16_t)(v >> 16)); }
static int16_t get16(const uint8_t *p)    { return (int16_t)(p[0] | (p[1] << 8)); }

static int clock_request(uint32_t rate, bool get, uint8_t cs, uint8_t req, uint8_t *d, uint32_t *len)
{
    if (cs == CS_CLOCK_VALID && get && req == UAC2_CUR) { d[0] = 1; *len = 1; return 0; }
    if (cs != CS_SAM_FREQ) return -1;
    if (!get) return req == UAC2_CUR ? 0 : -1;   // the only rate there is; accept
    if (req == UAC2_CUR)   { put32(d, rate); *len = 4; return 0; }
    if (req == UAC2_RANGE) { put16(d, 1); put32(d + 2, rate); put32(d + 6, rate); put32(d + 10, 0); *len = 14; return 0; }
    return -1;
}

static int range16(uint8_t *d, uint32_t *len, int16_t min, int16_t max, int16_t res)
{
    put16(d, 1); put16(d + 2, (uint16_t)min); put16(d + 4, (uint16_t)max); put16(d + 6, (uint16_t)res);
    *len = 8;
    return 0;
}

static int spk_fu_request(bool get, uint8_t cs, uint8_t ch, uint8_t req, uint8_t *d, uint32_t *len)
{
    if (ch != 0) return -1;                       // master only
    if (cs == FU_MUTE && req == UAC2_CUR) {
        if (get) { d[0] = spk_mute; *len = 1; }
        else     { spk_mute = d[0] ? 1 : 0; spk_volume_dirty = true; }
        return 0;
    }
    if (cs == FU_VOLUME) {
        if (get && req == UAC2_RANGE) return range16(d, len, SPK_VOL_MIN_DB * 256, 0, 256);
        if (req != UAC2_CUR) return -1;
        if (get) { put16(d, (uint16_t)spk_volume); *len = 2; }
        else     { spk_volume = get16(d); spk_volume_dirty = true; }
        return 0;
    }
    return -1;
}

static int mic_fu_request(bool get, uint8_t cs, uint8_t ch, uint8_t req, uint8_t *d, uint32_t *len)
{
    if (ch != 0) return -1;
    if (cs == FU_MUTE && req == UAC2_CUR) {
        if (get) { d[0] = mic_gain_get_mute() ? 1 : 0; *len = 1; }
        else     { mic_gain_set_mute(d[0] != 0); }
        return 0;
    }
    if (cs == FU_VOLUME) {
        if (get && req == UAC2_RANGE) return range16(d, len, 0, MIC_GAIN_DB_MAX * 256, 256);
        if (req != UAC2_CUR) return -1;
        if (get) { put16(d, (uint16_t)(mic_gain_get_db() * 256)); *len = 2; return 0; }
        int16_t v = get16(d);
        // 0x8000 is UAC2's "silence", not a level; it must not turn into 0 dB.
        if ((uint16_t)v == 0x8000) { mic_gain_set_mute(true); return 0; }
        if (v < 0) v = 0;
        int db = (v + 128) / 256;
        if (db > MIC_GAIN_DB_MAX) db = MIC_GAIN_DB_MAX;
        mic_gain_set_db((uint8_t)db);
        return 0;
    }
    return -1;
}

static int audio_control_request(uint8_t busid, struct usb_setup_packet *setup, uint8_t **data, uint32_t *len)
{
    (void)busid;
    bool    get    = (setup->bmRequestType & USB_REQUEST_DIR_MASK) != 0;
    uint8_t entity = HI_BYTE(setup->wIndex);
    uint8_t cs     = HI_BYTE(setup->wValue);
    uint8_t ch     = LO_BYTE(setup->wValue);
    uint8_t req    = setup->bRequest;
    uint8_t *d     = *data;

    switch (entity) {
        case ENT_SPK_CLOCK:        return clock_request(SPK_RATE, get, cs, req, d, len);
        case ENT_MIC_CLOCK:        return clock_request(MIC_RATE, get, cs, req, d, len);
        case ENT_SPK_FEATURE_UNIT: return spk_fu_request(get, cs, ch, req, d, len);
        case ENT_MIC_FEATURE_UNIT: return mic_fu_request(get, cs, ch, req, d, len);
        default:                   return -1;
    }
}

// ---- log port -------------------------------------------------------------------
// printf() ends in the SDK's bflb_console_write(); the linker wraps it (see
// CMakeLists.txt) so that every byte also lands in this ring, and the ring is
// drained to the CDC IN endpoint. The UART console keeps working.
//
// Nothing is sent before the host has opened the port (DTR): Windows accepts
// and throws away what arrives earlier, and the boot log is exactly that. Until
// then the ring keeps the newest LOG_RING_SIZE bytes.
#define LOG_RING_SIZE 4096   // power of two
static uint8_t           log_ring[LOG_RING_SIZE];
static volatile uint32_t log_head, log_tail;   // free-running; index = value & (size - 1)
static volatile bool     cdc_tx_busy;
static volatile bool     cdc_dtr;              // host has the port open
static volatile uint32_t cdc_tx_len;           // bytes of the packet in flight
static volatile uint8_t  cdc_stall_ticks;      // service calls with that packet unfinished
static uint32_t          cdc_restarts;

ssize_t __real_bflb_console_write(const void *data, size_t size);
static void cdc_flush(void);

ssize_t __wrap_bflb_console_write(const void *data, size_t size)
{
    if (data != NULL && size != 0) {
        const uint8_t *p = data;
        uintptr_t f = bflb_irq_save();
        for (size_t i = 0; i < size; i++) {
            log_ring[log_head++ & (LOG_RING_SIZE - 1)] = p[i];
        }
        // Nobody reading: keep the newest LOG_RING_SIZE bytes.
        if (log_head - log_tail > LOG_RING_SIZE) log_tail = log_head - LOG_RING_SIZE;
        bflb_irq_restore(f);
        // Start sending right away: the log must not depend on a task that
        // may never get to run. The IN-complete callback continues from there.
        cdc_flush();
    }
    return __real_bflb_console_write(data, size);
}

static void cdc_flush(void)
{
    uintptr_t f = bflb_irq_save();
    uint32_t n = 0;
    if (configured && cdc_dtr && !cdc_tx_busy) {
        n = log_head - log_tail;
        // One less than a full packet's multiple, so no zero-length packet is
        // needed to end the transfer.
        if (n > sizeof(cdc_tx_buf) - 1) n = sizeof(cdc_tx_buf) - 1;
        for (uint32_t i = 0; i < n; i++) cdc_tx_buf[i] = log_ring[log_tail++ & (LOG_RING_SIZE - 1)];
        if (n) { cdc_tx_busy = true; cdc_tx_len = n; cdc_stall_ticks = 0; }
    }
    bflb_irq_restore(f);
    if (n && usbd_ep_start_write(BUSID, EP_CDC_IN, cdc_tx_buf, n) != 0) {
        cdc_tx_busy = false;        // refused: the bytes are lost, the port is not
    }
}

static void cdc_in_cb(uint8_t busid, uint8_t ep, uint32_t nbytes)
{
    (void)busid; (void)ep; (void)nbytes;
    cdc_tx_busy = false;
    cdc_flush();
}

// The class driver calls this from the USB interrupt on SET_CONTROL_LINE_STATE.
void usbd_cdc_acm_set_dtr(uint8_t busid, uint8_t intf, bool dtr)
{
    (void)busid; (void)intf;
    cdc_dtr = dtr;
    if (dtr) cdc_flush();
}

// The SDK's trap handler prints the cause (mcause, mepc) and then either dumps
// the whole RAM to the UART, forever, or resets the chip - depending on the
// SDK configuration. Either way the host never gets to read why over USB. So
// both ends are wrapped (see CMakeLists.txt): after a crash the chip only
// serves USB, by polling, because interrupts are off in the trap handler.
// Unplug to restart.
extern void USBD_IRQHandler(uint8_t busid);
static void crash_hold(void)
{
    boot_crumb_trap();
    for (;;) USBD_IRQHandler(BUSID);
}
void __wrap_coredump_run(void)        { crash_hold(); }
void __wrap_bl_sys_reset_system(void) { crash_hold(); }

// Nothing is read from the host; keep the endpoint armed so it does not stall.
static void cdc_out_cb(uint8_t busid, uint8_t ep, uint32_t nbytes)
{
    (void)busid; (void)ep; (void)nbytes;
    usbd_ep_start_read(BUSID, EP_CDC_OUT, cdc_rx_buf, sizeof(cdc_rx_buf));
}

// ---- device events ----------------------------------------------------------------
static void usbd_event_handler(uint8_t busid, uint8_t event)
{
    (void)busid;
    static uint8_t marks;   // bring-up trail: the first few bus events only
    if (marks < 8) {
        if (event == USBD_EVENT_RESET)        { marks++; boot_crumb(0x51); }
        if (event == USBD_EVENT_CONFIGURED)   { marks++; boot_crumb(0x52); }
        if (event == USBD_EVENT_DISCONNECTED) { marks++; boot_crumb(0x53); }
    }
    switch (event) {
        case USBD_EVENT_RESET:
        case USBD_EVENT_DISCONNECTED:
            configured = false;
            cdc_tx_busy = false;
            cdc_dtr = false;
            if (spk_open) avdtp_set_usb_speaker_open(false);
            if (mic_open) { mic_start_pending = false; mic_stop_pending = true; }
            spk_open = spk_armed = false;
            mic_open = mic_armed = false;
            break;
        case USBD_EVENT_CONFIGURED:
            configured = true;
            cdc_tx_busy = false;
            usbd_ep_start_read(BUSID, EP_CDC_OUT, cdc_rx_buf, sizeof(cdc_rx_buf));
            break;
        default:
            break;
    }
}

// ---- housekeeping on the BTstack thread ---------------------------------------------
void usb_bl616_service(uint32_t now_ms)
{
    (void)now_ms;

    // Host stopped sending speaker data (three calls = 150 ms without a packet).
    if (spk_packet_seen) {
        spk_packet_seen = false;
        spk_idle_ticks = 0;
    } else if (spk_idle_ticks < 3 && ++spk_idle_ticks == 3) {
        set_usb_streaming(false);
    }

    // AirPods-side volume change: remember it, so that a host reading the
    // control gets the real value. Without an interrupt endpoint the host is
    // not notified (see the top of this file).
    if (*get_is_bt_sink_volume_changed_ptr()) {
        *get_is_bt_sink_volume_changed_ptr() = false;
        uint8_t level = get_bt_volume();
        if (level > 127) level = 127;
        spk_mute   = get_bt_mute() ? 1 : 0;
        spk_volume = (int16_t)(-(((int32_t)(127 - level) * 25600 + 63) / 127) / 2);
    }

    // Host-side volume or mute change -> AirPods. Same rules as the Pico build
    // (uac.c, audio_control_task): a mute request with an unchanged volume
    // toggles between "silent" and the stored volume.
    if (spk_volume_dirty) {
        spk_volume_dirty = false;
        int16_t vol = spk_volume;
        if (spk_mute == 1 && spk_volume_last == vol) {
            if (spk_mute_last == 1) {
                set_bt_volume(vol / 256);
                spk_mute_last = 0;
                spk_mute = 0;
            } else {
                spk_mute_last = 1;
                set_bt_volume(SPK_VOL_MIN_DB);
            }
        } else {
            set_bt_volume(vol / 256);
        }
        spk_volume_last = vol;
    }

    // A log packet that the host has not taken for a second while it has the
    // port open is stuck (seen on the board: the port stayed silent for a whole
    // session). Offer the same packet again instead of waiting forever.
    if (cdc_tx_busy && cdc_dtr && configured) {
        if (++cdc_stall_ticks >= 20) {
            cdc_stall_ticks = 0;
            cdc_restarts++;
            usbd_ep_start_write(BUSID, EP_CDC_IN, cdc_tx_buf, cdc_tx_len);
            printf("[USB] log port was stuck, packet offered again (%u)\n", (unsigned)cdc_restarts);
        }
    } else {
        cdc_stall_ticks = 0;
    }

    cdc_flush();
}

// ---- init ----------------------------------------------------------------------------
static struct usbd_interface itf_audio_control, itf_audio_spk, itf_audio_mic, itf_cdc, itf_cdc_data;

static struct usbd_endpoint ep_spk_out = { .ep_addr = EP_SPK_OUT, .ep_cb = spk_out_cb };
static struct usbd_endpoint ep_mic_in  = { .ep_addr = EP_MIC_IN,  .ep_cb = mic_in_cb };
static struct usbd_endpoint ep_cdc_in  = { .ep_addr = EP_CDC_IN,  .ep_cb = cdc_in_cb };
static struct usbd_endpoint ep_cdc_out = { .ep_addr = EP_CDC_OUT, .ep_cb = cdc_out_cb };

void usb_bl616_init(void)
{
    boot_crumb(0x05);
    uint8_t chipid[8] = { 0 };
    bflb_efuse_get_chipid(chipid);
    snprintf(serial_string, sizeof(serial_string), "%02X%02X%02X%02X%02X%02X%02X%02X",
             chipid[0], chipid[1], chipid[2], chipid[3], chipid[4], chipid[5], chipid[6], chipid[7]);

    usbd_desc_register(BUSID, &usbpods_descriptor);

    // Interfaces are numbered in the order they are added.
    itf_audio_control.class_interface_handler = audio_control_request;
    itf_audio_spk.notify_handler = audio_stream_notify;
    itf_audio_mic.notify_handler = audio_stream_notify;
    usbd_add_interface(BUSID, &itf_audio_control);
    usbd_add_interface(BUSID, &itf_audio_spk);
    usbd_add_interface(BUSID, &itf_audio_mic);
    usbd_add_interface(BUSID, usbd_cdc_acm_init_intf(BUSID, &itf_cdc));
    usbd_add_interface(BUSID, usbd_cdc_acm_init_intf(BUSID, &itf_cdc_data));

    usbd_add_endpoint(BUSID, &ep_spk_out);
    usbd_add_endpoint(BUSID, &ep_mic_in);
    usbd_add_endpoint(BUSID, &ep_cdc_in);
    usbd_add_endpoint(BUSID, &ep_cdc_out);

    usbd_initialize(BUSID, 0, usbd_event_handler);
    boot_crumb(0x06);
}

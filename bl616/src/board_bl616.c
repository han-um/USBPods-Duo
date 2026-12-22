// SPDX-License-Identifier: GPL-3.0-only
//
// Board services for the BL616 build: what common/usbpods_board.h declares
// (status LED, pairing-slot storage) plus the BTstack link-key store.
//
// Persistent data goes into the SDK key-value store on the PSM flash
// partition (LittleFS based, set up by the SDK before main).
//
// NOT YET RUN ON HARDWARE.

#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "FreeRTOS.h"
#include "timers.h"

#include "bflb_gpio.h"
#include "bflb_mtimer.h"
#include "lfs_kv.h"
#include "mic_gain.h"

#include "btstack_tlv.h"
#include "usbpods_board.h"
#include "board_bl616.h"

// ---- status LED ---------------------------------------------------------------
// One GPIO. Which pin depends on the dongle, so it is a build setting:
//   -DUSBPODS_LED_PIN=<gpio> [-DUSBPODS_LED_ACTIVE_LOW=1]
// Without it the patterns are tracked but nothing is driven.
#ifndef USBPODS_LED_PIN
#define USBPODS_LED_PIN (-1)
#endif
#ifndef USBPODS_LED_ACTIVE_LOW
#define USBPODS_LED_ACTIVE_LOW 0
#endif

typedef enum {
    LED_OFF, LED_PAIRING, LED_PLAYING_SBC, LED_PLAYING_LDAC, LED_PLAYING_AAC,
    LED_TRIPLE_BLINK, LED_DOUBLE_BLINK,
} led_mode_t;

static struct bflb_device_s *gpio;
static TimerHandle_t led_timer;
static volatile led_mode_t led_mode = LED_OFF;
static volatile led_mode_t led_base = LED_OFF;   // mode to return to after a blink burst
static uint32_t led_tick;                         // 100 ms steps since the mode changed

static void led_put(bool on)
{
#if USBPODS_LED_PIN >= 0
    if (on != (bool)USBPODS_LED_ACTIVE_LOW) bflb_gpio_set(gpio, USBPODS_LED_PIN);
    else                                    bflb_gpio_reset(gpio, USBPODS_LED_PIN);
#else
    (void)on;
#endif
}

// 100 ms tick. Patterns: pairing = fast blink, playing = solid (SBC/LDAC with
// a short dip so they can be told apart), n-blink = n flashes then back.
static void led_timer_cb(TimerHandle_t t)
{
    (void)t;
    uint32_t n = led_tick++;
    switch (led_mode) {
        case LED_OFF:          led_put(false); break;
        case LED_PAIRING:      led_put((n & 1) == 0); break;
        case LED_PLAYING_AAC:  led_put(true); break;
        case LED_PLAYING_SBC:  led_put((n % 20) != 0); break;
        case LED_PLAYING_LDAC: led_put((n % 10) != 0); break;
        case LED_TRIPLE_BLINK:
        case LED_DOUBLE_BLINK: {
            uint32_t flashes = (led_mode == LED_TRIPLE_BLINK) ? 3 : 2;
            if (n >= flashes * 4) { led_mode = led_base; led_tick = 0; break; }
            led_put((n % 4) < 2);
            break;
        }
    }
}

static void led_set(led_mode_t m)
{
    if (m != LED_TRIPLE_BLINK && m != LED_DOUBLE_BLINK) led_base = m;
    led_mode = m;
    led_tick = 0;
}

void set_led_mode_pairing(void)      { led_set(LED_PAIRING); }
void set_led_mode_playing_sbc(void)  { led_set(LED_PLAYING_SBC); }
void set_led_mode_playing_ldac(void) { led_set(LED_PLAYING_LDAC); }
void set_led_mode_playing_aac(void)  { led_set(LED_PLAYING_AAC); }
void set_led_mode_off(void)          { led_set(LED_OFF); }
void set_led_mode_triple_blink(void) { led_set(LED_TRIPLE_BLINK); }
void set_led_mode_double_blink(void) { led_set(LED_DOUBLE_BLINK); }
void stop_triple_blink(void)         { if (led_mode == LED_TRIPLE_BLINK) led_set(led_base); }
void stop_double_blink(void)         { if (led_mode == LED_DOUBLE_BLINK) led_set(led_base); }

// ---- pairing slots ------------------------------------------------------------

static bool kv_get(const char *key, void *buf, size_t len)
{
    size_t saved = 0;
    return lfs_kv_get_blob(key, buf, len, &saved) == len && saved == len;
}
static bool kv_set(const char *key, const void *buf, size_t len)
{
    return lfs_kv_set_blob(key, buf, len) == LFS_KV_OK;
}

uint8_t read_uint8_last_flash(void)
{
    uint8_t v = 0xff;                       // "never written", as erased flash on the Pico
    kv_get("up_slot", &v, 1);
    return v;
}
bool write_uint8_last_flash(uint8_t value)  { return kv_set("up_slot", &value, 1); }

uint8_t read_mic_gain_flash(void)
{
    uint8_t db = 0;
    kv_get("up_gain", &db, 1);
    return db > MIC_GAIN_DB_MAX ? 0 : db;
}
bool write_mic_gain_flash(uint8_t gain_db)  { return kv_set("up_gain", &gain_db, 1); }

static void read_mac(const char *key, uint8_t mac[MAC_LEN])
{
    if (!kv_get(key, mac, MAC_LEN)) memset(mac, 0xff, MAC_LEN);
}
void read_slot1_mac(uint8_t mac[MAC_LEN])        { read_mac("up_mac1", mac); }
bool write_slot1_mac(const uint8_t mac[MAC_LEN]) { return kv_set("up_mac1", mac, MAC_LEN); }
void read_slot2_mac(uint8_t mac[MAC_LEN])        { read_mac("up_mac2", mac); }
bool write_slot2_mac(const uint8_t mac[MAC_LEN]) { return kv_set("up_mac2", mac, MAC_LEN); }

// ---- BTstack TLV (link keys) ----------------------------------------------------

static void tlv_key(char key[16], uint32_t tag)
{
    snprintf(key, 16, "bt%08lx", (unsigned long)tag);
}
static int tlv_get(void *ctx, uint32_t tag, uint8_t *buffer, uint32_t buffer_size)
{
    (void)ctx;
    char key[16];
    size_t saved = 0;
    tlv_key(key, tag);
    // buffer == NULL / size 0: BTstack only asks for the stored length.
    size_t got = lfs_kv_get_blob(key, buffer, buffer ? buffer_size : 0, &saved);
    return (int)(buffer ? got : saved);
}
static int tlv_store(void *ctx, uint32_t tag, const uint8_t *data, uint32_t data_size)
{
    (void)ctx;
    char key[16];
    tlv_key(key, tag);
    return lfs_kv_set_blob(key, data, data_size) == LFS_KV_OK ? 0 : 1;
}
static void tlv_delete(void *ctx, uint32_t tag)
{
    (void)ctx;
    char key[16];
    tlv_key(key, tag);
    lfs_kv_del(key);
}

static const btstack_tlv_t tlv_impl = { tlv_get, tlv_store, tlv_delete };

const btstack_tlv_t *board_bl616_tlv(void) { return &tlv_impl; }

// ---- init -----------------------------------------------------------------------

void board_bl616_init(void)
{
    gpio = bflb_device_get_by_name("gpio");
#if USBPODS_LED_PIN >= 0
    bflb_gpio_init(gpio, USBPODS_LED_PIN, GPIO_OUTPUT | GPIO_PULLUP | GPIO_SMT_EN | GPIO_DRV_0);
#endif
    led_put(false);
    led_timer = xTimerCreate("led", pdMS_TO_TICKS(100), pdTRUE, NULL, led_timer_cb);
    if (led_timer) xTimerStart(led_timer, 0);
}

// BTstack's embedded time base (HAVE_EMBEDDED_TIME_MS).
uint32_t hal_time_ms(void)
{
    return (uint32_t)bflb_mtimer_get_time_ms();
}

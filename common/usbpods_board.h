// SPDX-License-Identifier: GPL-3.0-only
//
// Board services the common Bluetooth code calls. Declared here, implemented
// once per board (Pico 2 W: pico2w/src/pico_w_led.c).

#ifndef USBPODS_BOARD_H
#define USBPODS_BOARD_H

#include <stdint.h>
#include <stdbool.h>

#define MAC_LEN               6

// --- Status LED patterns ---
void set_led_mode_pairing(void);
void set_led_mode_playing_sbc(void);
void set_led_mode_playing_ldac(void);
void set_led_mode_playing_aac(void);
void set_led_mode_off(void);
void set_led_mode_triple_blink(void);
void set_led_mode_double_blink(void);
void stop_triple_blink(void);
void stop_double_blink(void);

// --- Persistent pairing-slot storage ---
// Active slot number (1 or 2; anything else = never written).
uint8_t read_uint8_last_flash(void);
bool    write_uint8_last_flash(uint8_t value);
// Bluetooth address remembered for each slot.
void read_slot1_mac(uint8_t mac[MAC_LEN]);
bool write_slot1_mac(const uint8_t mac[MAC_LEN]);
void read_slot2_mac(uint8_t mac[MAC_LEN]);
bool write_slot2_mac(const uint8_t mac[MAC_LEN]);

// --- Persistent mic boost (mic_gain.c) ---
// Stored boost in dB; 0 when nothing valid is stored.
uint8_t read_mic_gain_flash(void);
bool    write_mic_gain_flash(uint8_t gain_db);

#endif // USBPODS_BOARD_H

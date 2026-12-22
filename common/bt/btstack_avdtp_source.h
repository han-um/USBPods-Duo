//
// Created by Sean on 8/7/23.
//

#ifndef PICOW_USB_BT_AUDIO_SSP_COUNTER_H
#define PICOW_USB_BT_AUDIO_SSP_COUNTER_H

#include <stdint.h>
#include <stdbool.h>

// Slot queue constants
// NOTE (hires-mic): the pool was 24 slots = 96KB of static RAM. The AAC-ELD
// mic decoder needs ~260KB of heap and the encoder opens on top of that, so
// the pool is trimmed to 8 slots (32KB) to make room. ELD (the AirPods path)
// uses only 6 slots; SBC/AAC sinks get a shallower queue (8) which
// shortens their jitter buffer but keeps them functional.
#define AUDIO_SLOT_COUNT_SBC   8    // SBC: 128 samples/slot, 8*2.67ms = 21ms buffer
#define AUDIO_SLOT_COUNT_AAC   8    // AAC-LC: 1024 samples/slot, 8*21.3ms = 171ms buffer
#define AUDIO_SLOT_COUNT_ELD   6    // AAC-ELD: 480 samples/slot, 6*10ms = 60ms buffer
#define AUDIO_SLOT_COUNT_MAX   8    // pool size = max of all above
#define AUDIO_SLOT_MAX_SAMPLES 1024
#define AUDIO_SLOT_MAX_INT16   (AUDIO_SLOT_MAX_SAMPLES * 2)  // stereo

// Slot queue API (multicore-safe)
void audio_slot_queue_init(void);
void audio_slot_queue_configure(uint16_t samples_per_slot);
void audio_slot_push_samples(const int16_t *src, uint16_t stereo_pair_count);

bool check_is_streaming();

void set_bt_volume(int16_t);

uint8_t get_bt_volume();

bool get_bt_mute();

void set_usb_streaming(bool flag);

// USB speaker alt-setting != 0. Reclaim only fights another host for the
// AirPods while the USB host is actually using this device as its output.
// Safe to call from USB callbacks (sets flags only).
void avdtp_set_usb_speaker_open(bool open);

// True once after the USB host newly asked for the sink (speaker opened or
// PCM started). The main loop answers it with a2dp_source_reconnect().
bool avdtp_take_usb_reconnect_request(void);
// Suspend + restart the running stream (AirPods need it after a mic stop).
void avdtp_resync_stream(const char *why);

// Suspend (true) / allow (false) automatic A2DP reconnects.
void avdtp_reclaim_hold_set(bool hold);

// True while the USB host is actually sending PCM.
bool avdtp_usb_is_streaming(void);
// True while the USB host has the speaker open or is sending PCM.
bool avdtp_usb_wants_sink(void);


// AACP reported that another host owns the stream: stop sending and do not
// reclaim until the USB host asks for the sink again.
void avdtp_dual_connect_note_they_own(void);
// AACP: the AirPods reported owns 1->0. Gives up only if the stream is
// really gone (a fresh connect reports the previous owner).
void avdtp_dual_connect_note_owns_lost(void);

// Every received USB speaker packet (interleaved 16-bit samples). Detects
// silence -> audio so a give-up ends when the PC starts playing again.
void avdtp_usb_note_pcm(const int16_t *samples, uint16_t count);
// AACP reported that ownership came back to us (owns 0->1).
void avdtp_dual_connect_note_we_own(void);

// AACP ear report changed (0=in 1=out 2=case). Lets the A2DP side tell
// "AirPods closed the stream because they are not worn" from a steal.
void avdtp_note_ear_state(uint8_t a, uint8_t b);

// AACP audio-source report (0x0E): none = no host is playing right now.
void avdtp_note_audio_source(bool none);

bool * get_is_bt_sink_volume_changed_ptr();

int btstack_main(int argc, const char * argv[]);

void avdtp_disconnect_and_scan(void);

void gap_start_scanning(void);

bool get_a2dp_connected_flag();

void a2dp_source_reconnect();

void avdtp_source_establish_stream();

void set_next_capablity_and_start_stream();

void start_led_blink();

static int setup_aac_configuration();

static int setup_sbc_configuration();

bool get_allow_switch_slot();

void core1_aaceld_encoder_loop(void);

void increase_vol_by_key();

void decrease_vol_by_key();

#endif //PICOW_USB_BT_AUDIO_SSP_COUNTER_H

// SPDX-License-Identifier: GPL-3.0-only
//
// USBPods on BL616: start-up and task layout.
//
//   bt task   BTstack run loop. Everything in common/bt runs here. A 50 ms
//             BTstack timer picks up requests latched by other contexts
//             (USB callbacks), so no lock around BTstack is needed.
//   app task  one-off slow work that must not run inside a BTstack callback
//             (opening the mic decoder).
//   controller task, created by the SDK's Bluetooth library.
//
// USB (CherryUSB: UAC2 speaker + mic, CDC log) is in usb_bl616.c. It is started
// from the bt task once the controller works: see hci_state_handler().

#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>

#include "FreeRTOS.h"
#include "task.h"

#include "btstack_event.h"
#include "btstack_memory.h"
#include "btstack_run_loop.h"
#include "btstack_run_loop_freertos.h"
#include "btstack_tlv.h"
#include "classic/btstack_link_key_db_tlv.h"
#include "hci.h"
#include "hal_time_ms.h"

#include "btstack_avdtp_source.h"
#include "btstack_hci.h"
#include "btstack_aacp.h"
#include "aacp_mic_dec.h"
#include "mic_gain.h"
#include "usbpods_board.h"

#include "board_bl616.h"
#include "hci_transport_bl616.h"
#include "usb_bl616.h"
#include "boot_crumbs.h"

#define BT_TASK_STACK_WORDS    (8 * 1024 / sizeof(StackType_t) * 4)   // 32 KB: fdk-aac encodes on this stack
#define APP_TASK_STACK_WORDS   (4 * 1024 / sizeof(StackType_t) * 4)   // 16 KB: fdk-aac decoder open

static btstack_timer_source_t service_timer;

// USB is started when BTstack reports the controller as working, i.e. after
// its HCI reset: whatever the controller does while it comes up takes the USB
// PHY down with it (seen on the board: PHY power bit cleared a few seconds
// after a USB start made right after hci_init()).
static btstack_packet_callback_registration_t hci_state_registration;
static bool     usb_started;
static uint32_t usb_started_ms;

static void hci_state_handler(uint8_t packet_type, uint16_t channel, uint8_t *packet, uint16_t size)
{
    (void)channel; (void)size;
    if (packet_type != HCI_EVENT_PACKET) return;
    if (hci_event_packet_get_type(packet) != BTSTACK_EVENT_STATE) return;
    if (btstack_event_state_get_state(packet) != HCI_STATE_WORKING) return;
    boot_crumb(0x14);
    if (usb_started) return;
    usb_started = true;
    usb_bl616_init();
    usb_started_ms = hal_time_ms();
}

// Requests latched by USB callbacks, executed in the BTstack task. Same list
// as the Pico main loop.
static void service_handler(btstack_timer_source_t *ts)
{
    if (avdtp_take_usb_reconnect_request()) {
        if (!get_a2dp_connected_flag() || !check_is_streaming()) {
            a2dp_source_reconnect();
        }
    }
    if (usb_mic_take_start_request()) aacp_mic_start();
    if (usb_mic_take_stop_request())  aacp_mic_stop();

    uint32_t now_ms = hal_time_ms();
    static uint8_t alive;   // bring-up trail
    if (alive == 0)                         { alive = 1; boot_crumb(0x10); }
    else if (alive == 1 && now_ms >= 1000)  { alive = 2; boot_crumb(0x11); }
    else if (alive == 2 && now_ms >= 5000)  { alive = 3; boot_crumb(0x12); }
    static bool snap;       // bring-up trail: USB registers 5 s after its start
    if (usb_started && !snap && now_ms - usb_started_ms >= 5000) { snap = true; boot_crumb_regs(2); }
    usb_bl616_service(now_ms);
    // Store a changed mic boost, but not while audio runs (flash write).
    mic_gain_persist_task(now_ms, !aacp_mic_active() && !check_is_streaming());

    btstack_run_loop_set_timer(ts, 50);
    btstack_run_loop_add_timer(ts);
}

static void bt_task(void *arg)
{
    (void)arg;
    boot_crumb(0x0D);

    btstack_memory_init();
    btstack_run_loop_init(btstack_run_loop_freertos_get_instance());

    hci_init(hci_transport_bl616_instance(), NULL);
    boot_crumb(0x0E);

    const btstack_tlv_t *tlv = board_bl616_tlv();
    btstack_tlv_set_instance(tlv, NULL);
    hci_set_link_key_db(btstack_link_key_db_tlv_get_instance(tlv, NULL));

    audio_slot_queue_init();
    hci_state_registration.callback = &hci_state_handler;
    hci_add_event_handler(&hci_state_registration);
    btstack_main(0, NULL);
    boot_crumb(0x0F);

    btstack_run_loop_set_timer_handler(&service_timer, service_handler);
    btstack_run_loop_set_timer(&service_timer, 50);
    btstack_run_loop_add_timer(&service_timer);

    btstack_run_loop_execute();     // does not return
}

static void app_task(void *arg)
{
    (void)arg;
    // As on the Pico: open the mic decoder well after boot, outside BTstack.
    vTaskDelay(pdMS_TO_TICKS(8000));
    aacp_mic_dec_init();
    boot_crumb(0x13);
    vTaskDelete(NULL);
}

int main(void)
{
    boot_crumb(0x0B);
    printf("USBPods BL616\r\n");

    board_bl616_init();

    uint8_t slot = read_uint8_last_flash();
    printf("init slot is %d\r\n", slot);
    if (slot != 0x1 && slot != 0x2) {
        write_uint8_last_flash(0x1);
    }

    mic_gain_init();

    xTaskCreate(bt_task,  "bt",  BT_TASK_STACK_WORDS,  NULL, configMAX_PRIORITIES - 3, NULL);
    xTaskCreate(app_task, "app", APP_TASK_STACK_WORDS, NULL, 2, NULL);
    boot_crumb(0x0C);
    return 0;                        // main() runs in an SDK task; the scheduler is already up
}

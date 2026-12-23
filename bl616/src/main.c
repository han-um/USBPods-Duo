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
// USB (CherryUSB: UAC2 speaker + mic, CDC log) is not written yet - see
// usb_stub.c. NOT YET RUN ON HARDWARE.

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

#define BT_TASK_STACK_WORDS    (8 * 1024 / sizeof(StackType_t) * 4)   // 32 KB: fdk-aac encodes on this stack
#define APP_TASK_STACK_WORDS   (4 * 1024 / sizeof(StackType_t) * 4)   // 16 KB: fdk-aac decoder open

static btstack_timer_source_t service_timer;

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
    usb_bl616_service(now_ms);
    // Store a changed mic boost, but not while audio runs (flash write).
    mic_gain_persist_task(now_ms, !aacp_mic_active() && !check_is_streaming());

    btstack_run_loop_set_timer(ts, 50);
    btstack_run_loop_add_timer(ts);
}

static void bt_task(void *arg)
{
    (void)arg;

    btstack_memory_init();
    btstack_run_loop_init(btstack_run_loop_freertos_get_instance());

    hci_init(hci_transport_bl616_instance(), NULL);

    const btstack_tlv_t *tlv = board_bl616_tlv();
    btstack_tlv_set_instance(tlv, NULL);
    hci_set_link_key_db(btstack_link_key_db_tlv_get_instance(tlv, NULL));

    audio_slot_queue_init();
    btstack_main(0, NULL);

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
    vTaskDelete(NULL);
}

int main(void)
{
    printf("USBPods BL616\r\n");

    board_bl616_init();

    uint8_t slot = read_uint8_last_flash();
    printf("init slot is %d\r\n", slot);
    if (slot != 0x1 && slot != 0x2) {
        write_uint8_last_flash(0x1);
    }

    mic_gain_init();
    usb_bl616_init();

    xTaskCreate(bt_task,  "bt",  BT_TASK_STACK_WORDS,  NULL, configMAX_PRIORITIES - 3, NULL);
    xTaskCreate(app_task, "app", APP_TASK_STACK_WORDS, NULL, 2, NULL);
    return 0;                        // the SDK starts the scheduler
}

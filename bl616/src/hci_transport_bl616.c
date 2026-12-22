// SPDX-License-Identifier: GPL-3.0-only
//
// BTstack HCI transport for the BL616 on-chip Bluetooth controller.
//
// The controller is a prebuilt library that runs in its own FreeRTOS task and
// is not reached over UART/USB: packets go in through bt_onchiphci_send() and
// come back through a callback, both in a decoded form (opcode + parameters,
// handle + payload) rather than as HCI byte streams. This file converts in
// both directions.
//
// Structure follows the SDK's own host glue
// (components/wireless/bluetooth/blestack/src/bl_hci_wrapper/bl_hci_wrapper.c).
//
// NOT YET RUN ON HARDWARE. Assumptions that still need a board to confirm:
//   - the receive callback runs in the controller task, not in an interrupt
//     (the SDK glue allocates memory and blocks there, so it should);
//   - bt_onchiphci_send() copies the payload before it returns (the SDK glue
//     releases its buffer right after the call).

#define BTSTACK_FILE__ "hci_transport_bl616.c"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"

#include "btstack_config.h"
#include "btstack_debug.h"
#include "btstack_run_loop.h"
#include "btstack_run_loop_freertos.h"
#include "btstack_util.h"
#include "hci.h"
#include "hci_transport.h"

#include "btble_lib_api.h"
#include "hci_onchip.h"

#include "hci_transport_bl616.h"

// One received packet, already in HCI wire format (without the H4 type byte).
#define RX_BUF_COUNT   8
#define RX_BUF_SIZE    (1024 + 4 + 4)    // 3-DH5 payload 1021 + ACL header, rounded up

typedef struct {
    uint8_t  type;                       // HCI_EVENT_PACKET / HCI_ACL_DATA_PACKET
    uint16_t len;
    uint8_t  data[RX_BUF_SIZE];
} rx_buf_t;

static rx_buf_t       rx_bufs[RX_BUF_COUNT];
static QueueHandle_t  rx_free;           // rx_buf_t* not in use
static QueueHandle_t  rx_ready;          // rx_buf_t* waiting for the BTstack task
static volatile uint32_t rx_dropped;

static void (*packet_handler)(uint8_t packet_type, uint8_t *packet, uint16_t size);
static btstack_data_source_t data_source;
static volatile bool sent_event_pending;

// ---- controller -> host -----------------------------------------------------

// Called by the controller for every event / ACL packet.
static void onchip_rx(uint8_t pkt_type, uint16_t src_id, uint8_t *param, uint8_t param_len)
{
    rx_buf_t *b = NULL;
    if (xQueueReceive(rx_free, &b, 0) != pdTRUE) {
        rx_dropped++;
        return;
    }

    uint8_t *p = b->data;
    b->type = HCI_EVENT_PACKET;

    switch (pkt_type) {
        case BT_HCI_CMD_CMP_EVT:                 // src_id = opcode
            *p++ = HCI_EVENT_COMMAND_COMPLETE;
            *p++ = (uint8_t)(3 + param_len);
            *p++ = 1;                            // Num_HCI_Command_Packets
            little_endian_store_16(p, 0, src_id);
            p += 2;
            memcpy(p, param, param_len);
            p += param_len;
            break;
        case BT_HCI_CMD_STAT_EVT:                // src_id = opcode, param[0] = status
            *p++ = HCI_EVENT_COMMAND_STATUS;
            *p++ = 4;
            *p++ = param[0];
            *p++ = 1;
            little_endian_store_16(p, 0, src_id);
            p += 2;
            break;
        case BT_HCI_LE_EVT:
            *p++ = HCI_EVENT_LE_META;
            *p++ = param_len;
            memcpy(p, param, param_len);
            p += param_len;
            break;
        case BT_HCI_EVT:                         // src_id = event code
            *p++ = (uint8_t)src_id;
            *p++ = param_len;
            memcpy(p, param, param_len);
            p += param_len;
            break;
        case BT_HCI_ACL_DATA:                    // param = controller descriptor
            b->type = HCI_ACL_DATA_PACKET;
            p += bt_onchiphci_handle_rx_acl(param, p);
            break;
        default:                                 // SCO / vendor debug: not used
            xQueueSend(rx_free, &b, 0);
            return;
    }

    b->len = (uint16_t)(p - b->data);
    xQueueSend(rx_ready, &b, 0);
    btstack_run_loop_freertos_trigger();
}

// BTstack task: hand queued packets to the stack.
static void transport_process(btstack_data_source_t *ds, btstack_data_source_callback_type_t type)
{
    (void)ds;
    if (type != DATA_SOURCE_CALLBACK_POLL) return;

    if (sent_event_pending) {
        sent_event_pending = false;
        static const uint8_t event[] = { HCI_EVENT_TRANSPORT_PACKET_SENT, 0 };
        packet_handler(HCI_EVENT_PACKET, (uint8_t *)event, sizeof(event));
    }

    rx_buf_t *b;
    while (xQueueReceive(rx_ready, &b, 0) == pdTRUE) {
        packet_handler(b->type, b->data, b->len);
        xQueueSend(rx_free, &b, 0);
    }
}

// ---- host -> controller -----------------------------------------------------

static int transport_send_packet(uint8_t packet_type, uint8_t *packet, int size)
{
    hci_pkt_struct pkt;
    uint8_t  type;
    uint16_t dest_id = 0;

    switch (packet_type) {
        case HCI_COMMAND_DATA_PACKET:
            if (size < 3) return -1;
            type = BT_HCI_CMD;
            pkt.p.hci_cmd.opcode    = little_endian_read_16(packet, 0);
            pkt.p.hci_cmd.param_len = packet[2];
            pkt.p.hci_cmd.params    = packet + 3;
            break;
        case HCI_ACL_DATA_PACKET: {
            if (size < 4) return -1;
            uint16_t handle_flags = little_endian_read_16(packet, 0);
            type    = BT_HCI_ACL_DATA;
            dest_id = handle_flags & 0x0fff;
            pkt.p.acl_data.conhdl     = dest_id;
            pkt.p.acl_data.pb_bc_flag = (uint8_t)(handle_flags >> 12);
            pkt.p.acl_data.len        = little_endian_read_16(packet, 2);
            pkt.p.acl_data.buffer     = packet + 4;
            break;
        }
        default:
            return -1;
    }

    int8_t err = bt_onchiphci_send(type, dest_id, &pkt);

    // Tell the stack its outgoing buffer is free again - from the run loop,
    // not from inside this call.
    sent_event_pending = true;
    btstack_run_loop_freertos_trigger();
    return err;
}

static int transport_can_send_packet_now(uint8_t packet_type)
{
    (void)packet_type;
    return !sent_event_pending;
}

// ---- lifecycle --------------------------------------------------------------

static void transport_init(const void *config)
{
    (void)config;

    rx_free  = xQueueCreate(RX_BUF_COUNT, sizeof(rx_buf_t *));
    rx_ready = xQueueCreate(RX_BUF_COUNT, sizeof(rx_buf_t *));
    for (int i = 0; i < RX_BUF_COUNT; i++) {
        rx_buf_t *b = &rx_bufs[i];
        xQueueSend(rx_free, &b, 0);
    }

    btble_controller_init(configMAX_PRIORITIES - 1);
    bt_onchiphci_interface_init(onchip_rx);

    btstack_run_loop_set_data_source_handler(&data_source, &transport_process);
    btstack_run_loop_enable_data_source_callbacks(&data_source, DATA_SOURCE_CALLBACK_POLL);
    btstack_run_loop_add_data_source(&data_source);
}

static int transport_open(void)  { return 0; }
static int transport_close(void) { return 0; }

static void transport_register_packet_handler(void (*handler)(uint8_t packet_type, uint8_t *packet, uint16_t size))
{
    packet_handler = handler;
}

static const hci_transport_t transport = {
    "BL616-onchip",
    &transport_init,
    &transport_open,
    &transport_close,
    &transport_register_packet_handler,
    &transport_can_send_packet_now,
    &transport_send_packet,
    NULL,   // set baud rate
    NULL,   // reset link
    NULL,   // set SCO config
};

const hci_transport_t *hci_transport_bl616_instance(void)
{
    return &transport;
}

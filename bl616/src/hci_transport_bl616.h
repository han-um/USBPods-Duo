// SPDX-License-Identifier: GPL-3.0-only
#ifndef HCI_TRANSPORT_BL616_H
#define HCI_TRANSPORT_BL616_H

#include "hci_transport.h"

// BTstack HCI transport on top of the BL616 on-chip controller interface.
const hci_transport_t *hci_transport_bl616_instance(void);

#endif

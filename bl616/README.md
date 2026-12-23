# USBPods Duo — BL616 build

Second build of the firmware, for Bouffalo Lab BL616 / BL618. It shares
`../common` (Bluetooth, AACP, codecs glue) and `../3rd-party` with the Pico 2 W
build in `../pico2w`.

**Status: runs on a board** (QFN40 BL616, 4 MB flash, no PSRAM): enumerates,
connects to AirPods, AAC-ELD playback and the hi-res mic work. No button yet,
so pairing cannot be cleared and the slot cannot be changed on the device.

| Part | File | State |
|---|---|---|
| Port layer (queue, time, heap) | `usbpods_port.h` | works on the board |
| BTstack ↔ on-chip controller | `src/hci_transport_bl616.c` | works on the board |
| LED, pairing slots, link keys | `src/board_bl616.c` | slots and keys work; LED untested (pin not known) |
| Start-up, tasks | `src/main.c` | works on the board |
| USB audio + log port (CherryUSB) | `src/usb_bl616.c` | works on the board |
| Button | — | not started |

## Build

Needs [bouffalo_sdk](https://github.com/bouffalolab/bouffalo_sdk) (built
against v2.3.41), its GCC 14.3 RISC-V toolchain, and BTstack v1.6.2 (the copy
inside pico-sdk 2.1.1 works).

```bash
export BL_SDK_BASE=/path/to/bouffalo_sdk
export BTSTACK_ROOT=/path/to/btstack
export PATH=/path/to/toolchain/bin:$BL_SDK_BASE/tools/make:$BL_SDK_BASE/tools/ninja:$PATH
cd bl616
make ninja CHIP=bl616 BOARD=bl616dk
```

Output: `build/build_out/usbpods_bl616.bin`.

## USB

A UAC2 headset (48 kHz stereo speaker, 64 kHz mono mic with the 0..+36 dB
boost) and a CDC-ACM port carrying the log, as on the Pico. The audio control
descriptors are byte-for-byte the Pico build's (checked by dumping both
firmware images). Differences, all forced by the chip:

- **BL616's USB device controller has four endpoints besides EP0.** They are
  used for speaker OUT, mic IN, log IN and log OUT. There is no audio interrupt
  endpoint, so the host is not told when the volume is changed on the AirPods,
  and no HID interface (on the Pico it is present but sends nothing).
- High speed instead of full speed; the isochronous endpoints still carry one
  packet per millisecond.
- USB product ID `0x4300`, product string `USBPods BL616`.
- **USB is started only when BTstack reports the controller as working.** The
  controller switches the USB PHY off while it comes up (seen in the PHY
  registers: on right after a USB start made after `btble_controller_init()`,
  off again a few seconds later), and a USB started before that never gets a
  bus reset. The device therefore appears on the host about a second later
  than the Pico does.
- The log is held in a 4 KB ring until the host opens the port (DTR), so the
  boot log is not lost.
- After a trap the firmware does not reset: it keeps serving USB so the cause
  can be read on the log port. Unplug to restart.
- `printf` reaches the log port through a linker wrap of the SDK's
  `bflb_console_write`; the UART console keeps working. Output written through
  newlib's own `write()` path is not captured.

## Memory (bl616dk configuration)

| | Size |
|---|---|
| Firmware image | 1.23 MB of the 2 MB firmware partition |
| Static RAM | 130 KB (USB 7 KB: 4 KB log ring, buffers, CherryUSB state; HCI event buffers 9 KB) |
| Heap, main RAM | 296 KB |
| Heap, second region (single allocations up to 32 KB) | 32 KB |

Measured on the Pico 2 W (heap log, 2026-12-23): the encoder holds 63 KB and
the mic decoder 183 KB, 246 KB together. Against the 328 KB above that leaves
about 82 KB for FreeRTOS task stacks (48 KB as set in `src/main.c`) and the
Bluetooth controller's own allocations. Measured on the board (heap log, 2026-12-23):
264 KB free once Bluetooth is up, the encoder takes 64 KB and the mic decoder
187 KB, which left 12.5 KB at the lowest point, while the task that opens the
decoder still held its 16 KB stack. Playback and the mic both ran in that
state. The 32 HCI event buffers in `src/hci_transport_bl616.c` are 9 KB of the
static RAM and larger than most events need.

Stack: the largest single frame on the mic decode path is about 5 KB (compiler
stack-usage output) now that the 35 KB coupling-channel scratch is out of
`CAacDecoder_DecodeFrame()`. The 32 KB `bt_task` stack is a guess until the
real call depth is measured on a board.

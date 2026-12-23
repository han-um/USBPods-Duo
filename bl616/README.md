# USBPods — BL616 build (work in progress)

Second build of the firmware, for Bouffalo Lab BL616 / BL618. It shares
`../common` (Bluetooth, AACP, codecs glue) and `../3rd-party` with the Pico 2 W
build in `../pico2w`.

**Status: builds and links; never run on hardware.**

| Part | File | State |
|---|---|---|
| Port layer (queue, time, heap) | `usbpods_port.h` | written, untested |
| BTstack ↔ on-chip controller | `src/hci_transport_bl616.c` | written, untested |
| LED, pairing slots, link keys | `src/board_bl616.c` | written, untested |
| Start-up, tasks | `src/main.c` | written, untested |
| USB audio + log port (CherryUSB) | `src/usb_bl616.c` | written, untested |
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
- `printf` reaches the log port through a linker wrap of the SDK's
  `bflb_console_write`; the UART console keeps working. Output written through
  newlib's own `write()` path is not captured.

## Memory (bl616dk configuration)

| | Size |
|---|---|
| Firmware image | 1.23 MB of the 2 MB firmware partition |
| Static RAM | 121 KB (USB added 7 KB: 4 KB log ring, buffers, CherryUSB state) |
| Heap, main RAM | 296 KB |
| Heap, second region (single allocations up to 32 KB) | 32 KB |

Measured on the Pico 2 W (heap log, 2026-12-23): the encoder holds 63 KB and
the mic decoder 183 KB, 246 KB together. Against the 328 KB above that leaves
about 82 KB for FreeRTOS task stacks (48 KB as set in `src/main.c`) and the
Bluetooth controller's own allocations. Whether that is enough is not
known until it runs on a board. The chip on the target board (QFN40 BL616) most
likely has no PSRAM.

Stack: the largest single frame on the mic decode path is about 5 KB (compiler
stack-usage output) now that the 35 KB coupling-channel scratch is out of
`CAacDecoder_DecodeFrame()`. The 32 KB `bt_task` stack is a guess until the
real call depth is measured on a board.

# USBPods — BL616 build (work in progress)

Second build of the firmware, for Bouffalo Lab BL616 / BL618. It shares
`../common` (Bluetooth, AACP, codecs glue) and `../3rd-party` with the Pico 2 W
build in `../pico2w`.

**Status: builds and links; never run on hardware; USB is not written.**

| Part | File | State |
|---|---|---|
| Port layer (queue, time, heap) | `usbpods_port.h` | written, untested |
| BTstack ↔ on-chip controller | `src/hci_transport_bl616.c` | written, untested |
| LED, pairing slots, link keys | `src/board_bl616.c` | written, untested |
| Start-up, tasks | `src/main.c` | written, untested |
| USB audio / CDC (CherryUSB) | `src/usb_stub.c` | **placeholder** |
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

## Memory (bl616dk configuration, USB not yet included)

| | Size |
|---|---|
| Firmware image | 1.23 MB of the 2 MB firmware partition |
| Static RAM | 114 KB |
| Heap, main RAM | 303 KB |
| Heap, second region (single allocations up to 32 KB) | 32 KB |

Measured on the Pico 2 W (heap log, 2026-12-23): the encoder holds 63 KB and
the mic decoder 183 KB, 246 KB together. Against the 335 KB above that leaves
about 89 KB for FreeRTOS task stacks (48 KB as set in `src/main.c`), the
Bluetooth controller's own allocations and USB. Whether that is enough is not
known until it runs on a board. The chip on the target board (QFN40 BL616) most
likely has no PSRAM.

Stack: the largest single frame on the mic decode path is about 5 KB (compiler
stack-usage output) now that the 35 KB coupling-channel scratch is out of
`CAacDecoder_DecodeFrame()`. The 32 KB `bt_task` stack is a guess until the
real call depth is measured on a board.

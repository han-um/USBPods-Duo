# USBPods Duo — AirPods playback and hi-res microphone on a PC or phone, at the same time

![USBPods Duo: a PC or phone connected over USB to a small board that talks Bluetooth to AirPods, playback out and microphone back at the same time](docs/banner.svg)

**English** | [한국어](README.ko.md)

A fork of [USBPods-Pico2W](https://github.com/wasdwasd0105/USBPods-Pico2W). A small board talks Bluetooth to the AirPods and shows up on the PC or phone it is plugged into as a plain USB headset. Below, the side the board is plugged into is called the **host**. No drivers needed.

- **Playback**: 48 kHz stereo, sent to the AirPods as AAC-ELD (upstream's work).
- **Microphone**: 64 kHz mono, the AirPods' hi-res mic stream decoded on the board (added by this fork).
- Both run **at the same time**. Playback quality does not drop when the mic is on.
- **No pairing with each host.** The AirPods are paired once, with the board. Plug the board into a USB port (USB-C on the BL616 board) and that host has them as speaker and microphone right away.

> **The BL616 is the main target.** It is the board in daily use now, and development will centre on it from here on, because it has a USB-C connector and is smaller. The Pico 2 W build is built from the same shared code.

## User guide

### Why

Using the AirPods mic over a PC's own Bluetooth switches the link to the hands-free profile (HFP), and both playback and mic fall to telephone quality. iOS keeps playback running and fetches the mic audio over a proprietary Apple channel (AACP). This project implements that on the board, so **the host can use the mic with no loss of audio quality.**

### Supported boards

| Board | Folder | State |
|---|---|---|
| Bouffalo Lab BL616 | [`bl616/`](bl616/) | **Main target.** Playback and mic work. The firmware does not use the board's button or LED yet. |
| Raspberry Pi Pico 2 W | [`pico2w/`](pico2w/) | The original build. Everything works, buttons and LED included. |

The original Pico W (RP2040) does not have enough RAM.

### Installation

Firmware files for each board are on this repository's releases page.

**Pico 2 W**

1. Download the `.uf2` file.
2. Hold BOOTSEL while plugging the Pico into USB. It appears as a storage drive.
3. Copy the file onto the drive. The Pico reboots by itself.

**BL616**

1. Download the `.bin` file for the BL616.
2. Get Bouffalo Lab's flash tool `BLFlashCommand`. It is in the `tools/bflb_tools/bouffalo_flash_cube` folder of [bouffalo_sdk](https://github.com/bouffalolab/bouffalo_sdk).
3. Hold the BOOT button while plugging the board into USB. A serial port appears.
4. Write the file through that port. Use your own port and file name.

   ```sh
   BLFlashCommand --interface=uart --baudrate=2000000 --chipname=bl616 --port=COM6 write_flash_files 0x0 usbpods_duo_bl616.bin
   ```

5. Unplug the board and plug it in again without pressing BOOT.

### Usage

On the host the Pico 2 W appears as the audio device `TinyUSB BT`, the BL616 as `USBPods BL616`.

| To do this | Do this |
|---|---|
| Pair (Pico 2 W) | Long-press BOOTSEL and release, then put the AirPods case into pairing mode. |
| Pair (BL616) | Put the AirPods case into pairing mode. With no stored device the board finds it by itself. |
| Play | Select it as the output device. |
| Use the mic | Select it as the recording device. It starts when a program opens it and stops when it closes it. |
| Mic level | The recording volume slider adds 0 to +36 dB of gain. The value is stored on the board. |
| Reconnect | Automatic. When the link drops, the board connects again. |

- A short playback dropout when the mic stops is normal.
- Near the top of the mic level range, loud sounds distort.
- The BL616 firmware does not use the button yet, so for now there is no way to clear a stored pairing on the board.
- Buttons and LED on the Pico 2 W work as in [upstream](https://github.com/wasdwasd0105/USBPods-Pico2W#usage).

#### Using it next to another device

The AirPods can stay connected to the board (the host) and to another device such as an iPhone or iPad at the same time. Sound comes from one of them at a time.

A host that is a PC often produces sound all the time, a running game for one. So the board does not hold on to the AirPods just because the host is producing sound: **it gives way to the other device and comes back when that one is done.**

| Situation | Result |
|---|---|
| The other device starts playing while you listen to the host | The audio moves to that device, even if the host keeps producing sound. |
| The other device stops playing | After about 20 seconds the host's audio is back, provided the host is producing sound. |
| The host starts playing while the other device has the audio | The audio moves to the host at once. |

For example: with a game running, watching a video on an iPhone gives you the iPhone's sound, and shortly after you stop the video the game's sound returns.

## Developer guide

### Repository layout

```
common/      board-independent code: Bluetooth (A2DP, AVRCP, AACP), mic decoder, mic gain
3rd-party/   codecs (fdk-aac and others)
pico2w/      Pico 2 W build: CMake project, USB (TinyUSB), board code, SDK patch
bl616/       BL616 build: Makefile/CMake project, USB (CherryUSB), board code
docs/        what changed from upstream
```

Both boards share `common/` and `3rd-party/`. What differs per board (queue, time, heap statistics) is provided under the same names by `usbpods_port.h` in each board folder.

### Building from source

Both builds use BTstack v1.6.2. The copy inside pico-sdk 2.1.1 also serves the BL616 build.

#### Pico 2 W

Needs [pico-sdk](https://github.com/raspberrypi/pico-sdk) **2.1.1** (with submodules), CMake, Ninja, an `arm-none-eabi` GCC, and picotool.

**Patch the SDK's TinyUSB first.** The firmware builds without the patch, and then halts a few seconds after playback starts ([USBPods issue #29](https://github.com/wasdwasd0105/USBPods-Pico2W/issues/29)).

```sh
git -C "$PICO_SDK_PATH/lib/tinyusb" apply /path/to/this/repo/pico2w/patches/tinyusb-0.18-rp2350-panic-fix.patch
```

Build:

```sh
export PICO_SDK_PATH=/path/to/pico-sdk
cmake -S pico2w -B build -G Ninja -DCMAKE_POLICY_VERSION_MINIMUM=3.5
cmake --build build
```

Output: `build/PicoW_USB_BT_Audio.uf2`. `CMAKE_POLICY_VERSION_MINIMUM` is needed with CMake 4.x.

#### BL616

Needs [bouffalo_sdk](https://github.com/bouffalolab/bouffalo_sdk) (built against v2.3.41), its RISC-V GCC toolchain, and BTstack v1.6.2.

```sh
export BL_SDK_BASE=/path/to/bouffalo_sdk
export BTSTACK_ROOT=/path/to/btstack     # e.g. $PICO_SDK_PATH/lib/btstack
export PATH=/path/to/toolchain/bin:$BL_SDK_BASE/tools/make:$BL_SDK_BASE/tools/ninja:$PATH
cd bl616
make ninja CHIP=bl616 BOARD=bl616dk
```

Output: `bl616/build/build_out/usbpods_bl616.bin`. Where there is no `python3` command (Windows, for one), add `PYTHON=python` to the `make` line.

Flashing: hold the BOOT button while plugging the board into USB; a serial port appears. Flash through it:

```sh
make flash CHIP=bl616 COMX=COM6     # use your port name
```

The single-file image for a release (boot loader, partition table and firmware in one) is made with `make whole CHIP=bl616`; it ends up in `bl616/build/whole_flash_data.bin`.

Afterwards plug the board in again without BOOT to run the firmware. Memory figures, the USB differences and other details are in [bl616/README.md](bl616/README.md).

### Troubleshooting

- **Mic level is 0 right after changing the firmware**: Windows sometimes remembers the old state. Unplug and replug the board.
- **Coming from v1.1.0 or earlier, the board shows up as a new audio device** (Pico 2 W): the USB product ID changed. Select it as the default device again.
- **If you flashed over stock USBPods firmware**, pair again once.
- **Attach a log when reporting a problem.** A serial port appears next to the audio device. Open it with any terminal program (115200) to get the boot log and live status lines (`[AACP]`, `[MIC]`, `[DEC]`). Nothing is sent before the port is opened.

### Scope and limits

- **Earbuds**: tested with AirPods Pro 3 only. Other recent AirPods may work; none were tried.
- **Host**: confirmed working with a Windows 11 PC and an Android phone (Galaxy Fold 4). It is a standard USB audio device, so other hosts should work; none were tried.
- **Codecs**: only the AirPods path (AAC-ELD) is tested. LDAC is removed; the plain AAC/SBC code is still there but untested.
- **BL616**: run on a single QFN40 BL616 board with 4 MB flash. The chip has too few USB endpoints for the HID interface, and a volume change made on the AirPods is not reported to the host.

### About this fork

An experiment. Most of the code was written by **Claude Code** (Anthropic's AI coding agent); I set the direction and tested on real hardware. Verification is repeated on-device testing and daily use, nothing more formal.

- Not submitted upstream as a PR. If any part is useful, take it.
- **Report issues here, not upstream.** It is a hobby project; I may not be able to fix what you find.
- What was changed from upstream, and why, is in [docs/changes-from-upstream.md](docs/changes-from-upstream.md).

### Acknowledgments

This fork is an experiment in joining existing projects together. Nearly all of the hard work happened elsewhere.

- **[librepods](https://github.com/librepods-org/librepods)**: where the microphone comes from. The proprietary Apple protocol the AirPods speak (AACP) has no public documentation; the librepods community worked it out over a long time by reverse engineering. On top of that, LuanAdemi implemented the hi-res microphone on Linux in [PR #655](https://github.com/librepods-org/librepods/pull/655), and this fork ports that to a board: the AACP byte sequences, the 0x58 stream layout and the decoder configuration are direct translations of that PR. The cure for playback on one bud only after the mic stops also comes from librepods. Without this community's work the project could not have been started. Thank you to all of it.
- **[USBPods-Pico2W](https://github.com/wasdwasd0105/USBPods-Pico2W)** by wasdwasd0105: the whole foundation. USB audio, BTstack integration and AAC-ELD playback to AirPods already worked before this fork added a single line, and the mic path follows its architecture throughout. The TinyUSB patch the Pico build needs was also found and fixed by the upstream author.
- **[usbpods-max](https://github.com/giiyms/usbpods-max)** by giiyms: an excellent fork of this fork. Automatic reconnect and mic boost come from there, and they are what makes the device comfortable in daily use.

### License

Distributed as a whole under the **GNU GPL v3.0** ([LICENSE](LICENSE)), because the microphone implementation derives from librepods (GPL-3.0).

- Code inherited from upstream USBPods-Pico2W stays under the **Apache License 2.0** ([LICENSE.Apache-2.0](LICENSE.Apache-2.0)).
- Third-party components keep their own licenses: [FDK AAC](https://github.com/mstorsjo/fdk-aac) (Fraunhofer FDK AAC license, `3rd-party/fdk-aac/NOTICE`), TinyUSB (MIT), BTstack (BlueKitchen license), CherryUSB (Apache-2.0). The LDAC sources in `3rd-party/ldacBT` (Apache-2.0) are kept for reference and are not compiled in.

# USBPods Duo — PC와 스마트폰에서 AirPods 재생과 고음질 마이크를 동시에

![USBPods Duo: PC나 스마트폰에 USB로 연결된 작은 보드가 AirPods와 블루투스로 통신하며, 재생과 마이크가 동시에 오갑니다](docs/banner.svg)

[English](README.md) | **한국어**

[USBPods-Pico2W](https://github.com/wasdwasd0105/USBPods-Pico2W)의 포크입니다. 작은 보드 하나가 AirPods와 블루투스로 통신하고, 보드를 꽂은 PC나 스마트폰에는 평범한 USB 헤드셋으로 보입니다. 아래에서는 보드를 꽂는 쪽을 **호스트**라고 부릅니다. 드라이버는 필요 없습니다.

- **재생**: 48 kHz 스테레오. AAC-ELD로 AirPods에 보냅니다(업스트림의 기능).
- **마이크**: 64 kHz 모노. AirPods의 고음질 마이크 스트림을 보드에서 디코딩합니다(이 포크가 추가).
- 둘이 **동시에** 동작합니다. 마이크를 켜도 재생 음질이 떨어지지 않습니다.
- **호스트마다 페어링할 필요가 없습니다.** AirPods는 보드와 한 번만 페어링하면 됩니다. 보드를 USB 포트에 꽂기만 하면(BL616 보드는 USB-C) 그 호스트에서 바로 스피커와 마이크로 쓸 수 있습니다.

> **주 개발 대상은 BL616입니다.** 지금은 BL616 보드를 주로 쓰고 있고, 앞으로의 개발도 BL616을 중심으로 합니다. USB-C 단자를 쓰고 보드가 더 작기 때문입니다. Pico 2 W 빌드는 같은 공용 코드로 함께 빌드됩니다.

## 사용 안내

### 왜 필요한가

PC의 자체 블루투스로 AirPods 마이크를 쓰면 연결이 통화용 프로파일(HFP)로 바뀌면서 재생과 마이크가 모두 전화 수준 음질로 떨어집니다. iOS는 재생을 그대로 둔 채 Apple 전용 채널(AACP)로 마이크 소리를 받아 옵니다. 이 프로젝트는 그 방식을 보드에 구현해서, **호스트가 음질 저하 없이 마이크를 쓸 수 있도록 합니다.**

### 지원 보드

| 보드 | 폴더 | 상태 |
|---|---|---|
| Bouffalo Lab BL616 | [`bl616/`](bl616/) | **주 개발 대상.** 재생과 마이크가 동작합니다. 펌웨어가 보드의 버튼과 LED는 아직 쓰지 않습니다. |
| Raspberry Pi Pico 2 W | [`pico2w/`](pico2w/) | 처음 만든 빌드입니다. 버튼과 LED까지 모두 동작합니다. |

원조 Pico W(RP2040)는 RAM이 모자라서 쓸 수 없습니다.

### 설치

펌웨어 파일은 이 저장소의 릴리스 페이지에 보드별로 올라와 있습니다.

**Pico 2 W**

1. `.uf2` 파일을 받습니다.
2. BOOTSEL 버튼을 누른 채로 Pico를 USB에 꽂습니다. 저장 장치로 나타납니다.
3. 파일을 그 드라이브에 복사합니다. 자동으로 재부팅됩니다.

**BL616**

1. BL616용 `.bin` 파일을 받습니다.
2. Bouffalo Lab의 플래시 도구 `BLFlashCommand`를 준비합니다. [bouffalo_sdk](https://github.com/bouffalolab/bouffalo_sdk)의 `tools/bflb_tools/bouffalo_flash_cube` 폴더에 들어 있습니다.
3. BOOT 버튼을 누른 채로 보드를 USB에 꽂습니다. 시리얼 포트가 하나 생깁니다.
4. 그 포트로 파일을 굽습니다. 포트 이름과 파일 이름은 환경에 맞게 바꿉니다.

   ```sh
   BLFlashCommand --interface=uart --baudrate=2000000 --chipname=bl616 --port=COM6 write_flash_files 0x0 usbpods_duo_bl616.bin
   ```

5. 보드를 뽑았다가 BOOT를 누르지 않고 다시 꽂습니다.

### 사용법

호스트에는 Pico 2 W가 `TinyUSB BT`, BL616이 `USBPods BL616`이라는 오디오 장치로 나타납니다.

| 하려는 것 | 방법 |
|---|---|
| 페어링 (Pico 2 W) | BOOTSEL을 길게 눌렀다 뗀 뒤, AirPods 케이스를 페어링 모드로 둡니다. |
| 페어링 (BL616) | AirPods 케이스를 페어링 모드로 둡니다. 저장된 기기가 없으면 보드가 스스로 찾습니다. |
| 재생 | 출력 장치로 선택합니다. |
| 마이크 | 녹음 장치로 선택합니다. 프로그램이 열면 켜지고 닫으면 꺼집니다. |
| 마이크 음량 | 녹음 볼륨 슬라이더로 0~+36 dB 증폭합니다. 값은 보드에 저장됩니다. |
| 재연결 | 자동입니다. 연결이 끊기면 보드가 다시 붙습니다. |

- 마이크를 끌 때 재생이 잠깐 끊기는 것은 정상입니다.
- 마이크 음량을 최대 가까이 올리면 큰 소리가 찌그러집니다.
- BL616 펌웨어는 아직 버튼을 쓰지 않습니다. 그래서 저장된 페어링을 보드에서 지울 방법이 지금은 없습니다.
- Pico 2 W의 버튼과 LED 동작은 [업스트림](https://github.com/wasdwasd0105/USBPods-Pico2W#usage)과 같습니다.

#### 다른 기기와 함께 쓰기

AirPods는 보드(호스트)와 iPhone, iPad 같은 다른 기기에 동시에 연결돼 있을 수 있습니다. 소리는 한 번에 한쪽에서만 납니다.

호스트가 PC라면 게임처럼 소리가 계속 나는 경우가 많습니다. 그래서 "호스트에서 소리가 나고 있다"는 이유만으로 AirPods를 붙잡지 않고, **다른 기기에 양보했다가 끝나면 돌아오도록** 만들었습니다.

| 상황 | 결과 |
|---|---|
| 호스트 소리를 듣는 중에 다른 기기에서 재생을 시작 | 소리가 그 기기로 넘어갑니다. 호스트에서 소리가 계속 나고 있어도 넘어갑니다. |
| 다른 기기에서 재생을 멈춤 | 20초쯤 뒤 호스트 소리로 돌아옵니다. 호스트에서 소리가 나고 있을 때만 돌아옵니다. |
| 다른 기기가 쓰는 중에 호스트에서 새로 재생을 시작 | 소리를 바로 호스트로 가져옵니다. |

예를 들어 게임을 켜 둔 채 iPhone으로 영상을 보면 iPhone 소리가 나고, 영상을 멈추면 잠시 뒤 게임 소리로 돌아옵니다.

## 개발 안내

### 폴더 구조

```
common/      보드와 무관한 코드: 블루투스(A2DP, AVRCP, AACP), 마이크 디코더, 마이크 게인
3rd-party/   코덱 (fdk-aac 등)
pico2w/      Pico 2 W 빌드: CMake 프로젝트, USB(TinyUSB), 보드 코드, SDK 패치
bl616/       BL616 빌드: Makefile/CMake 프로젝트, USB(CherryUSB), 보드 코드
docs/        업스트림 대비 변경 내역
```

두 보드는 `common/`과 `3rd-party/`를 함께 씁니다. 보드마다 다른 부분(큐, 시간, 힙 통계)은 각 폴더의 `usbpods_port.h`가 같은 이름으로 제공합니다.

### 소스에서 빌드

두 빌드 모두 BTstack v1.6.2를 씁니다. pico-sdk 2.1.1에 들어 있는 것을 BL616 빌드에서도 그대로 쓸 수 있습니다.

#### Pico 2 W

필요한 것: [pico-sdk](https://github.com/raspberrypi/pico-sdk) **2.1.1**(서브모듈 포함), CMake, Ninja, `arm-none-eabi` GCC, picotool.

**먼저 SDK의 TinyUSB를 패치해야 합니다.** 패치 없이도 빌드는 되지만, 재생을 시작하고 몇 초 뒤 펌웨어가 멈춥니다([USBPods 이슈 #29](https://github.com/wasdwasd0105/USBPods-Pico2W/issues/29)).

```sh
git -C "$PICO_SDK_PATH/lib/tinyusb" apply /path/to/this/repo/pico2w/patches/tinyusb-0.18-rp2350-panic-fix.patch
```

빌드:

```sh
export PICO_SDK_PATH=/path/to/pico-sdk
cmake -S pico2w -B build -G Ninja -DCMAKE_POLICY_VERSION_MINIMUM=3.5
cmake --build build
```

결과물은 `build/PicoW_USB_BT_Audio.uf2`입니다. `CMAKE_POLICY_VERSION_MINIMUM`은 CMake 4.x에서 필요합니다.

#### BL616

필요한 것: [bouffalo_sdk](https://github.com/bouffalolab/bouffalo_sdk)(v2.3.41로 빌드함), 그 SDK용 RISC-V GCC 툴체인, BTstack v1.6.2.

```sh
export BL_SDK_BASE=/path/to/bouffalo_sdk
export BTSTACK_ROOT=/path/to/btstack     # 예: $PICO_SDK_PATH/lib/btstack
export PATH=/path/to/toolchain/bin:$BL_SDK_BASE/tools/make:$BL_SDK_BASE/tools/ninja:$PATH
cd bl616
make ninja CHIP=bl616 BOARD=bl616dk
```

결과물은 `bl616/build/build_out/usbpods_bl616.bin`입니다. `python3` 명령이 없는 환경(Windows 등)에서는 `make` 뒤에 `PYTHON=python`을 붙입니다.

플래시: BOOT 버튼을 누른 채로 보드를 USB에 꽂으면 시리얼 포트가 하나 생깁니다. 그 포트로 굽습니다.

```sh
make flash CHIP=bl616 COMX=COM6     # 포트 이름은 환경에 맞게
```

릴리스에 올리는 한 파일짜리 이미지(부트로더, 파티션 표, 펌웨어를 합친 것)는 `make whole CHIP=bl616`으로 만듭니다. `bl616/build/whole_flash_data.bin`에 생깁니다.

다 구운 뒤에는 BOOT를 누르지 않고 다시 꽂아야 펌웨어가 실행됩니다. 메모리 사용량, USB 구성의 차이 등 자세한 내용은 [bl616/README.md](bl616/README.md)에 있습니다.

### 문제 해결

- **펌웨어를 바꾼 직후 마이크 레벨이 0**: Windows가 이전 상태를 기억하는 경우가 있습니다. 보드를 뽑았다 꽂으세요.
- **v1.1.0 이하에서 올리면 새 오디오 장치로 나타남**(Pico 2 W): USB 제품 ID가 바뀌었기 때문입니다. 기본 장치로 다시 선택하세요.
- **업스트림 USBPods 펌웨어 위에 올렸다면** 한 번 다시 페어링해야 합니다.
- **문제를 알릴 때는 로그를 붙여 주세요.** 오디오 장치 옆에 시리얼 포트가 하나 더 생깁니다. 아무 터미널 프로그램으로 열면(115200) 부팅 로그와 실시간 상태(`[AACP]`, `[MIC]`, `[DEC]`)가 나옵니다. 포트를 열기 전에는 아무것도 보내지 않습니다.

### 범위와 한계

- **이어폰**: AirPods Pro 3로만 시험했습니다. 다른 최신 AirPods에서도 될 수 있지만 확인하지 않았습니다.
- **호스트**: Windows 11 PC와 Android 스마트폰(Galaxy Fold 4)에서 정상 동작을 확인했습니다. 표준 USB 오디오 장치라 다른 호스트에서도 될 것으로 보지만 확인하지 않았습니다.
- **코덱**: AirPods 경로(AAC-ELD)만 시험했습니다. LDAC은 뺐고, 일반 AAC/SBC 코드는 남아 있지만 시험하지 않았습니다.
- **BL616**: 4 MB 플래시의 QFN40 BL616 보드 한 장에서만 돌려 봤습니다. USB 엔드포인트가 모자라 HID 인터페이스가 없고, AirPods에서 바꾼 볼륨이 호스트에 통지되지 않습니다.

### 이 포크에 대해

실험 프로젝트입니다. 코드 대부분은 **Claude Code**(Anthropic의 AI 코딩 에이전트)가 작성했고, 제가 방향을 정하고 실제 하드웨어에서 시험했습니다. 검증은 기기에서의 반복 시험과 일상 사용이 전부입니다.

- 업스트림에 PR로 보내지 않았습니다. 쓸 만한 부분이 있으면 자유롭게 가져가세요.
- **이슈는 업스트림이 아니라 이 저장소에 올려 주세요.** 취미 프로젝트라 고치지 못할 수도 있습니다.
- 업스트림에서 무엇을 왜 바꿨는지는 [docs/changes-from-upstream.md](docs/changes-from-upstream.md)(영문)에 있습니다.

### 감사

이 포크는 이미 있던 프로젝트들을 이어 붙인 실험입니다. 어려운 일은 거의 다 다른 곳에서 이루어졌습니다.

- **[librepods](https://github.com/librepods-org/librepods)**: 마이크 기능의 출처입니다. AirPods가 쓰는 Apple 전용 프로토콜(AACP)은 공개된 문서가 없고, librepods 커뮤니티가 오랜 시간 리버스 엔지니어링으로 밝혀낸 것입니다. 그 위에서 LuanAdemi가 [PR #655](https://github.com/librepods-org/librepods/pull/655)로 Linux용 고음질 마이크를 구현했고, 이 포크는 그것을 보드로 옮겼습니다. AACP 바이트 시퀀스, 0x58 스트림 구조, 디코더 설정은 그 PR을 그대로 번역한 것입니다. 마이크를 끌 때 한쪽만 들리던 문제를 푼 방법도 librepods에서 왔습니다. 이 커뮤니티의 작업이 없었다면 이 프로젝트는 시작할 수 없었습니다. 커뮤니티 전체에 감사드립니다.
- **[USBPods-Pico2W](https://github.com/wasdwasd0105/USBPods-Pico2W)** (wasdwasd0105): 기반 전체입니다. USB 오디오, BTstack 연동, 그리고 AirPods로의 AAC-ELD 재생은 이 포크가 한 줄을 보태기 전부터 이미 동작하고 있었습니다. 마이크 경로도 그 구조를 그대로 따릅니다. Pico 빌드에 필요한 TinyUSB 패치 역시 업스트림 작성자가 찾아 고친 것입니다.
- **[usbpods-max](https://github.com/giiyms/usbpods-max)** (giiyms): 이 포크에서 다시 갈라져 나온 훌륭한 포크입니다. 자동 재연결과 마이크 부스트를 여기서 가져왔습니다. 매일 쓰기 편해진 것은 이 두 기능 덕분입니다.

### 라이선스

전체는 **GNU GPL v3.0**([LICENSE](LICENSE))으로 배포합니다. 마이크 구현이 librepods(GPL-3.0)에서 파생됐기 때문입니다.

- 업스트림 USBPods-Pico2W에서 온 코드는 **Apache License 2.0**([LICENSE.Apache-2.0](LICENSE.Apache-2.0))을 유지합니다.
- 서드파티는 각자의 라이선스를 따릅니다: [FDK AAC](https://github.com/mstorsjo/fdk-aac)(Fraunhofer FDK AAC 라이선스, `3rd-party/fdk-aac/NOTICE`), TinyUSB(MIT), BTstack(BlueKitchen 라이선스), CherryUSB(Apache-2.0). `3rd-party/ldacBT`의 LDAC 소스(Apache-2.0)는 참고용으로 남아 있고 펌웨어에는 들어가지 않습니다.

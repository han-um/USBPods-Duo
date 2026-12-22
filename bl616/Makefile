# BL616 build of USBPods. Needs bouffalo_sdk and its RISC-V toolchain:
#
#   export BL_SDK_BASE=/path/to/bouffalo_sdk
#   export BTSTACK_ROOT=/path/to/btstack        (v1.6.2, same as the Pico build)
#   PATH must contain riscv64-unknown-elf-gcc, make and ninja
#   make ninja CHIP=bl616 BOARD=bl616dk
#
SDK_DEMO_PATH ?= $(abspath .)

ifeq ($(strip $(BL_SDK_BASE)),)
$(error BL_SDK_BASE is not set (path to bouffalo_sdk))
endif
export BL_SDK_BASE

CHIP ?= bl616
BOARD ?= bl616dk
CROSS_COMPILE ?= riscv64-unknown-elf-

include $(BL_SDK_BASE)/project.build

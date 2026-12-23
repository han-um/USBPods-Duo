cmake_minimum_required(VERSION 3.15)

find_package(bouffalo_sdk REQUIRED HINTS $ENV{BL_SDK_BASE})

# Layout: <repo>/common = board-independent code, <repo>/3rd-party = codecs,
# <repo>/bl616 = this build.
set(REPO_ROOT  ${CMAKE_CURRENT_LIST_DIR}/..)
set(COMMON_DIR ${REPO_ROOT}/common)
set(FDK_DIR    ${REPO_ROOT}/3rd-party/fdk-aac)

# BTstack is not part of bouffalo_sdk. Use the same release the Pico build
# gets from pico-sdk (v1.6.2).
if(DEFINED ENV{BTSTACK_ROOT})
    set(BTSTACK_ROOT $ENV{BTSTACK_ROOT})
elseif(DEFINED ENV{PICO_SDK_PATH})
    set(BTSTACK_ROOT $ENV{PICO_SDK_PATH}/lib/btstack)
else()
    message(FATAL_ERROR "Set BTSTACK_ROOT to a BTstack v1.6.2 checkout")
endif()
file(TO_CMAKE_PATH "${BTSTACK_ROOT}" BTSTACK_ROOT)

sdk_add_include_directories(
    .
    src
    ${COMMON_DIR}
    ${COMMON_DIR}/bt
    ${BTSTACK_ROOT}/src
    ${BTSTACK_ROOT}/platform/embedded
    ${BTSTACK_ROOT}/platform/freertos
    ${BTSTACK_ROOT}/3rd-party/micro-ecc
    ${BTSTACK_ROOT}/3rd-party/rijndael
    ${BTSTACK_ROOT}/3rd-party/md5
    ${BTSTACK_ROOT}/3rd-party/yxml
    ${BTSTACK_ROOT}/3rd-party/bluedroid/encoder/include
    ${BTSTACK_ROOT}/3rd-party/bluedroid/decoder/include
    ${FDK_DIR}/libAACdec/include
    ${FDK_DIR}/libAACenc/include
    ${FDK_DIR}/libSYS/include
)
# pico-sdk's pico_btstack_classic sets this for the Pico build.
sdk_add_compile_definitions(-DENABLE_CLASSIC=1)

# Bring-up aid: leave a trail of start-up marks in flash (src/boot_crumbs.c).
# Costs a sector erase and a few flash writes per boot, so it is off unless
# the environment variable USBPODS_BOOT_CRUMBS is set when configuring.
if(DEFINED ENV{USBPODS_BOOT_CRUMBS})
    sdk_add_compile_definitions(-DUSBPODS_BOOT_CRUMBS=1)
endif()

# printf() ends in bflb_console_write(); src/usb_bl616.c wraps it to copy the
# log into the USB serial port as well.
sdk_add_link_options(-Wl,--wrap=bflb_console_write)
# A crash keeps the log port alive instead of resetting (same file).
sdk_add_link_options(-Wl,--wrap=bl_sys_reset_system)
sdk_add_link_options(-Wl,--wrap=coredump_run)

sdk_set_main_file(src/main.c)

project(usbpods)

# ---- fdk-aac ---------------------------------------------------------------
# Not add_subdirectory(): its CMakeLists calls project(), which bouffalo_sdk
# redefines to create the firmware image. Same 170 sources the Pico build uses,
# without FDK_ARM_ARCH (no RISC-V assembly paths exist; plain C++ fixed point).
file(GLOB FDK_SOURCES ${FDK_DIR}/lib*/src/*.cpp)
add_library(fdk-aac STATIC ${FDK_SOURCES})
foreach(lib AACdec AACenc ArithCoding DRCdec FDK MpegTPDec MpegTPEnc PCMutils SACdec SACenc SBRdec SBRenc SYS)
    target_include_directories(fdk-aac PRIVATE ${FDK_DIR}/lib${lib}/include)
endforeach()
target_link_libraries(fdk-aac PRIVATE sdk_intf_lib)
target_compile_options(fdk-aac PRIVATE -w -fno-exceptions -fno-rtti)
target_link_libraries(app fdk-aac)

# ---- BTstack ---------------------------------------------------------------
# Whole directories; --gc-sections drops what is not referenced.
file(GLOB BTSTACK_SOURCES
    ${BTSTACK_ROOT}/src/*.c
    ${BTSTACK_ROOT}/src/classic/*.c
    ${BTSTACK_ROOT}/3rd-party/bluedroid/encoder/srce/*.c
)
list(APPEND BTSTACK_SOURCES
    ${BTSTACK_ROOT}/3rd-party/micro-ecc/uECC.c
    ${BTSTACK_ROOT}/3rd-party/rijndael/rijndael.c
    ${BTSTACK_ROOT}/platform/freertos/btstack_run_loop_freertos.c
)
# Need codec libraries we do not ship (LC3) or a UART (H4/H5/EM9304 transports).
list(FILTER BTSTACK_SOURCES EXCLUDE REGEX "btstack_lc3|hci_transport_|btstack_uart|btstack_audio_generator|btstack_sample_rate")
add_library(btstack STATIC ${BTSTACK_SOURCES})
target_link_libraries(btstack PRIVATE sdk_intf_lib)
target_compile_options(btstack PRIVATE -w)
target_link_libraries(app btstack)

# ---- application -----------------------------------------------------------
target_sources(app PRIVATE
    ${COMMON_DIR}/bt/btstack_avdtp_source.c
    ${COMMON_DIR}/bt/btstack_hci.c
    ${COMMON_DIR}/bt/btstack_aacp.c
    ${COMMON_DIR}/bt/aacp_mic_dec.c
    ${COMMON_DIR}/mic_gain.c
    src/hci_transport_bl616.c
    src/board_bl616.c
    src/usb_bl616.c
    src/boot_crumbs.c
)

cmake_minimum_required(VERSION 3.13)

if(NOT DEFINED PICO_SDK_PATH)
    set(PICO_SDK_PATH "$ENV{PICO_SDK_PATH}")
endif()
include("${PICO_SDK_PATH}/external/pico_sdk_import.cmake")
project(stealth_hbb C CXX ASM)

set(PICO_BOARD pico)
set(PICO_NO_PICOTOOL 1)
pico_sdk_init()

# Katapult jumps to the vector table at 16 KiB. Its own boot image
# already includes the flash setup code at the start of flash.
file(READ "${PICO_SDK_PATH}/src/rp2_common/pico_crt0/rp2040/memmap_default.ld" layout)
string(REGEX MATCH "    \\.boot2 : \\{[^}]+\\} > FLASH\n" boot2 "${layout}")
if(NOT boot2)
    message(FATAL_ERROR "Unexpected Pico SDK linker layout")
endif()
string(REPLACE "${boot2}" "" layout "${layout}")
string(REPLACE "    .rodata :" "${boot2}\n    .rodata :" layout "${layout}")
string(REPLACE "INCLUDE \"pico_flash_region.ld\""
    "FLASH(rx) : ORIGIN = 0x10004000, LENGTH = 1024k - 16k" layout "${layout}")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/katapult.ld"
    "${layout}\nASSERT(ADDR(.text) == 0x10004000, \"Katapult requires vectors at 0x10004000\")\n")

add_executable(stealth_hbb main.c)
set_target_properties(stealth_hbb PROPERTIES LINKER_LANGUAGE C)
pico_set_linker_script(stealth_hbb "${CMAKE_CURRENT_BINARY_DIR}/katapult.ld")
pico_generate_pio_header(stealth_hbb "${CMAKE_CURRENT_LIST_DIR}/ws2812.pio")
target_link_libraries(stealth_hbb PRIVATE pico_stdlib hardware_pio)
target_compile_options(stealth_hbb PRIVATE -Wall -Wextra)
target_compile_definitions(stealth_hbb PRIVATE
    USBD_MANUFACTURER="Stealth Studio"
    USBD_PRODUCT="HBB"
    PICO_CXX_DISABLE_ALLOCATION_OVERRIDES=1
    PICO_STDIO_USB_CONNECTION_WITHOUT_DTR=1
    PICO_STDIO_USB_STDOUT_TIMEOUT_US=5000
    PICO_STDIO_USB_ENABLE_RESET_VIA_VENDOR_INTERFACE=0
    PICO_STDIO_USB_ENABLE_RESET_VIA_BAUD_RATE=0)
pico_enable_stdio_uart(stealth_hbb 0)
pico_enable_stdio_usb(stealth_hbb 1)
pico_add_extra_outputs(stealth_hbb)

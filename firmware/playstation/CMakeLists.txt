cmake_minimum_required(VERSION 3.13)

set(PICO_PIO_USB_PATH ${CMAKE_CURRENT_LIST_DIR}/../common/lib/Pico-PIO-USB)
include(${CMAKE_CURRENT_LIST_DIR}/../common/cmake/tinyusb.cmake)

if (NOT DEFINED PICO_BOARD)
    set(PICO_BOARD waveshare_rp2040_zero)
endif()
if (NOT PICO_BOARD STREQUAL "waveshare_rp2040_zero" OR
    (DEFINED GC_BOARD AND NOT GC_BOARD STREQUAL "rp2040_zero"))
    message(FATAL_ERROR "PlayStation firmware requires waveshare_rp2040_zero")
endif()
option(GC_PIO_USB_SWAP "GunCon3 port: D- is wired to the lower GPIO" OFF)

include(../common/pico_sdk_import.cmake)

project(gcon_integrator C CXX ASM)
set(CMAKE_C_STANDARD 11)

pico_sdk_init()


add_executable(gcon_integrator
    src/main.c
    ../common/guncon3_host.c
    src/usb_descriptors.c
    src/psx_slave.c
    ../common/settings.c
    src/guncon2_device.c
    ../common/xlog.c
    ../common/ws2812.c
    ../common/net_web.c
    src/video_sync.c
    ${PICO_TINYUSB_PATH}/lib/networking/dhserver.c
    ${CMAKE_CURRENT_LIST_DIR}/../common/guncon3_proto.c
    ${CMAKE_CURRENT_LIST_DIR}/../common/aim_map.c
    ${CMAKE_CURRENT_LIST_DIR}/../common/psx_guncon_proto.c
    ${CMAKE_CURRENT_LIST_DIR}/../common/calib.c
    ${CMAKE_CURRENT_LIST_DIR}/../common/guncon2_proto.c
    ${CMAKE_CURRENT_LIST_DIR}/../common/button_map.c
    ${CMAKE_CURRENT_LIST_DIR}/../common/led_status.c
)

if (GC_PIO_USB_SWAP)
    target_compile_definitions(gcon_integrator PRIVATE GC_PIO_USB_SWAP=1)
endif()

pico_generate_pio_header(gcon_integrator ${CMAKE_CURRENT_LIST_DIR}/src/psx_slave.pio)
pico_generate_pio_header(gcon_integrator ${CMAKE_CURRENT_LIST_DIR}/../common/ws2812.pio)

# キャリブレーション画面 (common/web/calibrate.html) をファームウェアに埋め込む
set(WEB_PAGE_SRC ${CMAKE_CURRENT_LIST_DIR}/../common/web/calibrate.html)
set(WEB_PAGE_HDR ${CMAKE_CURRENT_BINARY_DIR}/generated/web_page.h)
add_custom_command(
    OUTPUT ${WEB_PAGE_HDR}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/generated
    COMMAND python3 ${CMAKE_CURRENT_LIST_DIR}/../common/cmake/embed_file.py ${WEB_PAGE_SRC} ${WEB_PAGE_HDR} web_page
    DEPENDS ${WEB_PAGE_SRC} ${CMAKE_CURRENT_LIST_DIR}/../common/cmake/embed_file.py
)
add_custom_target(gcon_web_page DEPENDS ${WEB_PAGE_HDR})
add_dependencies(gcon_integrator gcon_web_page)

target_include_directories(gcon_integrator PRIVATE
    ${CMAKE_CURRENT_BINARY_DIR}/generated
    ${PICO_TINYUSB_PATH}/lib/networking
    src
    ${CMAKE_CURRENT_LIST_DIR}/../common
)

set(GC_DP 2)
set(GC_PSX_CMD 5)
set(GC_PSX_CLK 7)
set(GC_PSX_ATT 6)
set(GC_PSX_DAT 4)
set(GC_PSX_ACK 9)
set(GC_MODE 15)
# ハイパーブラスター: LM1881 の出力を CSYNC GP10、VSYNC GP11、O/E GP12 に入れ、
# パルスを GP8 から220～330Ωを通してコントローラ端子8番 (IRQ10) に出す。
set(GC_EXTRA_USED 8 10 11 12 14)
target_compile_definitions(gcon_integrator PRIVATE GC_SYNC_PIN_CSYNC=10 GC_SYNC_PIN_VSYNC=11 GC_SYNC_PIN_ODDEVEN=12
    GC_SYNC_PIN_PULSE=8 GC_HYPER_MODE_PIN=14)
include(../common/cmake/ws2812_order.cmake)
gcon_configure_ws2812_order(gcon_integrator)
target_compile_definitions(gcon_integrator PRIVATE GC_PIO_USB_DP_PIN=${GC_DP}
    GC_PSX_PIN_CMD=${GC_PSX_CMD} GC_PSX_PIN_CLK=${GC_PSX_CLK} GC_PSX_PIN_ATT=${GC_PSX_ATT}
    GC_PSX_PIN_DAT=${GC_PSX_DAT} GC_PSX_PIN_ACK=${GC_PSX_ACK} GC_MODE_PIN=${GC_MODE})

# 状態表示用の WS2812 (NeoPixel)。RP2040-Zero は基板上の LED (GPIO16) を自動で使う。
# 他の基板では外付けの WS2812 のデータ線をつないだ GPIO を -DGC_WS2812_PIN=<番号> で指定する
set(GC_WS2812_PIN "" CACHE STRING "GPIO of an external WS2812 status LED (empty = board default / none)")
if (NOT GC_WS2812_PIN STREQUAL "")
    math(EXPR GC_DM "${GC_DP} + 1")
    set(GC_USED_PINS 0 1 ${GC_DP} ${GC_DM} ${GC_PSX_CMD} ${GC_PSX_CLK} ${GC_PSX_ATT} ${GC_PSX_DAT} ${GC_PSX_ACK}
        ${GC_MODE} ${GC_EXTRA_USED})
    if (NOT GC_WS2812_PIN MATCHES "^[0-9]+$" OR GC_WS2812_PIN GREATER 29)
        message(FATAL_ERROR "GC_WS2812_PIN must be a GPIO number 0-29")
    endif()
    if (GC_WS2812_PIN IN_LIST GC_USED_PINS)
        message(FATAL_ERROR "GC_WS2812_PIN=${GC_WS2812_PIN} is already used (used pins: ${GC_USED_PINS})")
    endif()
    target_compile_definitions(gcon_integrator PRIVATE GC_WS2812_PIN=${GC_WS2812_PIN})
endif()

target_link_libraries(gcon_integrator PRIVATE
    pico_stdlib
    pico_multicore
    tinyusb_device
    tinyusb_host
    tinyusb_pico_pio_usb
    hardware_pio
    hardware_flash
    pico_flash
    pico_lwip_core
    pico_lwip_core4
    pico_lwip_netif
    pico_lwip_arch
)

# ネイティブ USB は自前の TinyUSB デバイスとして使うので、stdio は UART0 (GPIO0/1) のみ
pico_enable_stdio_usb(gcon_integrator 0)
pico_enable_stdio_uart(gcon_integrator 1)

# Pico-PIO-USB 由来の警告を抑える
set_source_files_properties(
    ${PICO_PIO_USB_PATH}/src/pio_usb.c
    ${PICO_PIO_USB_PATH}/src/pio_usb_host.c
    ${PICO_PIO_USB_PATH}/src/pio_usb_device.c
    PROPERTIES COMPILE_OPTIONS "-Wno-unused-function;-Wno-sign-compare")

set_target_properties(gcon_integrator PROPERTIES OUTPUT_NAME gcon_integrator_ps)
pico_add_extra_outputs(gcon_integrator)

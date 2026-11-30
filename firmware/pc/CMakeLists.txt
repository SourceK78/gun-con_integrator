cmake_minimum_required(VERSION 3.13)

# RP2350-USB-A is the default. Select RP2040-Zero with -DPICO_BOARD=waveshare_rp2040_zero.
if (NOT DEFINED PICO_BOARD)
    set(PICO_BOARD waveshare_rp2350_usb_a)
endif()
if (NOT PICO_BOARD STREQUAL "waveshare_rp2350_usb_a" AND NOT PICO_BOARD STREQUAL "waveshare_rp2040_zero")
    message(FATAL_ERROR "Unsupported PC firmware board: ${PICO_BOARD}")
endif()
set(PICO_PIO_USB_PATH ${CMAKE_CURRENT_LIST_DIR}/../common/lib/Pico-PIO-USB)
include(${CMAKE_CURRENT_LIST_DIR}/../common/cmake/tinyusb.cmake)

include(${CMAKE_CURRENT_LIST_DIR}/../common/pico_sdk_import.cmake)

project(gcon_integrator_pc C CXX ASM)
set(CMAKE_C_STANDARD 11)

pico_sdk_init()

add_executable(gcon_integrator_pc
    src/main.c
    src/pc_keymap.c
    src/usb_descriptors.c
    ${CMAKE_CURRENT_LIST_DIR}/../common/guncon3_host.c
    ${CMAKE_CURRENT_LIST_DIR}/../common/net_web.c
    ${CMAKE_CURRENT_LIST_DIR}/../common/settings.c
    ${CMAKE_CURRENT_LIST_DIR}/../common/xlog.c
    ${CMAKE_CURRENT_LIST_DIR}/../common/ws2812.c
    ${PICO_TINYUSB_PATH}/lib/networking/dhserver.c
    ${CMAKE_CURRENT_LIST_DIR}/../common/led_status.c
    ${CMAKE_CURRENT_LIST_DIR}/../common/guncon3_proto.c
    ${CMAKE_CURRENT_LIST_DIR}/../common/aim_map.c
    ${CMAKE_CURRENT_LIST_DIR}/../common/calib.c
)

pico_generate_pio_header(gcon_integrator_pc ${CMAKE_CURRENT_LIST_DIR}/../common/ws2812.pio)

# Embed the existing browser calibration page for NCM web-config mode.
set(WEB_PAGE_SRC ${CMAKE_CURRENT_LIST_DIR}/../common/web/calibrate.html)
set(WEB_PAGE_HDR ${CMAKE_CURRENT_BINARY_DIR}/generated/web_page.h)
add_custom_command(
    OUTPUT ${WEB_PAGE_HDR}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/generated
    COMMAND python3 ${CMAKE_CURRENT_LIST_DIR}/../common/cmake/embed_file.py ${WEB_PAGE_SRC} ${WEB_PAGE_HDR} web_page
    DEPENDS ${WEB_PAGE_SRC} ${CMAKE_CURRENT_LIST_DIR}/../common/cmake/embed_file.py
)
add_custom_target(gcon_pc_web_page DEPENDS ${WEB_PAGE_HDR})
add_dependencies(gcon_integrator_pc gcon_pc_web_page)

target_include_directories(gcon_integrator_pc PRIVATE
    ${CMAKE_CURRENT_BINARY_DIR}/generated
    ${PICO_TINYUSB_PATH}/lib/networking
    src
    ${CMAKE_CURRENT_LIST_DIR}/../common
)

if (PICO_BOARD STREQUAL "waveshare_rp2350_usb_a")
    target_compile_definitions(gcon_integrator_pc PRIVATE
        GC_PIO_USB_DP_PIN=12
        GC_WS2812_PIN=16
    )
elseif (PICO_BOARD STREQUAL "waveshare_rp2040_zero")
    target_compile_definitions(gcon_integrator_pc PRIVATE
        GC_PIO_USB_DP_PIN=2
        GC_WS2812_PIN=16
    )
endif()
include(../common/cmake/ws2812_order.cmake)
gcon_configure_ws2812_order(gcon_integrator_pc)

target_link_libraries(gcon_integrator_pc PRIVATE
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

pico_enable_stdio_usb(gcon_integrator_pc 0)
pico_enable_stdio_uart(gcon_integrator_pc 1)

set_source_files_properties(
    ${PICO_PIO_USB_PATH}/src/pio_usb.c
    ${PICO_PIO_USB_PATH}/src/pio_usb_host.c
    ${PICO_PIO_USB_PATH}/src/pio_usb_device.c
    PROPERTIES COMPILE_OPTIONS "-Wno-unused-function;-Wno-sign-compare"
)

pico_add_extra_outputs(gcon_integrator_pc)

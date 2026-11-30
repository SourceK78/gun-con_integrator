cmake_minimum_required(VERSION 3.13)

set(PICO_PIO_USB_PATH ${CMAKE_CURRENT_LIST_DIR}/../common/lib/Pico-PIO-USB)
include(${CMAKE_CURRENT_LIST_DIR}/../common/cmake/tinyusb.cmake)
if (NOT DEFINED PICO_BOARD)
    set(PICO_BOARD waveshare_rp2040_zero)
endif()
if (NOT PICO_BOARD STREQUAL "waveshare_rp2040_zero")
    message(FATAL_ERROR "Dreamcast firmware requires waveshare_rp2040_zero")
endif()
include(${CMAKE_CURRENT_LIST_DIR}/../common/pico_sdk_import.cmake)

project(gcon_integrator_dreamcast C CXX ASM)
set(CMAKE_C_STANDARD 11)
pico_sdk_init()

option(DC_UART_DIAGNOSTICS "Enable periodic UART diagnostics (may disturb Maple timing)" OFF)
option(DC_USB_DIAGNOSTICS "Stream runtime diagnostics over native USB CDC" OFF)
option(DC_PVR_COUNTER_MAP "Use the Dreamcast PVR raw H-counter coordinate map" OFF)
option(DC_FORCE_CENTER_AIM "Force valid light-gun coordinates to screen center" OFF)
option(DC_X_THREE_POINT_DIAG "Select configured 0/50/100 percent X timing with GunCon3 stick A" OFF)
option(DC_X_THREE_POINT_TOGGLE "Start in normal aim and toggle the three-point diagnostic with stick A click" OFF)
option(DC_X_WRAP_DIAG "Probe 2/6/10 us horizontal timings with the three-point diagnostic" OFF)
option(DC_X_LATE_DIAG "Probe 58/60.25/62.5 us timings with the three-point diagnostic" OFF)
option(DC_X_EDGE_DIAG "Probe 62.7/63.0/63.3 us timings with the three-point diagnostic" OFF)
option(DC_HOTD2_MEASURED_MAP "Use the measured Japanese HOTD2 horizontal map" ON)
option(DC_HOTD2_CALIBRATION_DIAG "Try a narrower map during HOTD2 calibration, then switch to play and fixed probes" OFF)
option(DC_NO_GUN_PULSE_DIAG "Keep Maple gun windows active without sending a light-detection pulse" OFF)
option(DC_NO_SYNC_IRQ_DIAG "Keep sync GPIOs as inputs without registering CSYNC or VSYNC interrupts" OFF)
option(DC_MAPLE_RX_ONLY_DIAG "Keep the Maple receiver loaded throughout gun occupancy windows" OFF)

if (DC_NO_GUN_PULSE_DIAG)
    set_property(SOURCE src/dc_sync.c APPEND PROPERTY COMPILE_DEFINITIONS DC_NO_GUN_PULSE_DIAG=1)
endif()
if (DC_NO_SYNC_IRQ_DIAG OR DC_MAPLE_RX_ONLY_DIAG)
    set_property(SOURCE src/dc_sync.c APPEND PROPERTY COMPILE_DEFINITIONS DC_NO_SYNC_IRQ_DIAG=1)
endif()
if (DC_MAPLE_RX_ONLY_DIAG)
    set_property(SOURCE src/dc_maple.c APPEND PROPERTY COMPILE_DEFINITIONS DC_MAPLE_RX_ONLY_DIAG=1)
endif()

add_executable(gcon_integrator_dreamcast
    src/main.c
    src/dc_maple.c
    src/dc_sync.c
    ${CMAKE_CURRENT_LIST_DIR}/../common/console_usb_descriptors.c
    ${CMAKE_CURRENT_LIST_DIR}/../common/guncon3_host.c
    ${CMAKE_CURRENT_LIST_DIR}/../common/net_web.c
    ${CMAKE_CURRENT_LIST_DIR}/../common/settings.c
    ${CMAKE_CURRENT_LIST_DIR}/../common/xlog.c
    ${CMAKE_CURRENT_LIST_DIR}/../common/guncon3_proto.c
    ${CMAKE_CURRENT_LIST_DIR}/../common/aim_map.c
    ${CMAKE_CURRENT_LIST_DIR}/../common/calib.c
    ${CMAKE_CURRENT_LIST_DIR}/../common/dreamcast_proto.c
    ${CMAKE_CURRENT_LIST_DIR}/../common/console_webconfig.c
    ${CMAKE_CURRENT_LIST_DIR}/../common/console_led.c
    ${CMAKE_CURRENT_LIST_DIR}/../common/led_status.c
    ${CMAKE_CURRENT_LIST_DIR}/../common/ws2812_pwm.c
    ${PICO_TINYUSB_PATH}/lib/networking/dhserver.c
)

pico_generate_pio_header(gcon_integrator_dreamcast ${CMAKE_CURRENT_LIST_DIR}/src/dc_maple.pio)

set(WEB_PAGE_SRC ${CMAKE_CURRENT_LIST_DIR}/../common/web/calibrate.html)
set(WEB_PAGE_HDR ${CMAKE_CURRENT_BINARY_DIR}/generated/web_page.h)
add_custom_command(OUTPUT ${WEB_PAGE_HDR}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/generated
    COMMAND python3 ${CMAKE_CURRENT_LIST_DIR}/../common/cmake/embed_file.py ${WEB_PAGE_SRC} ${WEB_PAGE_HDR} web_page
    DEPENDS ${WEB_PAGE_SRC} ${CMAKE_CURRENT_LIST_DIR}/../common/cmake/embed_file.py)
add_custom_target(dreamcast_web_page DEPENDS ${WEB_PAGE_HDR})
add_dependencies(gcon_integrator_dreamcast dreamcast_web_page)

target_include_directories(gcon_integrator_dreamcast PRIVATE
    ${CMAKE_CURRENT_BINARY_DIR}/generated
    ${PICO_TINYUSB_PATH}/lib/networking
    src
    ${CMAKE_CURRENT_LIST_DIR}/../common
)

target_compile_definitions(gcon_integrator_dreamcast PRIVATE
    DC_MAPLE_PIN_A=4
    DC_SYNC_PIN_CSYNC=10
    DC_SYNC_PIN_VSYNC=11
    DC_SYNC_PIN_ODDEVEN=12
)

target_compile_definitions(gcon_integrator_dreamcast PRIVATE
    GC_PIO_USB_DP_PIN=2
    WEB_USB_PID=0x0006
)

if (DC_UART_DIAGNOSTICS)
    target_compile_definitions(gcon_integrator_dreamcast PRIVATE DC_UART_DIAGNOSTICS=1)
endif()

if (DC_USB_DIAGNOSTICS)
    target_compile_definitions(gcon_integrator_dreamcast PRIVATE DC_USB_DIAGNOSTICS=1)
    target_link_libraries(gcon_integrator_dreamcast PRIVATE pico_util)
endif()

# DMA0 is used by PIO-USB and DMA1–5 by Maple. The RGB LED uses PWM + DMA6.
set_property(SOURCE ../common/ws2812_pwm.c APPEND PROPERTY COMPILE_DEFINITIONS GC_WS2812_PWM_DMA_CHANNEL=6)
include(../common/cmake/ws2812_order.cmake)
gcon_configure_ws2812_order(gcon_integrator_dreamcast)

if (DC_PVR_COUNTER_MAP)
    target_compile_definitions(gcon_integrator_dreamcast PRIVATE DC_PVR_COUNTER_MAP=1)
endif()

if (DC_FORCE_CENTER_AIM)
    target_compile_definitions(gcon_integrator_dreamcast PRIVATE DC_FORCE_CENTER_AIM=1)
endif()

if (DC_X_THREE_POINT_DIAG OR DC_X_THREE_POINT_TOGGLE OR DC_HOTD2_CALIBRATION_DIAG)
    target_compile_definitions(gcon_integrator_dreamcast PRIVATE DC_X_THREE_POINT_DIAG=1)
endif()

if (DC_HOTD2_CALIBRATION_DIAG)
    target_compile_definitions(gcon_integrator_dreamcast PRIVATE DC_HOTD2_CALIBRATION_DIAG=1)
endif()

if (DC_X_THREE_POINT_TOGGLE)
    target_compile_definitions(gcon_integrator_dreamcast PRIVATE DC_X_THREE_POINT_TOGGLE=1)
endif()

if (DC_X_WRAP_DIAG)
    target_compile_definitions(gcon_integrator_dreamcast PRIVATE DC_X_WRAP_DIAG=1)
endif()

if (DC_X_LATE_DIAG)
    target_compile_definitions(gcon_integrator_dreamcast PRIVATE DC_X_LATE_DIAG=1)
endif()

if (DC_X_EDGE_DIAG)
    target_compile_definitions(gcon_integrator_dreamcast PRIVATE DC_X_EDGE_DIAG=1)
endif()

if (DC_HOTD2_MEASURED_MAP)
    target_compile_definitions(gcon_integrator_dreamcast PRIVATE DC_HOTD2_MEASURED_MAP=1)
endif()

target_link_libraries(gcon_integrator_dreamcast PRIVATE
    pico_stdlib
    pico_multicore
    tinyusb_host
    tinyusb_device
    tinyusb_pico_pio_usb
    hardware_pio
    hardware_dma
    hardware_pwm
    hardware_flash
    hardware_timer
    pico_flash
    pico_lwip_core
    pico_lwip_core4
    pico_lwip_netif
    pico_lwip_arch
)

pico_enable_stdio_usb(gcon_integrator_dreamcast 0)
pico_enable_stdio_uart(gcon_integrator_dreamcast 1)

set_source_files_properties(
    ${PICO_PIO_USB_PATH}/src/pio_usb.c
    ${PICO_PIO_USB_PATH}/src/pio_usb_host.c
    ${PICO_PIO_USB_PATH}/src/pio_usb_device.c
    PROPERTIES COMPILE_OPTIONS "-Wno-unused-function;-Wno-sign-compare")

pico_add_extra_outputs(gcon_integrator_dreamcast)


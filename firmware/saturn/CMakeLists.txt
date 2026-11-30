cmake_minimum_required(VERSION 3.13)

set(PICO_PIO_USB_PATH ${CMAKE_CURRENT_LIST_DIR}/../common/lib/Pico-PIO-USB)
include(${CMAKE_CURRENT_LIST_DIR}/../common/cmake/tinyusb.cmake)
if (NOT DEFINED PICO_BOARD)
    set(PICO_BOARD waveshare_rp2040_zero)
endif()
if (NOT PICO_BOARD STREQUAL "waveshare_rp2040_zero")
    message(FATAL_ERROR "Saturn firmware requires waveshare_rp2040_zero")
endif()
include(${CMAKE_CURRENT_LIST_DIR}/../common/pico_sdk_import.cmake)

project(gcon_integrator_saturn C CXX ASM)
set(CMAKE_C_STANDARD 11)
pico_sdk_init()

option(SATURN_FORCE_CENTER_AIM "Force every valid aim to screen center for diagnosis" OFF)
option(SATURN_STDIO_USB "Enable USB CDC serial logging on the RP2040 native USB connector" ON)
option(SATURN_LVC3G07 "Drive the inputs of a 3.3 V SN74LVC3G07 with push-pull GPIO" ON)
option(SATURN_CONTINUOUS_CSYNC "Sample CSYNC repeatedly during Low qualification" ${SATURN_LVC3G07})
set(SATURN_PULSE_WIDTH_US "" CACHE STRING "Diagnostic latch pulse width in us (empty = 1.6, or 1..8)")
set(SATURN_FIELD_FILTER "2" CACHE STRING "Field filter: 0=all, 1=LM1881 O/E low, 2=O/E high")

add_executable(gcon_integrator_saturn
    src/main.c
    src/saturn_sync.c
    ${CMAKE_CURRENT_LIST_DIR}/../common/console_usb_descriptors.c
    ${CMAKE_CURRENT_LIST_DIR}/../common/guncon3_host.c
    ${CMAKE_CURRENT_LIST_DIR}/../common/net_web.c
    ${CMAKE_CURRENT_LIST_DIR}/../common/settings.c
    ${CMAKE_CURRENT_LIST_DIR}/../common/xlog.c
    ${CMAKE_CURRENT_LIST_DIR}/../common/guncon3_proto.c
    ${CMAKE_CURRENT_LIST_DIR}/../common/aim_map.c
    ${CMAKE_CURRENT_LIST_DIR}/../common/calib.c
    ${CMAKE_CURRENT_LIST_DIR}/../common/saturn_timing.c
    ${CMAKE_CURRENT_LIST_DIR}/../common/console_webconfig.c
    ${PICO_TINYUSB_PATH}/lib/networking/dhserver.c
)

if (SATURN_STDIO_USB)
    target_compile_definitions(gcon_integrator_saturn PRIVATE SATURN_STDIO_USB=1)
endif()
if (SATURN_LVC3G07)
    target_compile_definitions(gcon_integrator_saturn PRIVATE SATURN_LVC3G07=1)
endif()
if (SATURN_CONTINUOUS_CSYNC)
    if (NOT SATURN_LVC3G07)
        message(FATAL_ERROR "SATURN_CONTINUOUS_CSYNC requires SATURN_LVC3G07")
    endif()
    target_compile_definitions(gcon_integrator_saturn PRIVATE SATURN_CONTINUOUS_CSYNC=1)
endif()

pico_generate_pio_header(gcon_integrator_saturn ${CMAKE_CURRENT_LIST_DIR}/src/saturn_pulse.pio)

set(WEB_PAGE_SRC ${CMAKE_CURRENT_LIST_DIR}/../common/web/calibrate.html)
set(WEB_PAGE_HDR ${CMAKE_CURRENT_BINARY_DIR}/generated/web_page.h)
add_custom_command(OUTPUT ${WEB_PAGE_HDR}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/generated
    COMMAND python3 ${CMAKE_CURRENT_LIST_DIR}/../common/cmake/embed_file.py ${WEB_PAGE_SRC} ${WEB_PAGE_HDR} web_page
    DEPENDS ${WEB_PAGE_SRC} ${CMAKE_CURRENT_LIST_DIR}/../common/cmake/embed_file.py)
add_custom_target(saturn_web_page DEPENDS ${WEB_PAGE_HDR})
add_dependencies(gcon_integrator_saturn saturn_web_page)

target_include_directories(gcon_integrator_saturn PRIVATE
    ${CMAKE_CURRENT_BINARY_DIR}/generated
    ${PICO_TINYUSB_PATH}/lib/networking
    src
    ${CMAKE_CURRENT_LIST_DIR}/../common
)

target_compile_definitions(gcon_integrator_saturn PRIVATE GC_PIO_USB_DP_PIN=2 WEB_USB_PID=0x0005)

target_sources(gcon_integrator_saturn PRIVATE ../common/ws2812.c ../common/led_status.c ../common/console_led.c)
set_property(SOURCE ../common/ws2812.c APPEND PROPERTY COMPILE_DEFINITIONS GC_WS2812_REFRESH_MS=250)
pico_generate_pio_header(gcon_integrator_saturn ${CMAKE_CURRENT_LIST_DIR}/../common/ws2812.pio)
target_compile_definitions(gcon_integrator_saturn PRIVATE
    SATURN_PIN_TH=4 SATURN_PIN_START=5 SATURN_PIN_TRIGGER=6
    SATURN_SYNC_PIN_CSYNC=10 SATURN_SYNC_PIN_VSYNC=11 SATURN_SYNC_PIN_ODDEVEN=12
)
include(../common/cmake/ws2812_order.cmake)
gcon_configure_ws2812_order(gcon_integrator_saturn)

if (SATURN_FORCE_CENTER_AIM)
    target_compile_definitions(gcon_integrator_saturn PRIVATE SATURN_FORCE_CENTER_AIM=1)
endif()
if (NOT SATURN_PULSE_WIDTH_US STREQUAL "")
    if (NOT SATURN_PULSE_WIDTH_US MATCHES "^[1-8]$")
        message(FATAL_ERROR "SATURN_PULSE_WIDTH_US must be empty or an integer from 1 to 8")
    endif()
    target_compile_definitions(gcon_integrator_saturn PRIVATE SATURN_PULSE_WIDTH_US=${SATURN_PULSE_WIDTH_US})
endif()
if (NOT SATURN_FIELD_FILTER MATCHES "^[012]$")
    message(FATAL_ERROR "SATURN_FIELD_FILTER must be 0 (all), 1 (O/E low), or 2 (O/E high)")
endif()
target_compile_definitions(gcon_integrator_saturn PRIVATE SATURN_FIELD_FILTER=${SATURN_FIELD_FILTER})

target_link_libraries(gcon_integrator_saturn PRIVATE
    pico_stdlib
    pico_multicore
    tinyusb_host
    tinyusb_device
    tinyusb_pico_pio_usb
    hardware_pio
    hardware_flash
    hardware_timer
    pico_flash
    pico_lwip_core
    pico_lwip_core4
    pico_lwip_netif
    pico_lwip_arch
)

pico_enable_stdio_usb(gcon_integrator_saturn 0)
pico_enable_stdio_uart(gcon_integrator_saturn 1)

set_source_files_properties(
    ${PICO_PIO_USB_PATH}/src/pio_usb.c
    ${PICO_PIO_USB_PATH}/src/pio_usb_host.c
    ${PICO_PIO_USB_PATH}/src/pio_usb_device.c
    PROPERTIES COMPILE_OPTIONS "-Wno-unused-function;-Wno-sign-compare")

pico_add_extra_outputs(gcon_integrator_saturn)

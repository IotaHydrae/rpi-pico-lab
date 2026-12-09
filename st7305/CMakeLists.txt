cmake_minimum_required(VERSION 3.13)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
# initialize the SDK based on PICO_SDK_PATH
# note: this must happen before project()
include(pico_sdk_import.cmake)

project(st7305)

# initialize the Raspberry Pi Pico SDK
pico_sdk_init()

# driver library
add_library(st7305 STATIC lib/st7305.c)
target_include_directories(st7305 PUBLIC lib/include)
target_link_libraries(st7305 PUBLIC pico_stdlib hardware_spi)

set(ST7305_ROTATION 0 CACHE STRING "Counterclockwise rotation of the ST7305 examples")
set_property(CACHE ST7305_ROTATION PROPERTY STRINGS 0 90 180 270)
if(NOT ST7305_ROTATION MATCHES "^(0|90|180|270)$")
    message(FATAL_ERROR "ST7305_ROTATION must be 0, 90, 180, or 270")
endif()

# example / benchmark
add_executable(st7305_example example/main.c)
target_link_libraries(st7305_example PRIVATE st7305)

# Do not let a USB CDC host that never reads stall the frame loop.
target_compile_definitions(st7305_example PRIVATE
    ST7305_ROTATION=${ST7305_ROTATION}
    PICO_STDIO_USB_STDOUT_TIMEOUT_US=2000)

pico_enable_stdio_usb(st7305_example 1)
pico_enable_stdio_uart(st7305_example 1)

pico_add_extra_outputs(st7305_example)

if(ST7305_ROTATION STREQUAL "90" OR ST7305_ROTATION STREQUAL "270")
    set(dither_suffix _landscape)
endif()
set(dither_bayer ${CMAKE_CURRENT_SOURCE_DIR}/example/assets/dither_bayer${dither_suffix}.bin)
set(dither_blue_noise ${CMAKE_CURRENT_SOURCE_DIR}/example/assets/dither_blue_noise${dither_suffix}.bin)
set_source_files_properties(example/dither_images.S PROPERTIES
    OBJECT_DEPENDS "${dither_bayer};${dither_blue_noise}")

add_executable(st7305_dither_demo example/dither_demo.c example/dither_images.S)
target_compile_definitions(st7305_dither_demo PRIVATE
    ST7305_ROTATION=${ST7305_ROTATION}
    DITHER_BAYER_IMAGE="${dither_bayer}"
    DITHER_BLUE_NOISE_IMAGE="${dither_blue_noise}")
target_link_libraries(st7305_dither_demo PRIVATE st7305)
pico_enable_stdio_usb(st7305_dither_demo 1)
pico_add_extra_outputs(st7305_dither_demo)

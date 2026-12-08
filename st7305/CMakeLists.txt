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

# example / benchmark
add_executable(st7305_example example/main.c)
target_link_libraries(st7305_example PRIVATE st7305)

# Do not let a USB CDC host that never reads stall the frame loop.
target_compile_definitions(st7305_example PRIVATE PICO_STDIO_USB_STDOUT_TIMEOUT_US=2000)

pico_enable_stdio_usb(st7305_example 1)
pico_enable_stdio_uart(st7305_example 1)

pico_add_extra_outputs(st7305_example)

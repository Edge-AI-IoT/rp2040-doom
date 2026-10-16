cmake_minimum_required(VERSION 3.13)

# Standalone bring-up probe for the 52Pi EP-0172 panel. Build with:
#   cmake -DPICO_SDK_PATH=/path/to/pico-sdk -DPICO_BOARD=pico2_w ..
#   make -j

if (NOT PICO_SDK_PATH)
    set(PICO_SDK_PATH $ENV{PICO_SDK_PATH})
endif()

include(../../pico_sdk_import.cmake)

project(ep0172_lcd_probe C CXX ASM)
set(CMAKE_C_STANDARD 11)

pico_sdk_init()

add_executable(ep0172_lcd_probe main.c)
target_link_libraries(ep0172_lcd_probe pico_stdlib hardware_spi hardware_dma hardware_adc)
pico_enable_stdio_uart(ep0172_lcd_probe 1)
pico_add_extra_outputs(ep0172_lcd_probe)

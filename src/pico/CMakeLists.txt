add_library(common_pico INTERFACE)
target_sources(common_pico INTERFACE
        ${CMAKE_CURRENT_LIST_DIR}/i_glob.c
        ${CMAKE_CURRENT_LIST_DIR}/i_input.c
        ${CMAKE_CURRENT_LIST_DIR}/i_system.c
        ${CMAKE_CURRENT_LIST_DIR}/piconet.c
        ${CMAKE_CURRENT_LIST_DIR}/i_timer.c
        ${CMAKE_CURRENT_LIST_DIR}/i_video.c
        ${CMAKE_CURRENT_LIST_DIR}/stubs.c

        ${CMAKE_CURRENT_LIST_DIR}/i_picosound.c
)
if (PICO_ON_DEVICE)
    target_sources(common_pico INTERFACE
            ${CMAKE_CURRENT_LIST_DIR}/blit.S
            ${CMAKE_CURRENT_LIST_DIR}/picoflash.c
            ${CMAKE_CURRENT_LIST_DIR}/lcd_st7796.c
            ${CMAKE_CURRENT_LIST_DIR}/fault_report.c
            ${CMAKE_CURRENT_LIST_DIR}/i_pcspeaker.c
            ${CMAKE_CURRENT_LIST_DIR}/ep0172_led.c
            )
    # the LCD driver is only compiled in when a target defines PICODOOM_LCD
    target_link_libraries(common_pico INTERFACE hardware_spi hardware_dma hardware_adc hardware_pwm)
    pico_wrap_function(common_pico malloc)
    pico_wrap_function(common_pico calloc)
    pico_wrap_function(common_pico free)
    target_compile_definitions(common_pico INTERFACE
            PICO_HEAP_SIZE=0
            USE_ZONE_FOR_MALLOC=1
    )
    target_link_libraries(common_pico INTERFACE  hardware_i2c)
endif()
target_include_directories(common_pico INTERFACE
        ${CMAKE_CURRENT_LIST_DIR}
        ${CMAKE_CURRENT_LIST_DIR}/..
        ${CMAKE_CURRENT_LIST_DIR}/../../textscreen
        )

target_compile_definitions(common_pico INTERFACE
        NO_USE_MOUSE=1
        PICO_AUDIO_I2S_PIO=1
        PICO_AUDIO_I2S_DMA_IRQ=1
        PICO_USE_SW_SPIN_LOCKS=0
        PICO_USE_STACK_GUARDS=0 # todo we can actually use these sensibly, but right now we do overflow!
)

# RP2350 errata E2 means the hardware spin locks cannot be used naively by libraries that
# pick their own lock numbers; let pico-extras overlay the SDK's reserved spin lock ids.
target_compile_definitions(common_pico INTERFACE
        PICO_SCANVIDEO_RP2350_OVERLAY_SDK_SPINLOCKS=1
        PICO_AUDIO_RP2350_OVERLAY_SDK_SPINLOCKS=1
)

pico_generate_pio_header(common_pico ${CMAKE_CURRENT_LIST_DIR}/video_doom.pio)
pico_generate_pio_header(common_pico ${CMAKE_CURRENT_LIST_DIR}/ws2812.pio)
target_link_libraries(common_pico INTERFACE pico_stdlib pico_multicore)
# NOTE: pico_scanvideo_dpi is deliberately NOT linked here. It defines the
# DMA_IRQ_0 handler symbol (isr_dma_0), and on RP2350 that is IRQ 10, which the
# LCD build needs for its own pixel DMA interrupt. Linking it into an LCD target
# makes irq_set_exclusive_handler(DMA_IRQ_0, ...) fail its assertion.
# The VGA targets link it explicitly (see add_doom_tiny in ../CMakeLists.txt).

add_library(pico_cd INTERFACE)
if (TARGET tinyusb_host)
    target_link_libraries(pico_cd INTERFACE tinyusb_host)
endif()
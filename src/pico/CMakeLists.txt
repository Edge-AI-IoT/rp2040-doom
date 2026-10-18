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
    if (PICODOOM_BT_GAMEPAD)
        # The wireless stack (CYW43 driver, BTstack, lwIP) calls plain malloc for
        # its buffers, and those calls must not land in Doom's zone allocator:
        # the CYW43 firmware download deadlocked inside Z_MallocNoUser. Let
        # malloc be the SDK's own heap instead and keep the zone as one
        # allocation from that heap, which is the usual Doom arrangement.
        #
        # The zone is still the first allocation (Z_Init runs before the
        # wireless is started) so it stays at the bottom of RAM, inside the
        # 16-bit short pointer window that Doom needs, and everything above the
        # window is left to the wireless. See AutoAllocMemory in i_system.c.
        #
        # PICO_HEAP_SIZE only reserves the space in the linker layout (the heap
        # itself runs from __end__ to the top of RAM); the wireless stack makes
        # .bss about 64K bigger, so this has to stay inside the RAM that is left
        # after it. It also doubles as a build time check that at least this much
        # heap is still available for the zone plus the wireless.
        #
        # NOTE: no pico_wrap_function here - the malloc wrappers only exist for
        # USE_ZONE_FOR_MALLOC=1.
        #
        # The main stack is 0x800 by default, which is where core 0 keeps it (in
        # scratch Y). The whole wireless stack - BTstack, the CYW43 driver, and
        # its printf - runs on that stack from the game loop, and it is too
        # small: an overflow shows up as a usage fault with UFSR "invalid
        # state". It cannot simply be enlarged, because 0x690 bytes of scratch Y
        # are already taken by the OPL music renderer's tables, which leaves
        # only 368 bytes of slack below the default stack - and enlarging the
        # stack eats that slack, so an overflow reaches the OPL tables sooner.
        # Keeping the default is therefore the safer of the two; a real fix
        # needs a custom linker script to move the stack into RAM, or the
        # wireless work moved off the game loop's stack.
        #
        # What is done instead is to keep the stack usage down: the library's
        # verbose report dump is off, since it printed twelve lines per HID
        # report from deep inside the wireless call chain.
        target_compile_definitions(common_pico INTERFACE
                PICO_HEAP_SIZE=0x30000
                USE_ZONE_FOR_MALLOC=0
        )
    else()
        pico_wrap_function(common_pico malloc)
        pico_wrap_function(common_pico calloc)
        pico_wrap_function(common_pico free)
        target_compile_definitions(common_pico INTERFACE
                PICO_HEAP_SIZE=0
                USE_ZONE_FOR_MALLOC=1
        )
    endif()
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
//
// Fault reporting for the EP-0172 build.
//
// The SDK's default fault handlers are weak `bkpt #0` stubs. With no debugger
// attached a `bkpt` escalates to a lockup, so a fault on core 1 just stops the
// video chain and hangs the whole game with nothing on the serial console.
// These handlers print the faulting instruction and the fault status registers
// instead, which is enough to find the fault in the ELF.
//
// SPDX-License-Identifier: BSD-3-Clause
//

#if PICODOOM_LCD

#include <stdio.h>
#include "pico/stdlib.h"
#include "hardware/uart.h"
#include "hardware/watchdog.h"

#define SCB_CFSR   ((volatile uint32_t *) 0xe000ed28u)
#define SCB_HFSR   ((volatile uint32_t *) 0xe000ed2cu)
#define SCB_MMFAR  ((volatile uint32_t *) 0xe000ed34u)
#define SCB_BFAR   ((volatile uint32_t *) 0xe000ed38u)

// Written to the always-on scratch registers so a fault survives the reset the
// player does to get going again; the boot report prints it.
#define FAULT_MAGIC 0xf0017e11u

// The fault handler runs on the stack that just overflowed, so neither stdio nor
// its driver state can be trusted here - this handler used to spin forever in
// uart_is_writable() with a corrupted uart pointer, which is how a fault stayed
// invisible through several rounds of testing. Write to the console UART
// directly, and give up rather than hang if it is not draining.
static void __not_in_flash_func(fault_putc)(char c) {
    for (uint32_t i = 0; i < 100000u; i++) {
        if (uart_is_writable(uart0)) {
            uart_putc_raw(uart0, c);
            return;
        }
    }
}

static void __not_in_flash_func(fault_puts)(const char *s) {
    while (*s) fault_putc(*s++);
}

static void __not_in_flash_func(fault_hex)(uint32_t v) {
    fault_puts("0x");
    for (int i = 28; i >= 0; i -= 4) fault_putc("0123456789abcdef"[(v >> i) & 0xfu]);
}

static void __not_in_flash_func(fault_report)(const char *kind) {
    uint32_t lr, msp, psp;
    __asm volatile ("mov %0, lr" : "=r" (lr));
    __asm volatile ("mrs %0, msp" : "=r" (msp));
    __asm volatile ("mrs %0, psp" : "=r" (psp));

    // EXC_RETURN bit 2 selects the stack the frame was pushed on
    const uint32_t *frame = (const uint32_t *) ((lr & 4u) ? psp : msp);
    uint32_t cfsr = *SCB_CFSR;

    watchdog_hw->scratch[0] = FAULT_MAGIC;
    watchdog_hw->scratch[1] = frame[6];              // stacked pc
    watchdog_hw->scratch[2] = cfsr;
    watchdog_hw->scratch[3] = *SCB_BFAR;
    watchdog_hw->scratch[4] = get_core_num();

    fault_puts("\n*** FAULT: ");
    fault_puts(kind);
    fault_puts(" on core ");
    fault_hex(get_core_num());
    fault_puts(" ***\n  stacked pc=");
    fault_hex(frame[6]);
    fault_puts(" lr=");
    fault_hex(frame[5]);
    fault_puts(" r0=");
    fault_hex(frame[0]);
    fault_puts("\n  CFSR=");
    fault_hex(cfsr);
    fault_puts(" HFSR=");
    fault_hex(*SCB_HFSR);
    fault_puts(" MMFAR=");
    fault_hex(*SCB_MMFAR);
    fault_puts(" BFAR=");
    fault_hex(*SCB_BFAR);
    fault_puts("\n  msp=");
    fault_hex(msp);
    fault_puts(" psp=");
    fault_hex(psp);
    fault_puts(" lr=");
    fault_hex(lr);
    fault_puts("\n");

    // decode the common bits so the log is readable on its own
    if (cfsr & (1u << 0))  fault_puts("  -> instruction access violation (MMFSR)\n");
    if (cfsr & (1u << 1))  fault_puts("  -> data access violation (MMFSR)\n");
    if (cfsr & (1u << 8))  fault_puts("  -> precise data bus error (BFSR)\n");
    if (cfsr & (1u << 9))  fault_puts("  -> imprecise data bus error (BFSR)\n");
    if (cfsr & (1u << 10)) fault_puts("  -> instruction bus error (BFSR)\n");
    if (cfsr & (1u << 16)) fault_puts("  -> undefined instruction (UFSR)\n");
    if (cfsr & (1u << 17)) fault_puts("  -> invalid state (UFSR) - often a stack overflow\n");
    if (cfsr & (1u << 18)) fault_puts("  -> invalid PC load (UFSR)\n");
    if (cfsr & (1u << 24)) fault_puts("  -> unaligned access (UFSR)\n");
    if (cfsr & (1u << 25)) fault_puts("  -> divide by zero (UFSR)\n");
    fault_puts("*** halted ***\n");
    for (;;) tight_loop_contents();
}

// Called from the boot report: prints the fault left in the scratch registers by
// the previous run, if there was one, and clears it.
void fault_report_print_stored(void) {
    if (watchdog_hw->scratch[0] != FAULT_MAGIC) return;

    printf("last run faulted: core %u pc %08x CFSR %08x BFAR %08x\n",
           (unsigned) watchdog_hw->scratch[4], (unsigned) watchdog_hw->scratch[1],
           (unsigned) watchdog_hw->scratch[2], (unsigned) watchdog_hw->scratch[3]);
    watchdog_hw->scratch[0] = 0;
}

void __not_in_flash_func(isr_hardfault)(void) { fault_report("hard fault"); }
void __not_in_flash_func(isr_memmanage)(void) { fault_report("memory management"); }
void __not_in_flash_func(isr_busfault)(void) { fault_report("bus fault"); }
void __not_in_flash_func(isr_usagefault)(void) { fault_report("usage fault"); }

#endif // PICODOOM_LCD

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

#define SCB_CFSR   ((volatile uint32_t *) 0xe000ed28u)
#define SCB_HFSR   ((volatile uint32_t *) 0xe000ed2cu)
#define SCB_MMFAR  ((volatile uint32_t *) 0xe000ed34u)
#define SCB_BFAR   ((volatile uint32_t *) 0xe000ed38u)

static void __not_in_flash_func(fault_report)(const char *kind) {
    uint32_t lr, msp, psp;
    __asm volatile ("mov %0, lr" : "=r" (lr));
    __asm volatile ("mrs %0, msp" : "=r" (msp));
    __asm volatile ("mrs %0, psp" : "=r" (psp));

    // EXC_RETURN bit 2 selects the stack the frame was pushed on
    const uint32_t *frame = (const uint32_t *) ((lr & 4u) ? psp : msp);

    printf("\n*** FAULT: %s on core %u ***\n", kind, (unsigned) get_core_num());
    printf("  stacked r0=%08x r1=%08x r2=%08x r3=%08x\n",
           frame[0], frame[1], frame[2], frame[3]);
    printf("  stacked r12=%08x lr=%08x pc=%08x xpsr=%08x\n",
           frame[4], frame[5], frame[6], frame[7]);
    printf("  CFSR=%08x HFSR=%08x MMFAR=%08x BFAR=%08x\n",
           *SCB_CFSR, *SCB_HFSR, *SCB_MMFAR, *SCB_BFAR);
    printf("  lr=%08x msp=%08x psp=%08x\n", lr, msp, psp);
    // decode the common bits so the log is readable on its own
    uint32_t cfsr = *SCB_CFSR;
    if (cfsr & (1u << 0))  printf("  -> instruction access violation (MMFSR)\n");
    if (cfsr & (1u << 1))  printf("  -> data access violation (MMFSR), MMFAR=%08x\n", *SCB_MMFAR);
    if (cfsr & (1u << 8))  printf("  -> precise data bus error (BFSR), BFAR=%08x\n", *SCB_BFAR);
    if (cfsr & (1u << 9))  printf("  -> imprecise data bus error (BFSR)\n");
    if (cfsr & (1u << 10)) printf("  -> instruction bus error (BFSR), BFAR=%08x\n", *SCB_BFAR);
    if (cfsr & (1u << 16)) printf("  -> undefined instruction (UFSR)\n");
    if (cfsr & (1u << 17)) printf("  -> invalid state (UFSR)\n");
    if (cfsr & (1u << 18)) printf("  -> invalid PC load (UFSR)\n");
    if (cfsr & (1u << 24)) printf("  -> unaligned access (UFSR)\n");
    if (cfsr & (1u << 25)) printf("  -> divide by zero (UFSR)\n");
    printf("*** halted ***\n");
    stdio_flush();
    for (;;) tight_loop_contents();
}

void __not_in_flash_func(isr_hardfault)(void) { fault_report("hard fault"); }
void __not_in_flash_func(isr_memmanage)(void) { fault_report("memory management"); }
void __not_in_flash_func(isr_busfault)(void) { fault_report("bus fault"); }
void __not_in_flash_func(isr_usagefault)(void) { fault_report("usage fault"); }

#endif // PICODOOM_LCD

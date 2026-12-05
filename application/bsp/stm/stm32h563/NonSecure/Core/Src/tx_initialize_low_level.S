/**************************************************************************/
/*                                                                        */
/*  Low-level ThreadX initialization for STM32H563 (Non-Secure image).     */
/*  Mirrors the Cortex-M33 GNU reference port: interrupt disable, VTOR,    */
/*  DWT cycle counter, system stack pointer, SysTick at 100 Hz, and the    */
/*  default handler priorities.                                            */
/*                                                                        */
/**************************************************************************/

/* 250 MHz core clock; SysTick reload gives TX_TIMER_TICKS_PER_SECOND (100). */
    .equ SYSTEM_CLOCK,   250000000
    .equ SYSTICK_CYCLES, ((SYSTEM_CLOCK / 100) - 1)

    .section .text
    .balign 4
    .syntax unified
    .eabi_attribute Tag_ABI_align_preserved, 1
    .global  _tx_initialize_low_level
    .thumb_func
    .type _tx_initialize_low_level, function
_tx_initialize_low_level:

    /* Disable interrupts during ThreadX initialization.  */
    CPSID   i

    /* VTOR is intentionally NOT written here: main() installs the RAM vector
       table (with the RTT control block injected) before tx_kernel_enter().  */

    /* Enable the cycle count register.  */
    LDR     r0, =0xE0001000                         /* DWT base               */
    LDR     r1, [r0]
    ORR     r1, r1, #1                              /* CYCCNTENA              */
    STR     r1, [r0]

    /* ThreadX tick is TIM6 (see HAL_TIM_PeriodElapsedCallback); SysTick is not used.  */

    /* Configure handler priorities.  */
    MOV     r0, #0xE000E000
    LDR     r1, =0x00000000
    STR     r1, [r0, #0xD18]                        /* System handlers 4-7    */

    LDR     r1, =0xFF000000                         /* SVC lowest priority    */
    STR     r1, [r0, #0xD1C]                        /* System handlers 8-11   */

    LDR     r1, =0x40FF0000                         /* PendSV lowest priority */
    STR     r1, [r0, #0xD20]                        /* System handlers 12-15  */

    /* Return to caller.  */
    BX      lr

    .size _tx_initialize_low_level, . - _tx_initialize_low_level

    .end

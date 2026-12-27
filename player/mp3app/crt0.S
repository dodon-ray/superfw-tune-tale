    .section .text.entrypoint, "ax"
    .arm
    .global entrypoint
entrypoint:
    mov     r0, #0x12
    msr     cpsr_c, r0
    ldr     sp, =0x03007F00
    mov     r0, #0x1F
    msr     cpsr_c, r0
    ldr     sp, =0x03007D00

    ldr     r0, =0x03000000
    ldr     r1, =0x00008000
    mov     r2, #0
9:  str     r2, [r0], #4
    subs    r1, r1, #4
    bne     9b

    ldr     r3, =0x04000208
    mov     r0, #0
    strh    r0, [r3]

    ldr     r3, =0x06000000
    mov     r0, #0x1F
    strh    r0, [r3]
    ldr     r0, =__bss_start__
    ldr     r1, =__bss_end__
    mov     r2, #0
1:  cmp     r0, r1
    strlo   r2, [r0], #4
    blo     1b

    bl      main
    swi     0x00
    .end

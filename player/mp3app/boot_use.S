@ Standalone GBA app wrapper: copies an EWRAM payload into place and jumps.
    .section .text, "ax"
    .arm
    .global _start
_start:
    b       copy_payload
    .incbin "header.bin"        @ GBA header bytes 0x04..0xBF
copy_payload:                   @ must land at 0x080000C0
    adr     r0, payload
    ldr     r1, =0x027C0000
    ldr     r2, =payload_size
1:  ldmia   r0!, {r3}
    stmia   r1!, {r3}
    subs    r2, r2, #4
    bne     1b
    ldr     r0, =0x027C0000
    bx      r0
    .ltorg

    .align 4
payload:
    .incbin "app.bin"
payload_end:
    .set payload_size, payload_end - payload
    .end

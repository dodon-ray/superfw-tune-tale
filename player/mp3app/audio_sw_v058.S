.section .text
.arm
@ MUST match main_wav_v058.c: PCM_BANKS / PCM_BLOCK
.set PCM_BANKS_C,   6
.set PCM_BANK_SHIFT, 14
.global audio_sw_start
.global audio_sw_end

@ Timer1 IRQ: advance to the next PCM bank and restart DMA immediately.
@ This is a real interrupt handler: it saves/restores every register and
@ returns to the interrupted code.  The old handler abandoned the stack and
@ jumped to an empty loop, which is why IE had to stay disabled and the main
@ loop could only switch banks once per frame (one repeated 16 ms slice at
@ every block boundary -> audible stutter).
audio_sw_start:
    @ The GBA BIOS has already saved r0-r3/r12/lr and jumps here with lr
    @ pointing back into the BIOS dispatcher, which restores CPSR on the way
    @ out.  So only the callee-saved registers are ours to keep, and the
    @ handler must return with "bx lr" (the old "subs pc,lr,#4" left the CPU
    @ in IRQ mode and never restored SPSR, which is why audio died after a
    @ few interrupts).
    push {r4-r11,lr}

    ldr r0, =0x04000200
    ldrh r1, [r0]
    ldr r2, =0x0010
    tst r1, r2
    beq done

    @ acknowledge Timer1
    add r0, r0, #2
    strh r2, [r0]

    ldr r2, =audio_paused
    ldrb r3, [r2]
    cmp r3, #0
    bne done

    ldr r2, =audio_playing
    ldrb r3, [r2]
    cmp r3, #0
    beq done

    ldr r2, =bank_playing
    ldrb r4, [r2]

    ldr r5, =bank_end
    ldrb r6, [r5, r4]
    cmp r6, #0
    bne stop_end

    add r7, r4, #1
    cmp r7, #PCM_BANKS_C
    movhs r7, #0

    ldr r8, =bank_ready
    ldrb r10, [r8, r7]
    cmp r10, #0
    beq stop_under

    ldr r8, =bank_len
    ldr r9, [r8, r7, lsl #2]
    cmp r9, #4
    blt stop_under

    @ mark the old bank free, publish the new index
    ldr r8, =bank_ready
    mov r10, #0
    strb r10, [r8, r4]
    strb r7, [r2]

    @ pcm_buf + bank * PCM_BLOCK
    ldr r11, =pcm_buf
    add r11, r11, r7, lsl #PCM_BANK_SHIFT

    ldr r10, =0x040000C6
    mov r12, #0
    strh r12, [r10]
    ldr r10, =0x040000BC
    str r11, [r10]
    ldr r10, =0x040000C0
    ldr r12, =0x040000A0
    str r12, [r10]
    lsr r9, r9, #2
    ldr r10, =0x040000C4
    strh r9, [r10]
    ldr r10, =0x040000C6
    ldr r12, =0xB640
    strh r12, [r10]
    b done

stop_end:
    mov r12, #1
    b stop_common

stop_under:
    @ Keep the DMA looping the current bank instead of killing audio:
    @ the main loop is probably just late filling the next one.
    ldr r2, =bank_starved
    mov r3, #1
    strb r3, [r2]
    b done

stop_common:
    ldr r2, =0x040000C6
    mov r3, #0
    strh r3, [r2]
    ldr r2, =0x04000084
    strh r3, [r2]
    ldr r2, =0x04000102
    strh r3, [r2]
    ldr r2, =0x04000106
    strh r3, [r2]
    ldr r2, =audio_playing
    strb r3, [r2]
    ldr r2, =audio_done
    strb r12, [r2]

done:
    pop {r4-r11,lr}
    bx lr

.ltorg
audio_sw_end:

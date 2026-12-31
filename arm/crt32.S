/* arm/crt32.S — начало программы Runix для старых Pi (ARM, 32 бита): подпись "RUA3" и адрес входа */
.syntax unified
.arm
.section .header, "ax"
    .ascii "RUA3"
    .word _start
.text
.global _start, __stack_chk_fail
_start:
    ldr r1, =__stack_chk_guard
    ldr r2, [r1]
    eor r2, r2, sp, lsl #9              /* стек у программы каждый раз на новом месте */
    eor r2, r2, sp, ror #7
    bic r2, r2, #0xff
    str r2, [r1]
    ldr r0, =0x7FFF00
    bl main
    mov r1, r0
    mov r0, #1
    svc #0x80
1:  b 1b
__stack_chk_fail:
    ldr r1, =msg
    mov r0, #3
    svc #0x80
    mov r1, #134
    mov r0, #1
    svc #0x80
2:  b 2b
.ltorg
.section .rodata
msg: .asciz "\nRunix: stack overflow in this program - stopped it.\n"
.data
.balign 4
.global __stack_chk_guard
__stack_chk_guard: .word 0x5E2B7A00

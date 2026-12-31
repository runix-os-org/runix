/* arm/crt0.S — начало программы Runix для ARM64: подпись "RUA6" и адрес входа.
   Системные вызовы: svc #0x80, номер в w0, параметры в w1, w2, w3, ответ в w0 */
.section .header, "ax"
    .ascii "RUA6"
    .word _start
.text
.global _start, __stack_chk_fail
_start:
    mrs x0, cntpct_el0
    ldr x1, =__stack_chk_guard
    ldr x2, [x1]
    eor x2, x2, x0, lsl #8
    str x2, [x1]
    ldr w0, =0x7FFF00
    bl main
    mov w1, w0
    mov w0, #1
    svc #0x80
1:  b 1b
__stack_chk_fail:
    ldr w1, =msg
    mov w0, #3
    svc #0x80
    mov w1, #134
    mov w0, #1
    svc #0x80
2:  b 2b
.section .rodata
msg: .asciz "\nRunix: stack overflow in this program - stopped it.\n"
.data
.balign 8
.global __stack_chk_guard
__stack_chk_guard: .quad 0x5E2B7A3C91E5D400

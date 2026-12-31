/* arm/boot32.S — вход Runix на старых Raspberry Pi (32 бита): Pi 1, Zero (ARMv6) и Pi 2 (ARMv7).
   Прошивка кладёт kernel.img / kernel7.img на 0x8000. Файл = ядро + образ диска Runix. Порядок — как в boot.S. */
.syntax unified
.arch armv6k
.fpu vfpv2
.arm
.section .text.entry, "ax"
.global _start
_start:
    cpsid if
    adr r8, _start
    mrs r0, cpsr
    and r1, r0, #0x1f
    cmp r1, #0x1a                       /* режим HYP (Pi 2)? — в обычный SVC */
    bne 1f
    bic r0, r0, #0x1f
    orr r0, r0, #0xd3
    msr spsr_cxsf, r0
    adr lr, 2f
    .inst 0xe12ef30e                    /* msr elr_hyp, lr */
    .inst 0xe160006e                    /* eret */
1:  cps #0x13
2:  mrc p15, 0, r0, c1, c0, 0           /* кэш и страницы выключить */
    bic r0, r0, #0x1000
    bic r0, r0, #0x5
    mcr p15, 0, r0, c1, c0, 0
    mov r0, #0
    mcr p15, 0, r0, c7, c10, 4
    mcr p15, 0, r0, c7, c5, 4
    ldr r3, =__load_size                /* образ диска — на 0x3800000 */
    add r1, r8, r3
    ldr r2, =0x3800000
    ldr r3, =1474560
3:  ldmia r1!, {r4-r7}
    stmia r2!, {r4-r7}
    subs r3, r3, #16
    bgt 3b
    ldr r2, =0x100000                   /* ядро — на 0x100000 */
    ldr r3, =__load_size
    mov r1, r8
    cmp r8, r2
    beq 6f
    blo 5f
4:  ldmia r1!, {r4-r7}
    stmia r2!, {r4-r7}
    subs r3, r3, #16
    bgt 4b
    b 6f
5:  add r1, r1, r3
    add r2, r2, r3
55: ldmdb r1!, {r4-r7}
    stmdb r2!, {r4-r7}
    subs r3, r3, #16
    bgt 55b
6:  mov r0, #0
    mcr p15, 0, r0, c7, c10, 4
    mcr p15, 0, r0, c7, c5, 0
    mcr p15, 0, r0, c7, c5, 4
    ldr pc, =high
high:
    mrc p15, 0, r0, c1, c0, 2           /* дробные числа (VFP) */
    orr r0, r0, #0xf00000
    mcr p15, 0, r0, c1, c0, 2
    mov r0, #0
    mcr p15, 0, r0, c7, c5, 4
    mov r0, #0x40000000
    vmsr fpexc, r0
    mov r0, #0x3000000
    vmsr fpscr, r0
    ldr sp, =0x3FF000
    ldr r0, =__bss_start
    ldr r1, =__bss_end
    mov r2, #0
7:  str r2, [r0], #4
    cmp r0, r1
    blo 7b
    ldr r0, =vectors
    mcr p15, 0, r0, c12, c0, 0
    mov r0, #0
    mov r11, #0
    bl arm_start
8:  b 8b
.ltorg

.section .text
.balign 32
vectors:
    b .
    ldr pc, =v_und
    ldr pc, =v_svc
    ldr pc, =v_pre
    ldr pc, =v_abt
    b .
    ldr pc, =v_irq
    b .
.ltorg
/* кадр = struct regs (prep.py, ветка 32): err, int, cs, ss, fpscr, 0, d0..d15, sp, lr программы, r0..r12, lr, pc, cpsr */
.macro ENTER kind, back
    .if \back
    sub lr, lr, #\back
    .endif
    srsdb sp!, #0x13
    cpsid i, #0x13
    push {r0-r12, lr}
    mov r1, #\kind
    b entry32
.endm
v_und: ENTER 0, 0
v_svc: ENTER 1, 0
v_pre: ENTER 2, 4
v_abt: ENTER 3, 8
v_irq: ENTER 4, 4
entry32:
    sub sp, sp, #8
    mov r0, sp
    stmia r0, {sp, lr}^
    nop
    vpush {d0-d15}
    vmrs r2, fpscr
    push {r2, r3}
    sub sp, sp, #16
    mov r0, sp
    mov r4, sp
    bic sp, sp, #7
    bl arm_trap32                       /* вернёт, чей кадр продолжать */
    add r1, r0, #16
    ldmia r1!, {r2, r3}
    orr r2, r2, #0x3000000
    vmsr fpscr, r2
    vldmia r1!, {d0-d15}
    ldmia r1, {sp, lr}^
    nop
    add sp, r1, #8
    clrex
    pop {r0-r12, lr}
    rfeia sp!

/* int enter_user(entry, stack, save); leave_user(code, saved) — как в boot.S */
.global enter_user, enter_user64, leave_user, run_on_stack_arm
enter_user:
enter_user64:
    push {r4-r12, lr}
    vpush {d8-d15}
    str sp, [r2]
    mov r4, r0
    mov r5, r1
    mov r0, sp
    bl user_enter_hook
    cpsid i, #0x1f
    mov sp, r5
    mov lr, #0
    cps #0x13
    mov r1, #0x10
    push {r1}
    push {r4}
    mov r0, #0
    mov r1, #0
    mov r2, #0
    mov r3, #0
    mov r4, #0
    mov r5, #0
    mov r6, #0
    mov r7, #0
    mov r8, #0
    mov r9, #0
    mov r10, #0
    mov r11, #0
    mov r12, #0
    rfeia sp!
leave_user:
    cpsid i
    mov sp, r1
    vpop {d8-d15}
    cpsie i
    pop {r4-r12, pc}
run_on_stack_arm:
    push {r4, lr}
    mov r4, sp
    mov sp, r0
    mov r0, r2
    blx r1
    mov sp, r4
    pop {r4, pc}

.section .rodata
.global arm_font16
arm_font16: .incbin "efi/font16.bin"

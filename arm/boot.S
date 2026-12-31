/* arm/boot.S — вход Runix на Raspberry Pi (ARM64: Pi 3, Zero 2, 4, 5).
   Прошивка Pi кладёт kernel8.img на 0x80000 (QEMU тоже) и прыгает сюда:
   страниц нет, кэша нет, уровень EL2. Файл = ядро + образ диска Runix (1.44 МБ).
     1. образ диска — на 0x3800000 (RAM-диск, как у Live CD);
     2. само ядро — на 0x100000 (копируем с конца: куски перекрываются);
     3. EL2 -> EL1, стек, нули в .bss, дальше — arm_start() в hal.c. */
.section .text.entry, "ax"
.global _start
_start:
#ifdef ARM_CLOUD                        /* облако: память, страницы и уровень EL1 готовы (cloudboot.c) */
    msr daifset, #0xf
    mov x20, x0                         /* struct cloud_info */
    mrs x0, id_aa64mmfr1_el1
    ubfx x0, x0, #20, #4
    cbz x0, 5f
    .inst 0xd500409f                    /* PAN = 0: ядро пишет в память программ */
    b 5f
#endif
    msr daifset, #0xf
    adr x19, _start                     /* где мы лежим сейчас */
    mov x20, x0                         /* таблица устройств (DTB) */
    ldr x1, =__load_size                /* RAM-диск лежит сразу за ядром */
    add x1, x19, x1
    ldr x2, =0x3800000
    ldr x3, =1474560
1:  ldp x4, x5, [x1], #16
    stp x4, x5, [x2], #16
    subs x3, x3, #16
    b.gt 1b
    ldr x2, =0x100000
    cmp x19, x2
    b.eq 3f
    ldr x3, =__load_size
    mov x1, x19
    b.lo 8f                             /* лежим ниже — копируем с конца, выше — с начала */
9:  ldp x4, x5, [x1], #16
    stp x4, x5, [x2], #16
    subs x3, x3, #16
    b.gt 9b
    b 3f
8:  add x1, x19, x3
    add x2, x2, x3
2:  ldp x4, x5, [x1, #-16]!
    stp x4, x5, [x2, #-16]!
    subs x3, x3, #16
    b.gt 2b
3:  dsb sy
    ic iallu
    dsb sy
    isb
    ldr x0, =high
    br x0
high:
    mrs x0, CurrentEL
    lsr x0, x0, #2
    cmp x0, #3
    b.ne 4f
    mov x0, #0x5b1                      /* EL3 -> EL2 (некоторые загрузчики) */
    msr scr_el3, x0
    mov x0, #0x3c9
    msr spsr_el3, x0
    adr x0, 4f
    msr elr_el3, x0
    eret
4:  mrs x0, CurrentEL
    lsr x0, x0, #2
    cmp x0, #2
    b.ne 5f
    mov x0, #3                          /* таймер — доступен ядру */
    msr cnthctl_el2, x0
    msr cntvoff_el2, xzr
    mov x0, #(1 << 31)                  /* EL1 — 64 бита */
    msr hcr_el2, x0
    mov x0, #0x33ff                     /* дробные числа не ловить */
    msr cptr_el2, x0
    msr hstr_el2, xzr
    ldr x0, =0x30d00800                 /* SCTLR_EL1: всё выключено */
    msr sctlr_el1, x0
    mov x0, #0x3c5                      /* EL1h, прерывания выключены */
    msr spsr_el2, x0
    adr x0, 5f
    msr elr_el2, x0
    eret
5:  mov x0, #(3 << 20)
    msr cpacr_el1, x0
    isb
    ldr x0, =0x3FF000
    mov sp, x0
    ldr x0, =__bss_start
    ldr x1, =__bss_end
6:  str xzr, [x0], #8
    cmp x0, x1
    b.lo 6b
    ldr x0, =vectors
    msr vbar_el1, x0
    isb
    mov x0, x20
    mov x29, xzr
    bl arm_start
7:  wfi
    b 7b
.ltorg

.section .text
/* ---- прерывания и ошибки: кадр = struct regs (runix.h, ветка ARM), 832 байта ---- */
.macro SAVE kind
    sub sp, sp, #832
    stp x0, x1, [sp, #0]
    mov x0, #\kind
    b entry_common
.endm
.macro VEC kind
    .balign 128
    SAVE \kind
.endm
.balign 2048
vectors:
    VEC 8        /* EL1 со стеком SP0 — не бывает */
    VEC 9
    VEC 8
    VEC 9
    VEC 0        /* из ядра: синхронное */
    VEC 1        /*          IRQ */
    VEC 9
    VEC 9
    VEC 2        /* из программы: синхронное */
    VEC 3        /*               IRQ */
    VEC 9
    VEC 9
    VEC 8        /* 32-битных программ нет */
    VEC 9
    VEC 9
    VEC 9

entry_common:
    stp x2, x3, [sp, #16]
    stp x4, x5, [sp, #32]
    stp x6, x7, [sp, #48]
    stp x8, x9, [sp, #64]
    stp x10, x11, [sp, #80]
    stp x12, x13, [sp, #96]
    stp x14, x15, [sp, #112]
    stp x16, x17, [sp, #128]
    stp x18, x19, [sp, #144]
    stp x20, x21, [sp, #160]
    stp x22, x23, [sp, #176]
    stp x24, x25, [sp, #192]
    stp x26, x27, [sp, #208]
    stp x28, x29, [sp, #224]
    mrs x1, sp_el0
    stp x30, x1, [sp, #240]
    mrs x1, elr_el1
    mrs x2, spsr_el1
    stp x1, x2, [sp, #256]
    mrs x1, esr_el1
    str x1, [sp, #272]
    stp q0, q1, [sp, #304]
    stp q2, q3, [sp, #336]
    stp q4, q5, [sp, #368]
    stp q6, q7, [sp, #400]
    stp q8, q9, [sp, #432]
    stp q10, q11, [sp, #464]
    stp q12, q13, [sp, #496]
    stp q14, q15, [sp, #528]
    stp q16, q17, [sp, #560]
    stp q18, q19, [sp, #592]
    stp q20, q21, [sp, #624]
    stp q22, q23, [sp, #656]
    stp q24, q25, [sp, #688]
    stp q26, q27, [sp, #720]
    stp q28, q29, [sp, #752]
    stp q30, q31, [sp, #784]
    mrs x1, fpsr
    mrs x2, fpcr
    str x1, [sp, #816]
    str x2, [sp, #824]
    mov x1, x0
    mov x0, sp
    bl arm_trap                         /* вернёт, чей кадр продолжать */
    mov w0, w0
    mov sp, x0
    ldr x1, [sp, #816]
    ldr x2, [sp, #824]
    msr fpsr, x1
    msr fpcr, x2
    ldp q0, q1, [sp, #304]
    ldp q2, q3, [sp, #336]
    ldp q4, q5, [sp, #368]
    ldp q6, q7, [sp, #400]
    ldp q8, q9, [sp, #432]
    ldp q10, q11, [sp, #464]
    ldp q12, q13, [sp, #496]
    ldp q14, q15, [sp, #528]
    ldp q16, q17, [sp, #560]
    ldp q18, q19, [sp, #592]
    ldp q20, q21, [sp, #624]
    ldp q22, q23, [sp, #656]
    ldp q24, q25, [sp, #688]
    ldp q26, q27, [sp, #720]
    ldp q28, q29, [sp, #752]
    ldp q30, q31, [sp, #784]
    ldp x1, x2, [sp, #256]
    msr elr_el1, x1
    msr spsr_el1, x2
    ldp x30, x1, [sp, #240]
    msr sp_el0, x1
    ldp x28, x29, [sp, #224]
    ldp x26, x27, [sp, #208]
    ldp x24, x25, [sp, #192]
    ldp x22, x23, [sp, #176]
    ldp x20, x21, [sp, #160]
    ldp x18, x19, [sp, #144]
    ldp x16, x17, [sp, #128]
    ldp x14, x15, [sp, #112]
    ldp x12, x13, [sp, #96]
    ldp x10, x11, [sp, #80]
    ldp x8, x9, [sp, #64]
    ldp x6, x7, [sp, #48]
    ldp x4, x5, [sp, #32]
    ldp x2, x3, [sp, #16]
    ldp x0, x1, [sp, #0]
    add sp, sp, #832
    eret

/* int enter_user64(u32 entry, u32 stack, u32 *save) — в программу (EL0);
   leave_user(code, saved) — обратно, как будто enter_user64 вернула code */
.global enter_user64, enter_user, leave_user, run_on_stack_arm
enter_user:
enter_user64:
    sub sp, sp, #176
    stp x19, x20, [sp, #0]
    stp x21, x22, [sp, #16]
    stp x23, x24, [sp, #32]
    stp x25, x26, [sp, #48]
    stp x27, x28, [sp, #64]
    stp x29, x30, [sp, #80]
    stp d8, d9, [sp, #96]
    stp d10, d11, [sp, #112]
    stp d12, d13, [sp, #128]
    stp d14, d15, [sp, #144]
    mov x3, sp
    str w3, [x2]
    mov w19, w0
    mov w20, w1
    mov x0, sp
    bl user_enter_hook
    msr daifset, #2
    msr elr_el1, x19
    msr sp_el0, x20
    msr spsr_el1, xzr                   /* EL0, прерывания включены */
    mov x0, xzr
    mov x1, xzr
    mov x2, xzr
    mov x3, xzr
    mov x29, xzr
    mov x30, xzr
    eret
leave_user:
    msr daifset, #2
    mov w1, w1
    mov sp, x1
    ldp x19, x20, [sp, #0]
    ldp x21, x22, [sp, #16]
    ldp x23, x24, [sp, #32]
    ldp x25, x26, [sp, #48]
    ldp x27, x28, [sp, #64]
    ldp x29, x30, [sp, #80]
    ldp d8, d9, [sp, #96]
    ldp d10, d11, [sp, #112]
    ldp d12, d13, [sp, #128]
    ldp d14, d15, [sp, #144]
    add sp, sp, #176
    msr daifclr, #2
    ret

/* int run_on_stack_arm(top, fn, arg) */
run_on_stack_arm:
    stp x29, x30, [sp, #-32]!
    str x19, [sp, #16]
    mov x19, sp
    mov sp, x0
    mov x0, x2
    blr x1
    mov sp, x19
    ldr x19, [sp, #16]
    ldp x29, x30, [sp], #32
    ret

.section .rodata
.global arm_font16
arm_font16: .incbin "efi/font16.bin"

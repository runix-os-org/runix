/* arm/cloudasm.S — переход из UEFI в ядро: x0 — таблица L1, x1 — TCR, x2 — вход ядра, x3 — сведения.
   Старые страницы (прошивки) выключаем, включаем свои; этот код виден и там, и там по одному адресу. */
.section .text,"xr"
.global cloud_jump, cloud_jump_end, cloud_kernel, cloud_kernel_end
.p2align 12
cloud_jump:
    msr daifset, #0xf
    ldr x4, =0x30d00800                 /* всё выключено */
    msr sctlr_el1, x4
    isb
    ldr x5, =0x44ff00                   /* память: 0 — устройства, 1 — обычная, 2 — без кэша */
    msr mair_el1, x5
    msr tcr_el1, x1
    msr ttbr0_el1, x0
    isb
    tlbi vmalle1
    dsb sy
    ic iallu
    dsb sy
    isb
    ldr x5, =0x1005                     /* страницы, кэш данных и команд */
    orr x4, x4, x5
    msr sctlr_el1, x4
    isb
    mov x0, x3
    br x2
.ltorg
cloud_jump_end:
.section .rdata,"dr"
.p2align 4
cloud_kernel:
    .incbin "kernel8.img"
cloud_kernel_end:

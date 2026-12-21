/* (4.4) Модуль /sys/ath.bin — Wi-Fi Atheros: 0x4F40000, не больше 128 КБ вместе с переменными */
OUTPUT_FORMAT(elf64-x86-64)
ENTRY(ath_header)
SECTIONS
{
    . = 0x4F40000;
    .text : { *(.ext_header) *(.text*) }
    .rodata : { *(.rodata*) }
    .data : { *(.data*) }
    .bss : { __ath_bss_start = .; *(.bss*) *(COMMON) __ath_bss_end = .; }
    /DISCARD/ : { *(.comment) *(.eh_frame) *(.note*) }
}

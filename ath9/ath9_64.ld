/* (4.5) Модуль /sys/ath9.bin — Wi-Fi Atheros 802.11n (ath9k): со 160 МБ, не больше 512 КБ вместе с переменными */
OUTPUT_FORMAT(elf64-x86-64)
ENTRY(ath9_header)
SECTIONS
{
    . = 0xA000000;
    .text : { *(.ext_header) *(.text*) }
    .rodata : { *(.rodata*) }
    .data : { *(.data*) }
    .bss : { __ath9_bss_start = .; *(.bss*) *(COMMON) __ath9_bss_end = .; }
    /DISCARD/ : { *(.comment) *(.eh_frame) *(.note*) }
}

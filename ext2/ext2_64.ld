/* Модуль /sys/ext2.bin (JavaScript): с 128 МБ, не больше 4 МБ вместе с переменными */
OUTPUT_FORMAT(elf64-x86-64)
ENTRY(ext2_header)
SECTIONS
{
    . = 0x8000000;
    .text : { *(.ext_header) *(.text*) }
    .rodata : { *(.rodata*) }
    .data : { *(.data*) }
    .bss : { __e2_bss_start = .; *(.bss*) *(COMMON) __e2_bss_end = .; }
    /DISCARD/ : { *(.comment) *(.eh_frame) *(.note*) }
}

/* Модуль ядра /sys/ext.bin: лежит в памяти с 28 МБ (EXT_BASE).
   Заголовок — в самом начале, переменные (bss) — в конце. */
OUTPUT_FORMAT(elf64-x86-64)
ENTRY(ext_header)
SECTIONS
{
    . = 0x1C00000;
    .text : { *(.ext_header) *(.text*) }
    .rodata : { *(.rodata*) }
    .data : { *(.data*) }
    __ext_image_end = .;
    .bss : { __ext_bss_start = .; *(.bss*) *(COMMON) __ext_bss_end = .; }
    /DISCARD/ : { *(.comment) *(.eh_frame) *(.note*) }
}

/* Модуль ядра /sys/ext.bin: лежит в памяти с 28 МБ (EXT_BASE).
   Заголовок — в самом начале, переменные (bss) — в конце. */
OUTPUT_FORMAT(elf64-x86-64)
ENTRY(ext_header)
SECTIONS
{
    . = 0x1C00000;
    .text : { *(.ext_header) . = ALIGN(4096); __box_at = .; *(.box) . = ALIGN(4096); *(.text*) }
    .rodata : { *(.rodata*) }
    .data : { *(.data*) }
    __ext_image_end = .;
    .bss : { __ext_bss_start = .; *(.bss*) *(COMMON) __ext_bss_end = .; }
    ASSERT(__box_at == 0x1C01000, "the box must be on the second page (box/box.h)")
    /DISCARD/ : { *(.comment) *(.eh_frame) *(.note*) }
}

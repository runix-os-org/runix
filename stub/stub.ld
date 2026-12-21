/* распаковщик ядра: с 0x10000; его переменные — на 0x70000 (там потом каталоги программ) */
ENTRY(_start)
SECTIONS
{
    . = 0x10000;
    .text : { *(.stub_entry) *(.text*) }
    .rodata : { *(.rodata*) }
    .data : { *(.data*) }
    stub_end = .;
    . = 0x70000;
    __stub_bss_start = .;
    .bss (NOLOAD) : { *(.bss*) *(COMMON) }
    __stub_bss_end = .;
    /DISCARD/ : { *(.comment) *(.eh_frame) *(.note*) }
}

/* загрузчик .exe живёт сразу под стеком: 0x780000..0x7BFFFF (стек — выше, до 0x7FFEE0) */
ENTRY(_start)
SECTIONS
{
    . = 0x780000;
    .text   : { *(.start) *(.text*) }
    .rodata : { *(.rodata*) }
    .data   : { *(.data*) }
    .bss    : { __bss_start = .; *(.bss*) *(COMMON) . = ALIGN(16); __bss_end = .; }
    _end = .;
    ASSERT(_end <= 0x7C0000, "exe loader is too big")
    /DISCARD/ : { *(.comment) *(.eh_frame*) *(.note*) }
}

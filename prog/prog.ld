/* Программа для Runix живёт с адреса 4 МБ; заголовок "RUNX" — первым */
ENTRY(_start)
SECTIONS
{
    . = 0x400000;
    .header : { *(.header) }
    .text   : { *(.text*) }
    .rodata : { *(.rodata*) }
    .data   : { *(.data*) }
    .bss    : { __bss_start = .; *(.bss*) *(COMMON) __bss_end = .; }
    /DISCARD/ : { *(.comment) *(.eh_frame*) *(.note*) }
}

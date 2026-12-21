/* Большая программа Runix (с Unix): живёт с адреса 1 ГБ, заголовок "RUNB" — первым */
ENTRY(_start)
SECTIONS
{
    . = 0x40000000;
    .header : { *(.header) }
    .text   : { *(.text*) }
    .rodata : { *(.rodata*) }
    .data   : { *(.data*) }
    .bss    : { *(.bss*) *(COMMON) }
    _end = .;
    /DISCARD/ : { *(.comment) *(.eh_frame*) *(.note*) }
}

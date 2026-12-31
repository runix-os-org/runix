/* Большая программа Runix на C++ или Rust: как progb.ld, но с таблицами исключений и конструкторами */
ENTRY(_start)
PHDRS { all PT_LOAD FLAGS(7); }
SECTIONS
{
    . = 0x40000000;
    .header : { KEEP(*(.header)) } :all
    .text   : { *(.text .text.*) }
    .rodata : { KEEP(*(.rodata.runix_window_app)) *(.rodata .rodata.*) }
    .eh_frame : { __eh_frame_start = .; KEEP(*(.eh_frame)) KEEP(*(.eh_frame.*)) LONG(0) __eh_frame_end = .; }
    .eh_frame_hdr : { __eh_frame_hdr_start = .; KEEP(*(.eh_frame_hdr)) __eh_frame_hdr_end = .; }
    .gcc_except_table : { *(.gcc_except_table .gcc_except_table.*) }
    .init_array : { . = ALIGN(8); __init_array_start = .; KEEP(*(SORT_BY_INIT_PRIORITY(.init_array.*))) KEEP(*(.init_array)) __init_array_end = .; }
    .data   : { *(.data .data.*) *(.got .got.*) }
    .bss    : { *(.bss .bss.*) *(COMMON) }
    _end = .;
    /DISCARD/ : { *(.comment) *(.note*) }
}

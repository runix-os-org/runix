/* arm/ext.ld — модуль /sys/ext.bin для ARM64 (адрес — EXT_BASE из runix.h для ARM) */
ENTRY(ext_header)
SECTIONS
{
    . = 0x8800000;
    .text : { *(.ext_header) *(.text*) }
    .rodata : { *(.rodata*) }
    .data : { *(.data*) }
    __ext_image_end = .;
    .bss : { __ext_bss_start = .; *(.bss*) *(COMMON) __ext_bss_end = .; }
    /DISCARD/ : { *(.comment) *(.eh_frame*) *(.note*) *(.ARM.*) }
}

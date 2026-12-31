/* arm/link.ld — ядро Runix для ARM64: те же адреса, что у x86-64 */
ENTRY(_start)
SECTIONS
{
    . = 0x100000;
    __text_start = .;
    .text : { *(.text.entry) *(.text*) }
    .rodata : { *(.rodata*) }
    . = ALIGN(4096);
    __ro_end = .;
    .data : { *(.data*) }
    . = ALIGN(4096);
    __image_end = .;
    __load_size = . - __text_start;
    __bss_start = .;
    .bss : { *(.bss*) *(COMMON) . = ALIGN(16); }
    __bss_end = .;
    __kernel_end = .;
    /DISCARD/ : { *(.comment) *(.eh_frame*) *(.note*) *(.ARM.*) }
}

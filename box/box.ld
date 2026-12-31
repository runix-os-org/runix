/* коробка: код и постоянные данные — в модуле ext, переменные — в 27.75 МБ (box.h) */
ENTRY(box_start)
SECTIONS
{
    . = 0x1C01000;
    .text : { *(.entry) *(.text*) *(.rodata*) }
    .data : { *(.data*) *(.got*) }
    __box_code_end = .;
    . = 0x1BC3000;
    /* (4.7) звук AAC работает в своём отделении и с другими разборщиками не встречается:
       его таблицы (120 КБ) — на том же месте, что и переменные остальных */
    .bss (NOLOAD) : { *main.o(.bss* COMMON) . = ALIGN(64); __box_ovl = .; *(EXCLUDE_FILE(*aac.o) .bss*) *(EXCLUDE_FILE(*aac.o) COMMON) }
    __box_bss_end = .;
    .bss_aac __box_ovl (NOLOAD) : { *aac.o(.bss* COMMON) }
    __box_aac_end = .;
    /DISCARD/ : { *(.comment) *(.eh_frame) *(.note*) }
    ASSERT(SIZEOF(.data) == 0, "box: changing variables with a start value are not allowed (make them const or set them in code)")
    ASSERT(__box_aac_end < 0x1BF0000 && __box_bss_end < 0x1BF0000, "box: too many variables, no room for the stack (64 KB)")
}

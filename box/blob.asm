; blob.asm — готовый код коробки (box.bin) внутри модуля ext: отдельные страницы, см. ext.ld
section .box progbits alloc noexec nowrite align=1
global box_blob_end
incbin "box.bin"
box_blob_end:

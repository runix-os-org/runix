; трамплин ap64.bin внутри 64-битного ядра (smp.c копирует его в 0x8000)
section .rodata
global ap_tramp, ap_tramp_end
ap_tramp:
    incbin "build64/ap64.bin"
ap_tramp_end:

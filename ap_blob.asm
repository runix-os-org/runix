; трамплин ap.bin внутри ядра (smp.c копирует его в 0x8000)
section .rodata
global ap_tramp, ap_tramp_end
ap_tramp:
    incbin "build/ap.bin"
ap_tramp_end:

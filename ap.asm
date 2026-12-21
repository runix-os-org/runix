; ============================================================
; ap.asm — "трамплин" для других процессоров (AP).
; Второй процессор просыпается в 16-битном режиме по адресу
; 0x8000 (так ему велит сигнал SIPI). Здесь мы переводим его
; в защищённый режим, включаем страничную память (каталог
; ядра) и прыгаем в C: ap_main(номер APIC) в smp.c.
; Параметры (GDT, CR3, CR4, стеки, адрес ap_main) кладёт
; ядро по адресу 0x8008.
; ============================================================
bits 16
org 0x8000
start:
    jmp short real_start
    times 8 - ($ - $$) db 0
gdt_ptr:    dw 0                ; 0x8008
            dd 0
            dw 0
cr3_val:    dd 0                ; 0x8010
cr4_val:    dd 0                ; 0x8014
stack_base: dd 0                ; 0x8018: стеки по 4 КБ на процессор
entry:      dd 0                ; 0x801C: ap_main
real_start:
    cli
    xor ax, ax
    mov ds, ax
    lgdt [gdt_ptr]
    mov eax, cr0
    and eax, 0x9FFFFFFF         ; после INIT кэш выключен (CD, NW) — включаем, иначе в 5 раз медленнее
    or eax, 1
    mov cr0, eax
    jmp dword 0x08:pm
bits 32
pm:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov fs, ax
    mov gs, ax
    mov eax, [cr4_val]
    mov cr4, eax
    mov eax, [cr3_val]
    mov cr3, eax
    mov eax, cr0
    or eax, 0x80010000          ; страничная память + защита записи
    mov cr0, eax
    mov ebx, [0xFEE00020]       ; номер APIC этого процессора
    shr ebx, 24
    and ebx, 15
    lea eax, [ebx + 1]
    shl eax, 12
    add eax, [stack_base]
    mov esp, eax
    push ebx
    call [entry]
.halt:
    cli
    hlt
    jmp .halt

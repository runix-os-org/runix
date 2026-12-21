; ============================================================
; arch64/ap64.asm — трамплин второго процессора для 64-битного ядра.
; AP просыпается в 16 битах на 0x8000. Свой GDT (32 и 64 бита) ->
; защищённый режим -> PAE, CR3 ядра, EFER.LME, страницы -> 64 бита ->
; GDT ядра -> ap_main(номер APIC) в smp.c. Параметры кладёт ядро:
;   0x8010 CR3, 0x8014 CR4, 0x8018 стеки (по 4 КБ), 0x801C ap_main,
;   0x8020 GDTR ядра (10 байт)
; ============================================================
bits 16
org 0x8000
start:
    jmp short real_start
    times 16 - ($ - $$) db 0
cr3_val:    dd 0                ; 0x8010
cr4_val:    dd 0                ; 0x8014
stack_base: dd 0                ; 0x8018
entry:      dd 0                ; 0x801C
kgdtr:      times 10 db 0       ; 0x8020
align 8
tgdt:       dq 0
            dq 0x00CF9A000000FFFF       ; 0x08: код 32
            dq 0x00CF92000000FFFF       ; 0x10: данные
            dq 0x00AF9A000000FFFF       ; 0x18: код 64
tgdtr:      dw 31
            dd tgdt
real_start:
    cli
    xor ax, ax
    mov ds, ax
    lgdt [tgdtr]
    mov eax, cr0
    and eax, 0x9FFFFFFF
    or eax, 1
    mov cr0, eax
    jmp dword 0x08:pm
bits 32
pm:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov eax, [cr4_val]
    or eax, 0x20                ; PAE
    mov cr4, eax
    mov eax, [cr3_val]
    mov cr3, eax
    mov eax, 0x80000001         ; (3.3) процессор умеет NX? тогда включить и здесь (таблицы страниц — общие)
    cpuid
    xor esi, esi
    bt edx, 20
    jnc .nonx
    mov esi, 0x800              ; EFER.NXE
.nonx:
    mov ecx, 0xC0000080
    rdmsr
    or eax, 0x100
    or eax, esi
    wrmsr
    mov eax, cr0
    or eax, 0x80010002          ; PG, WP, MP
    and eax, ~4
    mov cr0, eax
    jmp 0x18:lm
bits 64
default abs
lm:
    lgdt [kgdtr]
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov ss, ax
    xor ax, ax
    mov fs, ax
    mov gs, ax
    mov eax, 0xFEE00020         ; (адрес — через регистр: в 64 битах число 0xFEE00020 расширилось бы со знаком)
    mov ebx, [rax]
    shr ebx, 24
    and ebx, 15
    lea eax, [ebx + 1]
    shl eax, 12
    add eax, [stack_base]
    mov esp, eax
    push qword 0x08             ; в код ядра (64 бита, GDT ядра)
    lea rax, [rel kernel_code]
    push rax
    o64 retf
kernel_code:
    mov edi, ebx
    mov eax, [entry]
    sub rsp, 8
    call rax
.halt:
    cli
    hlt
    jmp .halt

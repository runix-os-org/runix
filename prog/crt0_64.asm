; crt0_64.asm — начало 64-битной программы Runix (с 3.0): подпись "RUN6"
; Системные вызовы — те же: int 0x80, номер в EAX, параметры в EBX, ECX, EDX
; (адреса программы — ниже 4 ГБ, им хватает 32 бит).
[bits 64]
extern main
global _start
section .header
    db 'RUN6'
    dd _start
global __stack_chk_guard, __stack_chk_fail
section .data
__stack_chk_guard: dq 0x5E2B7A3C91E5D411    ; (3.3) метка против переполнения стека

section .text
_start:
    rdtsc
    xor [rel __stack_chk_guard], eax
    mov byte [rel __stack_chk_guard], 0
    mov edi, 0x7FFF00   ; main(args)
    call main
    mov ebx, eax
    mov eax, 1          ; SYS_EXIT
    int 0x80
    jmp $

__stack_chk_fail:
    mov ebx, smash_msg
    mov eax, 3          ; SYS_PUTS
    int 0x80
    mov ebx, 134
    mov eax, 1          ; SYS_EXIT
    int 0x80
    jmp $
section .rodata
smash_msg: db 10, "Runix: stack overflow in this program - stopped it.", 10, 0

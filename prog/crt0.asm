; ============================================================
;  crt0.asm — начало каждой программы для Runix.
;  Первые 8 байт файла: подпись "RUNX" и адрес входа.
;  Вход (_start) вызывает main(args), а потом — exit(код из main).
;  args — то, что написали после имени программы (ядро кладёт
;  эту строку по адресу 0x7FFF00).
; ============================================================
[bits 32]
extern main
global _start

section .header
    db 'RUNX'
    dd _start

global __stack_chk_guard, __stack_chk_fail
section .data
__stack_chk_guard: dd 0x7A3C91E5    ; (3.3) метка против переполнения стека: случайная при каждом запуске

section .text
_start:
    rdtsc
    xor [__stack_chk_guard], eax
    mov byte [__stack_chk_guard], 0
    push dword 0x7FFF00 ; main(args): строка аргументов — её кладёт ядро
    call main
    mov ebx, eax        ; код выхода
    mov eax, 1          ; SYS_EXIT
    int 0x80
    jmp $

; метку затёрли: массив переполнили — выйти, не выполняя чужой код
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

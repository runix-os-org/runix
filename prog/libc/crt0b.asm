; rlibc: начало большой программы ("RUNB", адреса с 1 ГБ).
; Ядро кладёт строку аргументов на верх памяти и даёт стек под ней.
[bits 32]
extern __libc_start
global _start
section .header
    db 'RUNB'
    dd _start
section .text
_start:
    mov eax, esp
    add eax, 16                 ; строка аргументов — сразу над стеком (prog.c: args_at = верх - 256, стек = args_at - 16)
    and esp, ~15
    sub esp, 12
    push eax
    call __libc_start
    jmp $
